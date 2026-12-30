"""Tests what azur lsp answers. Usage: python3 tests/lsp/protocol.py COMPILER FOLDER

FOLDER receives the files of the test. It is deleted first.
"""

import os
import re
import shutil
import sys
import time

from client import Editor, address_of, at, position_of, without_mark

COMPILER, FOLDER = sys.argv[1:]
MAIN = os.path.join(FOLDER, "main.azr")
PLAYER = os.path.join(FOLDER, "player.azr")

PLAYER_TEXT = """-- Role: the players.

-- Someone who plays.
export type Player = {
  name: string, -- Shown on the screen.
  hp: int,
  friend: Player?,
}

-- Creates a player
-- in good health.
export function create(name: string, hp: int?): Player
  return { name = name, hp = hp or 100 }
end

export function Player.heal(self: Player, amount: int): int
  self.hp += amount
  return self.hp
end

function secret() end
"""

# The code to test takes the place of CODE.
MAIN_TEXT = """import "player" as player
import "std/json" as json

type Point = { x: int, y: int }

-- Moves a point.
function Point.move(self: Point, dx: int)
  self.x += dx
end

function double(n: int): int
  return n * 2
end

function main()
  local bob = player.create("Bob")
  local names = { "a", "b" }
  local ages: {[string]: int} = {}
  local p: Point = { x = 1, y = 2 }
  local on_hit = function(power: int, who: string): bool return power > 1 end
  local maybe: player.Player? = nil
CODE
  print(bob.name)
end

function after(): int
  return 1
end
"""


def with_code(code):
    return without_mark(MAIN_TEXT.replace("CODE", code))


def request(editor, method, code, **more):
    text, offset = with_code(code)
    editor.change(MAIN, text)
    return editor.ask("textDocument/" + method, {**at(MAIN, text, offset), **more})


# --- Completion ---

STRING_METHODS = {"sub", "find", "split", "trim", "upper", "to_int", "contains"}
ARRAY_METHODS = {"insert", "remove", "sort", "filter", "find", "join"}
PLAYER_NAMES = {"name", "hp", "friend", "heal"}

# The code, the names that must be suggested, those that must not.
COMPLETIONS = [
    ("bob.|", PLAYER_NAMES, {"secret", "print", "x", "move"}),
    ("bob.he|", PLAYER_NAMES, {"print"}),
    ("bob:|", {"heal"}, {"name", "move"}),
    ("bob:for|", {"heal"}, set()),  # The start of a word that is also a keyword.
    ("maybe.|", PLAYER_NAMES, set()),
    ("bob.friend.|", PLAYER_NAMES, set()),
    ("bob.name.|", STRING_METHODS, {"name", "insert"}),
    ("bob.name:|", STRING_METHODS, {"insert"}),
    ("names:|", ARRAY_METHODS, {"sub", "merge_sort"}),
    ("ages:|", {"keys"}, {"insert"}),
    ("p.|", {"x", "y", "move"}, {"heal"}),
    ("player.create(\"x\").|", PLAYER_NAMES, set()),
    ("names[1]:|", STRING_METHODS, set()),
    ("print(\"abc\":|", STRING_METHODS, {"insert"}),
    ("print(`a{1}`.|", STRING_METHODS, {"insert"}),
    ("local z = (1):|", {"max", "min", "abs"}, set()),
    ("player.|", {"create"}, {"secret", "Player", "heal", "print"}),
    ("json.|", {"encode", "decode"}, set()),
    ("|", {"bob", "names", "p", "double", "main", "after", "player", "print", "local", "if"},
     {"secret", "create", "move", "x", "const"}),
    ("d|", {"double"}, set()),
    ("local z = |", {"bob", "double", "player", "print", "not"}, set()),
    ("local z: |", {"int", "string", "any", "Point", "player"}, {"bob", "print", "c_int"}),
    ("local z: {|", {"int", "Point"}, {"bob"}),
    ("local z: player.|", {"Player"}, {"create"}),
    ("local z: Point = { | }", {"x", "y", "bob"}, set()),
    ("local z: Point = { x = 1, | }", {"y"}, set()),
    ("p = { x| = 2 }", {"x", "y"}, {"bob"}),
    ("if bob.|", PLAYER_NAMES, set()),
    ("while bob.| do\n  end", PLAYER_NAMES, set()),
    ("if true then\n  bob.|", PLAYER_NAMES, set()),
    ("print(double(bob.|", PLAYER_NAMES, set()),
    ("return bob.|", PLAYER_NAMES, set()),
    ("bob.hp = bob.|", PLAYER_NAMES, set()),
    ("names:sort(function(a, b) return a:|", STRING_METHODS, set()),
    ("local f = function(q: Point)\n    q.|\n  end", {"x", "y", "move"}, set()),
    ("for i, n in |", {"ipairs", "pairs"}, set()),
    ("for i = 1, 3 do\n    |\n  end", {"i", "bob"}, set()),
    ("print(`a {bob.|}`)", PLAYER_NAMES, set()),
    ("print(`a {double(|)}`)", {"bob"}, set()),
    # A fault before the cursor, or after it.
    ("local a = = 3\n  bob.|", PLAYER_NAMES, set()),
    ("local a = )\n  if ( then\n  end\n  bob.|", PLAYER_NAMES, set()),
    ("local s = \"not closed\n  bob.|", PLAYER_NAMES, set()),
    ("bob.|\n  local a = = 3", PLAYER_NAMES, set()),
    ("local later = 1\n  if late| > 1 then\n  end\n  local unseen = 2", {"later"}, {"unseen"}),
    # Nothing to suggest.
    ("-- bob.|", None, None),
    ("print(\"bob.|\")", None, None),
    ("print(`bob.|`)", None, None),
    ("local |", None, None),
    ("local x = 12|", None, None),
]


def test_completion(editor):
    for code, wanted, unwanted in COMPLETIONS:
        names = [item["label"] for item in request(editor, "completion", code)]
        assert len(names) == len(set(names)), f"{code}: a name comes twice in {names}"
        if wanted is None:
            assert names == [], f"{code}: {names}"
            continue
        # .join only exists for {string}: names is one.
        assert wanted <= set(names), f"{code}: {wanted - set(names)} missing in {names}"
        assert not unwanted & set(names), f"{code}: {unwanted & set(names)} should not be there"


def test_completion_details(editor):
    items = {item["label"]: item for item in request(editor, "completion", "bob.|")}
    assert items["hp"]["detail"] == "int"
    assert items["name"]["documentation"]["value"] == "Shown on the screen.\n"
    assert items["heal"]["detail"] == "function Player.heal(self: Player, amount: int): int"
    # A method is called with a colon: the dot is corrected.
    [edit] = items["heal"]["additionalTextEdits"]
    assert edit["newText"] == ":" and edit["range"]["start"]["character"] == 3, edit
    items = {item["label"]: item for item in request(editor, "completion", "bob:|")}
    assert "additionalTextEdits" not in items["heal"]


def test_completion_outside(editor):
    """At the top of the file, and in the paths of the imports."""
    for text, wanted in [
        ("|", {"function", "import", "type", "local", "export", "extern"}),
        ("fun|", {"function"}),
        ("type P = { x: | }", {"int", "string", "P"}),
        ("type P = |", {"int", "string", "P"}),
        ("type P = {[string]: |", {"int", "string", "P"}),
        ("function f(a: |", {"int", "string"}),
        ("function f(): |\nend", {"int", "string"}),
        ("extern \"m\" function f(a: |", {"c_int", "float"}),
        ("import \"|\" as x", {"std", "pkg", "player", "main", "inner"}),
        ("import \"std/|\" as x", {"json", "http", "math"}),
        ("import \"std/|", {"json", "http", "math"}),
        ("import \"inner/|\" as x", {"deep"}),
        ("import \"std/../|\" as x", set()),
        ("import \"pkg/|\" as x", set()),
    ]:
        text, offset = without_mark(text)
        editor.change(MAIN, text)
        items = editor.ask("textDocument/completion", at(MAIN, text, offset))
        names = {item["label"] for item in items}
        assert wanted <= names, f"{text}: {wanted - names} missing"
        assert wanted or not names, f"{text}: {names}"


# --- Other requests ---

def test_signature(editor):
    for code, label, parameter in [
        ("bob:heal(|", "heal(amount: int): int", "amount: int"),
        ("bob:heal(|)", "heal(amount: int): int", "amount: int"),
        ("player.create(\"a\", |", "create(name: string, hp: int?): Player", "hp: int?"),
        ("double(double(1), |", "double(n: int): int", None),
        ("double(double(|", "double(n: int): int", "n: int"),
        ("names:insert(1, |", "insert(position: int, value: string)", "value: string"),
        ("on_hit(1, |", "on_hit(int, string): bool", "string"),
        ("print(|", "print(value: int | float | bool | string | enum | any)",
         "value: int | float | bool | string | enum | any"),
        ("print(\"a, b|\")", "print(value: int | float | bool | string | enum | any)",
         "value: int | float | bool | string | enum | any"),
        ("print(`{double(|)}`)", "double(n: int): int", "n: int"),
        ("double({ 1, 2 }, |", "double(n: int): int", None),
        ("names:insert(1, { 2, |", "insert(position: int, value: string)", "value: string"),
        ("names:insert(function(x: int): int if x > 1 then return 1 end return x end, |",
         "insert(position: int, value: string)", "value: string"),
    ]:
        result = request(editor, "signatureHelp", code)
        assert result is not None, f"{code}: no answer"
        [signature] = result["signatures"]
        assert signature["label"] == label, f"{code}: {signature}"
        index = result["activeParameter"]
        parameters = signature["parameters"]
        found = None
        if index < len(parameters):
            start, end = parameters[index]["label"]
            found = label[start:end]
        assert found == parameter, f"{code}: {found}"
    for code in ["bob.hp = (|", "double(1) |", "|", "unknown(|", "if (|", "{ 1, |"]:
        assert request(editor, "signatureHelp", code) is None, code


def test_hover(editor):
    for code, wanted in [
        ("bo|b.hp = 1", "bob: Player"),
        ("bob|.hp = 1", "bob: Player"),
        ("bob.h|p = 1", "Player.hp: int"),
        ("print(bob.na|me)", "Shown on the screen."),
        ("bob:he|al(1)", "function Player.heal(self: Player, amount: int): int"),
        ("play|er.create(\"a\")", "Role: the players."),
        ("player.cre|ate(\"a\")", "Creates a player\nin good health."),
        ("pri|nt(1)", "then a line break"),
        ("local q: Poi|nt = p", "type Point = {\n  x: int,\n  y: int,\n}"),
        ("p = { x| = 1, y = 2 }", "Point.x: int"),
        ("names:ins|ert(1, \"a\")", "function {string}.insert(self: {string}, position: int, "
                                     "value: string)"),
        ("maybe| = nil", "maybe: player.Player?"),
        ("if maybe ~= nil then print(may|be.name) end", "maybe: player.Player\n"),
        ("on_h|it(1, \"a\")", "on_hit: (int, string) -> bool"),
        ("print(`{bo|b.name}`)", "bob: Player"),
    ]:
        result = request(editor, "hover", code)
        assert result is not None, f"{code}: no answer"
        assert wanted in result["contents"]["value"], f"{code}: {result}"
    for code in ["|", "-- bo|b", "print(\"bo|b\")", "unkn|own.x = 1"]:
        assert request(editor, "hover", code) is None, code


def test_definition(editor):
    for code, path, text in [
        ("bo|b.hp = 1", MAIN, "bob = player.create"),
        ("bob.h|p = 1", PLAYER, "hp: int,"),
        ("bob:he|al(1)", PLAYER, "heal(self"),
        ("player.cre|ate(\"a\")", PLAYER, "create(name"),
        ("dou|ble(1)", MAIN, "double(n"),
        ("local q: player.Pl|ayer = bob", PLAYER, "Player = {"),
        ("p:mo|ve(1)", MAIN, "move(self"),
        ("play|er.create(\"a\")", PLAYER, "-- Role"),
        ("names:ins|ert(1, \"a\")", None, None),  # In prelude.azr.
    ]:
        result = request(editor, "definition", code)
        if path is None:
            assert result["uri"].endswith("prelude.azr"), result
            continue
        content = PLAYER_TEXT if path == PLAYER else with_code(code)[0]
        # An editor can write C%3A for C:, and so does azur lsp.
        assert result["uri"].replace("%3A", ":") == address_of(path), f"{code}: {result}"
        start = result["range"]["start"]
        assert start == position_of(content, content.index(text)), f"{code}: {start}"
    assert request(editor, "definition", "pri|nt(1)") is None


def test_formatting(editor):
    options = {"textDocument": {"uri": address_of(MAIN)}, "options": {"tabSize": 8}}
    editor.change(MAIN, "function main()\nprint( 1 )\nend\n")
    [edit] = editor.ask("textDocument/formatting", options)
    assert edit["newText"] == "function main()\n  print(1)\nend\n", edit
    assert edit["range"]["end"] == {"line": 3, "character": 0}, edit
    for text in [edit["newText"], "function main(\nprint( 1 )\nend\n"]:  # Right, then broken.
        editor.change(MAIN, text)
        assert editor.ask("textDocument/formatting", options) == [], text


def test_typed_indent(editor):
    match = "function f(s: Shape)\n    match s\n        case Circle(r) then\n"
    for text, width, expected in [
        (match + "            print(1)\n            case|", 4, 8),
        (match + "            print(1)\n            case Empty|", 4, 8),
        (match + "            print(1)\n        case = 2|", 4, 12),  # A variable.
        (match + "            print(1)\n            else|", 4, 8),
        (match + "            print(1)\n        end|", 4, 4),
        (match + "            if r > 1.0 then\n        else|", 4, 12),
        (match + "    case|", 4, 8),
        (match + "        case| Empty then\n  end\nend\n", 4, None),  # Already right.
        ("function f(s: Shape)\n  match s\n    case|", 2, None),
        ("function f(s: Shape)\n  match s\n  case|", 2, 4),
        # Nothing closed above: another function starts again from the edge.
        (match + "export function g(s: Shape)\n  match s\n    case A then\n    end|", 2, 2),
        ("function g()\n    x = 1|", 2, None),
        ("  end|", 2, 0),
        ("|", 2, None),
    ]:
        content, offset = without_mark(text)
        for line_end in ["\n", "\r\n"]:
            changed = content.replace("\n", line_end)
            position = offset + content[:offset].count("\n") * (len(line_end) - 1)
            editor.change(MAIN, changed)
            options = {"tabSize": width, "insertSpaces": True}
            edits = editor.ask("textDocument/onTypeFormatting",
                               {**at(MAIN, changed, position), "ch": "e", "options": options})
            assert [edit["newText"] for edit in edits] == (
                [] if expected is None else [" " * expected]), f"{text}: {edits}"
    editor.change(MAIN, "function f(s: Shape)\n\tmatch s\n\tcase")
    [edit] = editor.ask("textDocument/onTypeFormatting", {
        **at(MAIN, "function f(s: Shape)\n\tmatch s\n\tcase", 35), "ch": "e",
        "options": {"tabSize": 4, "insertSpaces": False}})
    assert edit["newText"] == "\t\t", edit
    assert edit["range"] == {"start": {"line": 2, "character": 0},
                             "end": {"line": 2, "character": 1}}, edit


# --- Errors ---

def test_errors(editor):
    editor.change(MAIN, "function main()\n  print(\"é😀\" .. unknown)\nend\n")
    [error] = editor.errors_of(MAIN)
    assert error["code"] == "E0101" and error["severity"] == 1, error
    assert error["range"] == {"start": {"line": 1, "character": 17},
                              "end": {"line": 1, "character": 24}}, error
    editor.change(MAIN, "function main() end\n")
    assert editor.errors_of(MAIN) == []

    # An imported file, open or not. Its errors are shown on the import.
    editor.change(MAIN, "import \"player\" as player\nfunction main() end\n")
    assert editor.errors_of(MAIN) == []
    editor.open(PLAYER, PLAYER_TEXT + "function wrong(): int end\n")
    [error] = editor.errors_of(MAIN)
    assert error["code"] == "E0118" and "player.azr:22: " in error["message"], error
    assert error["range"]["start"] == {"line": 0, "character": 7}, error
    editor.close(PLAYER)
    assert editor.errors_of(MAIN) == []
    assert editor.errors[address_of(PLAYER)] == []


EXPECTED = re.compile(r"(.*?):(\d+):(\d+): error (E\d+): (.*)")


def test_same_errors_as_check(editor):
    """Each file of tests/errors gives the errors of azur check, noted in NAME.expected."""
    count = 0
    for name in sorted(os.listdir("tests/errors")):
        path = f"tests/errors/{name}"
        if not name.endswith(".azr"):
            continue
        with open(path, "rb") as file:
            content = file.read()
        try:
            text = content.decode("utf-8")
        except UnicodeDecodeError:
            continue  # An editor only sends valid text.
        with open(path[:-4] + ".expected", encoding="utf-8", newline="\n") as file:
            expected = EXPECTED.findall(file.read())
        editor.open(path, text)
        errors = editor.errors_of(path)
        editor.close(path)
        assert len(errors) == len(expected), f"{path}: {errors}"
        lines = text.split("\n")
        found = set()
        for error in errors:
            start = error["range"]["start"]
            line = lines[start["line"]].encode("utf-16-le")[:2 * start["character"]]
            column = len(line.decode("utf-16-le")) + 1
            found.add((start["line"] + 1, column, error["code"]))
        wanted = {(int(line), int(column), code)
                  for file, line, column, code, _ in expected if file == path}
        assert wanted <= found, f"{path}: {wanted - found} missing in {found}"
        count += 1
    assert count > 100, count


# --- Renaming ---

def apply(changes, texts):
    """The texts by path after the edits, and the number of edits."""
    count = 0
    changes = {address.replace("%3A", ":"): edits for address, edits in changes.items()}
    for path in texts:
        edits = changes.pop(address_of(path), [])
        lines = texts[path].split("\n")
        for edit in sorted(edits, key=lambda e: list(e["range"]["start"].values()), reverse=True):
            start, end = edit["range"]["start"], edit["range"]["end"]
            line = lines[start["line"]]
            lines[start["line"]] = line[:start["character"]] + edit["newText"] + line[end["character"]:]
            count += 1
        texts[path] = "\n".join(lines)
    assert changes == {}, changes
    return count


def test_rename(editor):
    code = "bob.hp += 1\n  local f = function() return bob.hp end\n  print(`{bob.hp} {f()}`)"
    for mark, new, count, wanted in [
        ("bo|b.hp += 1", "alice", 6, "`{alice.hp} {f()}`"),
        ("bob.h|p += 1", "life", 8, "{ name = name, life = hp or 100 }"),
        ("dou|ble(1)", "twice", 2, "function twice(n"),
        ("bob:he|al(1)", "cure", 2, "Player.cure(self"),
        ("local q: Po|int = p", "Place", 5, "function Place.move(self: Place"),
        ("play|er.create(\"a\")", "people", 4, "people.create(\"Bob\")"),
        ("local q: player.Pla|yer = bob", "Person", 7, "export function Person.heal(self: Person"),
        ("player.cre|ate(\"a\")", "build", 3, "player.build(\"Bob\")"),
    ]:
        text, offset = with_code(mark + "\n  " + code)
        editor.change(MAIN, text)
        place = at(MAIN, text, offset)
        prepared = editor.ask("textDocument/prepareRename", place)
        assert prepared["start"]["line"] == place["position"]["line"], prepared
        result = editor.ask("textDocument/rename", {**place, "newName": new})
        texts = {MAIN: text, PLAYER: PLAYER_TEXT}
        found = apply(result["changes"], texts)
        content = texts[MAIN] + texts[PLAYER]
        assert found == count and wanted in content, f"{mark}: {found} edits\n{content}"


ALIAS_TEXT = """type Point = { x: int }
-- Some points.
type Path = {Point}
type Way = Path?

function first(path: Path, way: Way): Point
  local move: Path = path
  return move[1]
end
"""


def test_alias(editor):
    editor.change(MAIN, ALIAS_TEXT)
    use = ALIAS_TEXT.index("Path, way")
    hover = editor.ask("textDocument/hover", at(MAIN, ALIAS_TEXT, use))
    assert "type Path = {Point}" in hover["contents"]["value"], hover
    assert "Some points." in hover["contents"]["value"], hover
    result = editor.ask("textDocument/definition", at(MAIN, ALIAS_TEXT, use))
    assert result["range"]["start"] == {"line": 2, "character": 5}, result
    for place, count, wanted in [(use, 4, "type Way = Route?"),
                                 (ALIAS_TEXT.index("Point}"), 3, "type Path = {Route}")]:
        result = editor.ask("textDocument/rename",
                            {**at(MAIN, ALIAS_TEXT, place), "newName": "Route"})
        texts = {MAIN: ALIAS_TEXT}
        assert apply(result["changes"], texts) == count and wanted in texts[MAIN], texts


ENUM_TEXT = """enum Shape = {
  -- A disk.
  Circle(radius: float),
  Rect(width: float, height: float),
  Empty,
}
type Alias = Shape

function area(shape: Shape): float
  match shape
    case Circle(r) then return r
    case Rect(w, h) then return w * h
    case Empty then return area(Shape.Circle(1.0)) + area(Alias.Rect(1.0, 2.0))
  end
end

function main()
end
"""


def test_enum(editor):
    editor.change(MAIN, ENUM_TEXT)
    assert editor.errors_of(MAIN) == [], editor.errors_of(MAIN)
    for word, wanted in [("Circle(r)", "Shape.Circle(radius: float)"),
                         ("Circle(1.0)", "A disk."),
                         ("Shape)", "enum Shape = {\n  Circle(radius: float),\n"),
                         ("Empty then", "Shape.Empty"), ("w * h", "w: float")]:
        hover = editor.ask("textDocument/hover", at(MAIN, ENUM_TEXT, ENUM_TEXT.index(word)))
        assert wanted in hover["contents"]["value"], f"{word}: {hover}"
    for word, count, wanted in [("Circle(1.0)", 3, "case Other(r)"), ("Shape.C", 4, "Other.Circle"),
                                ("w * h", 2, "case Rect(Other, h)"), ("radius", 1, "Circle(Other:")]:
        result = editor.ask("textDocument/rename", {
            **at(MAIN, ENUM_TEXT, ENUM_TEXT.index(word)), "newName": "Other"})
        texts = {MAIN: ENUM_TEXT}
        assert apply(result["changes"], texts) == count and wanted in texts[MAIN], texts


def test_enum_completion(editor):
    cases = {"Circle", "Rect", "Empty"}
    for code, wanted in [("local s = Shape.|", cases), ("local s = Shape.Ci|", cases),
                         ("print(Alias.|)", cases), ("match shape case | end", cases),
                         ("match shape case Ci| then end", cases),
                         ("match shape case Empty then case | then end", cases),
                         ("local s = Sha|", {"Shape", "Alias", "match"}),
                         ("match shape case Circle(r) then r| end", {"r", "case"})]:
        text, offset = without_mark(ENUM_TEXT + "function use(shape: Shape)\n  " + code +
                                    "\nend\n")
        editor.change(MAIN, text)
        items = editor.ask("textDocument/completion", at(MAIN, text, offset))
        labels = {item["label"] for item in items}
        assert wanted <= labels, f"{code}: {labels}"
        assert wanted != cases or labels == cases, f"{code}: {labels}"
    text, offset = without_mark(ENUM_TEXT + "function use()\n  print(Shape.Rect(1.0, |))\nend\n")
    editor.change(MAIN, text)
    result = editor.ask("textDocument/signatureHelp", at(MAIN, text, offset))
    assert result["signatures"][0]["label"] == "Rect(width: float, height: float)", result
    assert result["activeParameter"] == 1, result


def test_match_field(editor):
    """In a table, match is a field and not a block."""
    text, offset = without_mark("type Options = { match: int, enum: int }\n"
                                "function take(o: Options, n: int) end\n"
                                "function main()\n  take({ match = 1, enum = 2 }, |)\nend\n")
    editor.change(MAIN, text)
    result = editor.ask("textDocument/signatureHelp", at(MAIN, text, offset))
    assert result is not None and result["activeParameter"] == 1, result


def test_refused_rename(editor):
    for code, new, reason in [
        ("bo|b.hp = 1", "names", "already declared"),
        ("bo|b.hp = 1", "local", "is not a name"),
        ("bo|b.hp = 1", "a b", "is not a name"),
        ("bo|b.hp = 1", "", "is not a name"),
        ("bob.h|p = 1", "name", "name"),
        ("dou|ble(1)", "after", "already defined"),
        # n would then designate the variable of the block, without any error.
        ("if true then local n = bob print(bo|b.hp + n.hp) end", "n", "something else"),
        ("pri|nt(1)", "write", "belongs to Azur"),
        ("names:ins|ert(1, \"a\")", "add", "library of Azur"),
        ("print(1) |", "x", "no name"),
        ("bo|b.hp = = 1", "alice", "correct the errors"),
    ]:
        text, offset = with_code(code)
        editor.change(MAIN, text)
        message = editor.answer("textDocument/rename", {**at(MAIN, text, offset), "newName": new})
        assert reason in message["error"]["message"], f"{code}: {message}"


# --- Messages ---

# --- Several files ---

def write(name, text):
    path = os.path.join(FOLDER, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="") as file:
        file.write(text)
    return path


def rename_at(editor, path, marked, new):
    text, offset = without_mark(marked)
    editor.change(path, text)
    message = editor.answer("textDocument/rename", {**at(path, text, offset), "newName": new})
    return text, message


def test_rename_swap(editor):
    """One use is lost and another one gained: their number is the same."""
    _, message = rename_at(editor, MAIN, "function main()\n  local y = 0\n  if true then\n"
                           "    local x| = 1\n    print(y)\n    if true then\n      local y = 2\n"
                           "      print(x)\n    end\n  end\nend\n", "y")
    assert "something else" in message["error"]["message"], message


def test_wrong_project(editor):
    """A wrong azur.toml gives an error, and the rest still works."""
    write("wrong/azur.toml", "garbage\n")
    text, offset = without_mark("function main()\n  local names = { 1 }\n  names:|\nend\n")
    path = write("wrong/main.azr", text)
    editor.open(path, text)
    assert editor.errors_of(path)[0]["code"] == "E0187", editor.errors_of(path)
    items = editor.ask("textDocument/completion", at(path, text, offset))
    assert "insert" in {item["label"] for item in items}, items
    editor.close(path)


def test_other_computer(editor):
    """Opening a file must not contact the computer that it names."""
    for name in ["//azur-absent.invalid/share/x", "/\\\\azur-absent.invalid/share/x"]:
        editor.change(MAIN, f'import "{name}" as x\nfunction main() end\n')
        start = time.perf_counter()
        [error] = editor.errors_of(MAIN)
        assert error["code"] == "E0156", error
        assert time.perf_counter() - start < 1, name


def test_foreign_rename(editor):
    """The files of a package and of the library cannot be changed, even open."""
    write("project/azur.toml", 'format = 1\nname = "project"\nversion = "1.0.0"\n')
    package = write("project/pkg/dep/dep.azr", "export function plus() end\n")
    library = os.path.join(os.path.dirname(COMPILER), "std", "json.azr")
    with open(library, encoding="utf-8", newline="") as file:
        library_text = file.read()
    name = "export function decode"
    for path, marked, reason in [
        (package, "export function pl|us() end\n", "belongs to a package"),
        (library, library_text.replace(name, name + "|", 1), "library of Azur"),
    ]:
        editor.open(path, "")
        _, message = rename_at(editor, path, marked, "other")
        assert reason in message["error"]["message"], message
        assert editor.errors_of(path) == []
        editor.close(path)


def test_new_files(editor):
    """Files that are open but not saved yet, which import each other."""
    first, second = (os.path.join(FOLDER, name) for name in ["new_a.azr", "new_b.azr"])
    editor.open(first, 'import "new_b" as b\nfunction main() b.go() end\n')
    assert len(editor.errors_of(first)) == 1
    editor.open(second, "export function go() end\n")
    assert editor.errors_of(first) == []
    write("new_b.azr", "")
    editor.change(second, "\n\nexport function go() end\n")
    assert editor.errors_of(first) == []
    text = "\n\nexport function go() end\n"
    result = editor.ask("textDocument/rename", {**at(second, text, 18), "newName": "run"})
    [edits] = [edits for uri, edits in result["changes"].items() if uri.endswith("new_b.azr")]
    assert edits[0]["range"]["start"] == {"line": 2, "character": 16}, result
    os.remove(second)
    editor.change(second, 'import "new_a" as a\nexport function go() end\n')
    assert editor.errors_of(first) != []  # A cycle, and not an infinite reading.
    editor.close(first)
    editor.close(second)


def test_mark(editor):
    """The editors do not show the mark at the start of some files of Windows."""
    write("marked.azr", "\ufeffexport function foo() end\n")
    text, offset = without_mark('import "marked" as m\nfunction main() m.fo|o() end\n')
    editor.change(MAIN, text)
    result = editor.ask("textDocument/definition", at(MAIN, text, offset))
    assert result["range"]["start"] == {"line": 0, "character": 16}, result


def test_many_errors(editor):
    editor.change(MAIN, "function main()\n" + "  print(unknown)\n" * 150 + "end\n")
    lines = {error["range"]["start"]["line"] for error in editor.errors_of(MAIN)}
    assert lines == set(range(1, 101)), lines


def test_links(editor):
    """A link to a device never ends. A link out of the project is not followed to rename."""
    if os.name == "nt":
        return  # Making a link there needs special rights.
    os.symlink("/dev/zero", os.path.join(FOLDER, "endless.azr"))
    editor.change(MAIN, 'import "endless" as e\nfunction main() end\n')
    assert editor.errors_of(MAIN)[0]["code"] == "E0156"
    write("outside/lib.azr", "export function go() end\n")
    os.makedirs(os.path.join(FOLDER, "inside"))
    os.symlink("../outside/lib.azr", os.path.join(FOLDER, "inside", "lib.azr"))
    path = write("inside/main.azr", "")
    editor.open(path, "")
    _, message = rename_at(editor, path, 'import "lib" as l\nfunction main() l.g|o() end\n', "run")
    assert "outside of the project" in message["error"]["message"], message
    editor.close(path)


def test_messages(editor):
    message = editor.answer("textDocument/unknown", {})
    assert message["error"]["code"] == -32601, message
    editor.tell("$/cancelRequest", {"id": 1})
    editor.tell("textDocument/didChange", {})
    editor.tell("textDocument/didClose", {"textDocument": {"uri": "file:///absent.azr"}})
    for parameters in [None, {}, [], {"textDocument": 3}, at("absent.azr", "", 0)]:
        for method in ["completion", "hover", "signatureHelp", "definition"]:
            assert not editor.ask("textDocument/" + method, parameters), method
        for method in ["rename", "prepareRename"]:
            assert "error" in editor.answer("textDocument/" + method, parameters), method
    editor.is_lower = True
    assert editor.ask("textDocument/hover", at(MAIN, "", 0)) is None
    editor.is_lower = False
    # A position outside of the text is the end of the line, or of the text.
    editor.change(MAIN, "function main() end")
    for position in [{"line": 99, "character": 0}, {"line": 0, "character": 9999},
                     {"line": -1, "character": -1}, {"line": 1e300, "character": 0.5}]:
        editor.ask("textDocument/completion",
                   {"textDocument": {"uri": address_of(MAIN)}, "position": position})
    for content in [b"{", b"[" * 100000, b"\"\\ud800\"", b"\xff\xfe", b"3", b"{\"id\":1,}"]:
        editor.send_bytes(b"Content-Length: %d\r\n\r\n" % len(content) + content)
        if content not in (b"3", b"\"\\ud800\""):  # JSON, but not a message: nothing to say.
            assert editor.receive()["error"]["code"] == -32700, content[:20]
    # A text that is not in a file yet.
    address = "untitled:Untitled-1"
    text, offset = without_mark("function main() local s = \"é\" s.| end")
    editor.tell("textDocument/didOpen", {"textDocument": {"uri": address, "text": text}})
    items = editor.ask("textDocument/completion", {
        "textDocument": {"uri": address}, "position": position_of(text, offset)})
    assert "trim" in {item["label"] for item in items}, items
    assert address in editor.errors


def main():
    shutil.rmtree(FOLDER, ignore_errors=True)
    os.makedirs(os.path.join(FOLDER, "inner"))
    for path, text in [(PLAYER, PLAYER_TEXT), (MAIN, "function main() end\n"),
                       (os.path.join(FOLDER, "inner", "deep.azr"), "export function f() end\n")]:
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(text)
    editor = Editor(COMPILER)
    editor.open(MAIN, "")
    failures = 0
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            try:
                test(editor)
            except (AssertionError, ValueError, KeyError) as error:
                print(f"FAILED {name}: {error}")
                failures += 1
    editor.stop()
    sys.exit(1 if failures > 0 else 0)


main()
