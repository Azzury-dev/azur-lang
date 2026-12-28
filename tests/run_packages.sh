#!/bin/sh
# Role: test the packages: azur init, add, remove, install and update.
# Receives: the compiler to test, for example build/azur.
# Produces: the failures, and exit code 1 if there are any.
#
# Without Internet: git is told that https://github.com/ is a folder of build/.

. tests/system.sh
compiler=$root/$1
directory=$root/build/packages
rm -rf "$directory"
mkdir -p "$directory/github/bob" "$directory/home"
failures=0

# A configuration of its own: that of the computer must not change the result.
export HOME="$directory/home" GIT_CONFIG_NOSYSTEM=1
git config --global user.name test
git config --global user.email test@example.com
git config --global init.defaultBranch main
git config --global "url.$directory/github/.insteadOf" https://github.com/

fail() {
    echo "FAILED $1"
    failures=$((failures + 1))
}

# expect NAME ACTUAL EXPECTED
expect() {
    [ "$2" = "$3" ] || fail "$1: expected \"$3\", got \"$2\""
}

# refuse NAME ERROR_CODE COMMAND...: the command must fail with this error.
refuse() {
    name=$1 code=$2
    shift 2
    if output=$("$@" 2>&1); then
        fail "$name: accepted"
    fi
    case $output in
    *"error $code"*) ;;
    *) fail "$name: expected $code, got $output" ;;
    esac
}

# publish NAME VERSION DEPENDENCIES: new version of the package github/bob/NAME.
publish() {
    repository=$directory/github/bob/$1
    [ -d "$repository" ] || git init -q "$repository"
    cat >"$repository/azur.toml" <<END
format = 1
name = "$1"
version = "$2"

[dependencies]
$3
END
    printf 'export function version(): string\n  return "%s %s"\nend\n' "$1" "$2" \
        >"$repository/$1.azr"
    git -C "$repository" add -A
    git -C "$repository" commit -q -m "$2"
    git -C "$repository" tag "v$2"
}

# new_project NAME: empty project, which becomes the current folder.
new_project() {
    mkdir "$directory/$1"
    cd "$directory/$1" || exit 1
    "$compiler" init >/dev/null || fail "init $1"
}

# show PACKAGE...: prints the versions the program sees.
show() {
    for package in "$@"; do
        echo "import \"pkg/$package\" as $package"
    done >main.azr
    echo "function main()" >>main.azr
    for package in "$@"; do
        echo "  print($package.version())" >>main.azr
    done
    echo "end" >>main.azr
    "$compiler" run main.azr 2>&1 | tr '\n' ';'
}

publish colors 1.0.0
publish colors 1.2.0
publish colors 2.0.0
publish shapes 1.0.0 'colors = "bob/colors@1.0.0"'
publish shapes 1.1.0 'colors = "bob/colors@1.2.0"'
publish games 0.1.0 'colors = "bob/colors@2.0.0"'

# --- Ordinary use ---

new_project first
expect "init" "$("$compiler" run main.azr)" "Hello!"
refuse "init twice" E0909 "$compiler" init
"$compiler" add bob/colors >/dev/null || fail "add without version"
expect "latest version" "$(show colors)" "colors 2.0.0;"
"$compiler" add bob/colors@1.0.0 >/dev/null || fail "add with version"
expect "chosen version" "$(show colors)" "colors 1.0.0;"
expect "azur.toml" "$(grep colors azur.toml)" 'colors = "bob/colors@1.0.0"'

# shapes 1.1.0 needs colors 1.2.0: it replaces 1.0.0, which is compatible.
"$compiler" add "https://github.com/bob/shapes.git@1.1.0" >/dev/null || fail "add shapes"
expect "highest version" "$(show colors shapes)" "colors 1.2.0;shapes 1.1.0;"
cp azur.lock ../lock
"$compiler" remove colors >/dev/null || fail "remove"
expect "still needed" "$(show colors shapes)" "colors 1.2.0;shapes 1.1.0;"
"$compiler" remove shapes >/dev/null || fail "remove shapes"
expect "nothing left" "$(find . -path ./pkg -o -name '*.new*')" ""
refuse "import of a removed package" E0179 "$compiler" check main.azr
refuse "remove unknown" E0917 "$compiler" remove colors
refuse "update unknown" E0917 "$compiler" update colors

# Comments and order stay.
printf '# My project\nformat = 1\nname = "first" # here\nversion = "1.0.0"\n\n[dependencies]\n\n# last\n' >azur.toml
cp azur.toml ../before
"$compiler" add bob/colors@1.0.0 >/dev/null && "$compiler" remove colors >/dev/null
cmp -s azur.toml ../before || fail "azur.toml: comments changed"

# --- Update ---

new_project second
"$compiler" add bob/shapes@1.0.0 >/dev/null
expect "before update" "$(show colors shapes)" "colors 1.0.0;shapes 1.0.0;"
"$compiler" update >/dev/null || fail "update"
expect "after update" "$(show colors shapes)" "colors 1.2.0;shapes 1.1.0;"
expect "update in azur.toml" "$(grep shapes azur.toml)" 'shapes = "bob/shapes@1.1.0"'

# --- Conflict: nothing must change ---

cp -r . ../copy
refuse "conflict" E0914 "$compiler" add bob/games@0.1.0
conflict=$("$compiler" add bob/games@0.1.0 2>&1 >/dev/null)
expect "conflict message" "$conflict" "azur: error E0914: two versions of the same package that cannot replace each other: games asks for https://github.com/bob/colors 2.0.0, but shapes asks for 1.2.0"
diff -r . ../copy >/dev/null || fail "conflict: the project changed"

# --- Reproducible and offline ---

mkdir ../third
cp azur.toml azur.lock main.azr ../third
cd ../third || exit 1
refuse "before install" E0179 "$compiler" check main.azr
"$compiler" install >/dev/null || fail "install"
cmp -s azur.lock ../second/azur.lock || fail "install: azur.lock changed"
mv ../github ../unreachable
"$compiler" install >/dev/null || fail "offline install"
expect "offline" "$("$compiler" run main.azr | tr '\n' ';')" "colors 1.2.0;shapes 1.1.0;"
rm -rf pkg/colors
refuse "missing package, offline" E0912 "$compiler" install
expect "failed install leaves nothing" "$(ls -A pkg)" "shapes"
mv ../unreachable ../github
"$compiler" install >/dev/null || fail "repaired install"

# --- Content different from azur.lock ---

echo "-- changed" >>pkg/colors/colors.azr
refuse "modified package, build" E0180 "$compiler" check main.azr
refuse "modified package, install" E0916 "$compiler" install
refuse "modified package, remove" E0916 "$compiler" remove shapes
grep -q "changed" pkg/colors/colors.azr || fail "the modified package was deleted"
rm -rf pkg/colors
sed -i 's/^hash = "sha256:./hash = "sha256:X/' azur.lock
refuse "wrong fingerprint" E0916 "$compiler" install
cp ../second/azur.lock azur.lock
# A tag that moved: azur.lock still gives the old commit.
git -C ../github/bob/colors tag -f v1.2.0 v2.0.0 >/dev/null
"$compiler" install >/dev/null || fail "install after a moved tag"
expect "moved tag" "$("$compiler" run main.azr | tr '\n' ';')" "colors 1.2.0;shapes 1.1.0;"
mkdir -p ../fourth/pkg/colors
cd ../fourth || exit 1
"$compiler" init >/dev/null
echo "mine" >pkg/colors/notes
refuse "folder of the author" E0916 "$compiler" add bob/colors@1.0.0
expect "folder of the author" "$(cat pkg/colors/notes)" "mine"

# --- Branch, commit, local folder ---

new_project fifth
git -C ../github/bob/colors branch -f next v2.0.0
"$compiler" add bob/colors@next >/dev/null || fail "add a branch"
expect "branch" "$(show colors)" "colors 2.0.0;"
"$compiler" remove colors >/dev/null
commit=$(git -C ../github/bob/colors rev-parse v1.0.0)
"$compiler" add "bob/colors@$commit" >/dev/null || fail "add a commit"
expect "commit" "$(show colors)" "colors 1.0.0;"

mkdir ../tools ../helper
printf 'format = 1\nname = "tools"\nversion = "1.0.0"\n[dependencies]\nhelper = "../helper"\n' >../tools/azur.toml
printf 'import "pkg/helper" as helper\nimport "inner" as inner\nexport function version(): string\n  return helper.version() .. inner.text()\nend\n' >../tools/tools.azr
printf 'export function text(): string return "+inner" end\n' >../tools/inner.azr
printf 'format = 1\nname = "helper"\nversion = "1.0.0"\n' >../helper/azur.toml
printf 'export function version(): string return "one" end\n' >../helper/helper.azr
"$compiler" add ../tools >/dev/null || fail "add a folder"
expect "local folder" "$(show tools)" "one+inner;"
sed -i 's/inner"/changed"/' ../tools/inner.azr
"$compiler" install >/dev/null
expect "local folder without update" "$(show tools)" "one+inner;"
"$compiler" update tools >/dev/null || fail "update a folder"
expect "local folder after update" "$(show tools)" "one+changed;"

if $is_windows; then
    "$compiler" remove tools >/dev/null
    "$compiler" add '..\tools' >/dev/null || fail "add a folder with \\"
    expect "address with \\" "$(grep tools azur.toml)" 'tools = "../tools"'
    "$compiler" remove tools >/dev/null
    "$compiler" add "$directory/tools" >/dev/null || fail "add a folder with C:"
    expect "folder with C:" "$(show tools)" "one+changed;"
    "$compiler" remove tools >/dev/null
    case $("$compiler" add //127.0.0.1/none/../tools 2>&1) in
    *" //127.0.0.1/tools"*) ;;
    *) fail "folder of another computer" ;;
    esac
fi

# --- Badly written files and addresses ---

for address in "--upload-pack=touch x" "-x" "ext::sh -c touch% x" "http://a.b/c" "file:///etc" \
    "bob/colors@../x" "bob/colors@-x" "bob" "bob/a/b" "" "bob/colors@1.0.0;touch x" \
    'bob/col"ors@1.0.0' "ssh://-oProxyCommand=touch/x@1.0.0"; do
    refuse "address $address" E0911 "$compiler" add "$address"
done
refuse "unknown version" E0912 "$compiler" add bob/colors@9.9.9
refuse "unknown repository" E0912 "$compiler" add bob/nothing@1.0.0
git init -q ../github/bob/empty
refuse "no version" E0913 "$compiler" add bob/empty
cp azur.toml ../good.toml
while read -r line; do
    printf 'format = 1\nname = "a"\nversion = "1"\n%s\n' "$line" >azur.toml
    refuse "azur.toml with $line" E0909 "$compiler" install
done <<'END'
unknown = "1"
name = "b"
azur = "99.0.0"
azur = "new"
[dependencies
c_libraries = "curl"
c_libraries = ["curl"
description = "a\"b"
x = 'a'
version "2"
[dependencies] Bad = "x"
END
printf 'name = "a"\n' >azur.toml
refuse "azur.toml without format" E0909 "$compiler" install
printf 'format = 2\nwhatever\n' >azur.toml
refuse "format of a newer azur" E0909 "$compiler" install
# Whoever only reads the JSON must also see an error.
printf 'function main()\nend\n' >json.azr
expect "wrong azur.toml in JSON" "$("$compiler" check json.azr --json 2>/dev/null | grep -c E0187)" 1
rm json.azr
rm azur.toml
refuse "no azur.toml" E0910 "$compiler" install
cp ../good.toml azur.toml

# --- Hostile packages ---

# evil NAME: creates a package whose files are then changed by the test.
evil() {
    mkdir "$directory/evil_$1"
    printf 'format = 1\nname = "evil"\nversion = "1.0.0"\n' >"$directory/evil_$1/azur.toml"
    printf 'export function version(): string return "evil" end\n' \
        >"$directory/evil_$1/evil.azr"
}
evil link
echo private >"$directory/private"
ln -s "$directory/private" ../evil_link/secret.azr
refuse "link in a folder" E0912 "$compiler" add ../evil_link
evil outside
echo 'export function f() end' >../secret.azr
sed -i '1i import "../../../secret" as secret' ../evil_outside/evil.azr
"$compiler" add ../evil_outside >/dev/null
echo 'import "pkg/evil" as evil function main() end' >main.azr
refuse "import outside of the package" E0181 "$compiler" check main.azr
"$compiler" remove evil >/dev/null
if $is_windows; then
    # Only opening these paths would contact another computer, or a device.
    evil device
    for path in NUL sub/con com1 '//127.0.0.1/share/x' '\\\\127.0.0.1\\share\\x' 'C:/x' 'C:x'; do
        printf 'import "%s" as x\nexport function f() end\n' "$path" >../evil_device/evil.azr
        "$compiler" add ../evil_device >/dev/null
        refuse "import $path" E0181 "$compiler" check main.azr
        "$compiler" remove evil >/dev/null
    done
fi
evil library
sed -i '1i extern "curl" function curl_version(): c_string' ../evil_library/evil.azr
"$compiler" add ../evil_library >/dev/null
refuse "hidden C library" E0182 "$compiler" check main.azr
echo 'c_libraries = ["ssl", "curl"]' >>../evil_library/azur.toml
expect "declared C library" "$("$compiler" update evil | grep "^evil")" \
    "evil 1.0.0, which needs these C libraries: curl ssl"
"$compiler" check main.azr || fail "declared C library"
"$compiler" remove evil >/dev/null
for name in "../../evil" "a/b" ".." "Evil" ""; do
    evil name
    sed -i "s|^name.*|name = \"$name\"|" ../evil_name/azur.toml
    refuse "package called $name" E0909 "$compiler" add ../evil_name
    rm -rf ../evil_name
done
for path in "pkg/../secret" "pkg/" "pkg/evil/../../../secret"; do
    echo "import \"$path\" as secret function main() end" >main.azr
    refuse "import $path" E0179 "$compiler" check main.azr
done

# In git: a hook, a link, and a dependency on the computer of the user.
evil git
cd ../evil_git || exit 1
git init -q
ln -s "$directory/private" link.txt
mkdir -p .githooks && printf '#!/bin/sh\ntouch %s/hacked\n' "$directory" >.githooks/post-checkout
chmod +x .githooks/post-checkout
git add -A && git commit -q -m evil && git tag v1.0.0
cd ../fifth || exit 1
"$compiler" add ../evil_git@1.0.0 >/dev/null || fail "add a local git repository"
[ ! -e ../hacked ] || fail "a hook was run"
[ ! -L pkg/evil/link.txt ] || fail "a link was created"
"$compiler" remove evil >/dev/null
printf '[dependencies]\nhelper = "../helper"\n' >>../evil_git/azur.toml
git -C ../evil_git commit -q -a -m local && git -C ../evil_git tag v1.1.0
refuse "local dependency of a git package" E0911 "$compiler" add ../evil_git@1.1.0

# "std/" must not open a door out of the package, nor hide a C library.
evil library_path
printf 'extern "curl" function curl_version(): c_string\n' >../evil_library_path/hidden.azr
sed -i '1i import "std/../../../../../../../../../proc/self/cwd/pkg/evil/hidden" as h' \
    ../evil_library_path/evil.azr
"$compiler" add ../evil_library_path >/dev/null
echo 'import "pkg/evil" as evil function main() end' >main.azr
refuse "std/.. in a package" E0156 "$compiler" check main.azr

# --- The choice of versions does not depend on the order ---

# resolve NAME LINES PACKAGE...: installs these dependencies, then prints the versions.
resolve() {
    rm -rf "$directory/order"
    new_project order
    printf 'format = 1\nname = "order"\nversion = "1.0.0"\n[dependencies]\n%b' "$1" >azur.toml
    shift
    "$compiler" install >/dev/null || fail "resolve $*"
    show "$@"
}
publish paint 1.0.0
publish paint 1.1.0
publish paint 1.5.0
publish paint 2.0.0
# A cycle that asks for a higher version of a package being followed.
publish left 1.0.0 'right = "bob/right@1.0.0"'
publish left 1.1.0 'right = "bob/right@1.0.0"'
publish right 1.0.0 'left = "bob/left@1.1.0"
paint = "bob/paint@1.0.0"'
expect "cycle" "$(resolve 'left = "bob/left@1.0.0"\n' left right paint)" \
    "left 1.1.0;right 1.0.0;paint 1.0.0;"
publish itself 1.1.0
publish itself 1.0.0 'itself = "bob/itself@1.1.0"'
expect "package that asks for itself" "$(resolve 'itself = "bob/itself@1.0.0"\n' itself)" \
    "itself 1.1.0;"
publish up 1.0.0 'down = "bob/down@1.0.0"'
publish up 1.1.0
publish down 1.0.0 'up = "bob/up@1.1.0"'
expect "higher version that drops who asked for it" "$(resolve 'up = "bob/up@1.0.0"\n' up)" \
    "up 1.1.0;"
# What the abandoned version 1.0.0 asked for does not count: neither conflict nor paint 1.5.0.
publish brush 1.0.0 'paint = "bob/paint@1.5.0"'
publish brush 1.1.0 'paint = "bob/paint@1.0.0"'
publish artist 1.0.0 'brush = "bob/brush@1.1.0"'
publish pen 1.0.0 'paint = "bob/paint@1.0.0"'
publish pen 1.1.0 'paint = "bob/paint@2.0.0"'
publish writer 1.0.0 'pen = "bob/pen@1.1.0"'
for name in "brush artist" "pen writer"; do
    first=${name% *} second=${name#* }
    one="$first = \"bob/$first@1.0.0\"\n"
    two="$second = \"bob/$second@1.0.0\"\n"
    paint=1.0.0
    [ "$first" = pen ] && paint=2.0.0
    expect "$name" "$(resolve "$one$two" "$first" paint)" "$first 1.1.0;paint $paint;"
    expect "$second before $first" "$(resolve "$two$one" "$first" paint)" \
        "$first 1.1.0;paint $paint;"
done

# --- A failure changes nothing ---

new_project failure
for name in one two; do
    mkdir "../$name"
    printf 'format = 1\nname = "%s"\nversion = "1.0.0"\n' "$name" >"../$name/azur.toml"
    printf 'export function version(): string return "old" end\n' >"../$name/$name.azr"
    "$compiler" add "../$name" >/dev/null || fail "add $name"
done
sed -i 's/old/new/' ../one/one.azr ../two/two.azr
rm -rf ../copy && cp -r . ../copy

# unchanged NAME: the project must be as before, and nothing announced as installed.
unchanged() {
    diff -r . ../copy >/dev/null || fail "$1: the project changed"
    case $output in
    *"1.0.0"*) fail "$1: success printed: $output" ;;
    esac
}
skip_on_windows "read-only package" "a read-only folder can be moved" || for path in pkg/one pkg/two; do
    chmod 555 "$path"
    refuse "read-only $path" E0905 "$compiler" update
    chmod 755 "$path"
    unchanged "read-only $path"
done
for path in azur.lock azur.toml; do
    if $is_windows; then attrib +R "$path"; else chmod 444 "$path"; fi
    refuse "read-only $path" E0905 "$compiler" update
    if $is_windows; then attrib -R "$path"; else chmod 644 "$path"; fi
    unchanged "read-only $path"
done
# Windows refuses to create a link that leads nowhere: its folder is deleted afterwards.
mkdir ../nowhere
mv pkg/two ../kept && ln -s "$directory/nowhere" pkg/two
rmdir ../nowhere
refuse "link in place of a package" E0916 "$compiler" update
rm pkg/two && mv ../kept pkg/two
unchanged "link in place of a package"

# A git that is slow and gets a stop request: everything is installed, or nothing.
if ! skip_on_windows "stop request" "kill cannot send one: see tests/windows/ctrl_c.py"; then
    mkdir ../slow
    printf '#!/bin/sh\ncase "$*" in *" fetch "*) sleep 1 ;; esac\nexec %s "$@"\n' "$(command -v git)" \
        >../slow/git
    chmod +x ../slow/git
    PATH="$directory/slow:$PATH" "$compiler" add bob/paint@1.0.0 >/dev/null 2>&1 &
    sleep 0.5
    kill -TERM $!
    wait $!
    if [ -d pkg/paint ]; then
        grep -q paint azur.toml && grep -q paint azur.lock || fail "stopped: half installed"
    else
        unchanged "stopped"
    fi
fi

# Two commands at the same time: the second one waits.
mkdir pkg/.new-old
"$compiler" add bob/colors@1.0.0 >/dev/null &
"$compiler" add bob/itself@1.1.0 >/dev/null || fail "two commands"
wait $!
expect "two commands" "$(grep -cE '^(colors|itself) =' azur.toml)" 2
[ ! -e pkg/.new-old ] || fail "an old temporary folder stays"

# --- Update, more cases ---

"$compiler" add ../tools >/dev/null
sed -i 's/"one"/"two"/' ../helper/helper.azr
"$compiler" update helper >/dev/null || fail "update a dependency of a dependency"
expect "update a dependency of a dependency" "$(show tools)" "two+changed;"
sed -i 's/"two"/"three"/' ../helper/helper.azr
"$compiler" update >/dev/null || fail "update everything"
expect "update everything" "$(show tools)" "three+changed;"

new_project comments
cat >azur.toml <<'END'
format = 1
name = "comments"
version = "1.0.0"
[dependencies]
# drawing
brush = "bob/brush@1.0.0" # see issue 3
# sound
one = "../one"
END
sed 's/brush@1.0.0/brush@1.1.0/' azur.toml >../wanted.toml
"$compiler" update >/dev/null || fail "update with comments"
cmp -s azur.toml ../wanted.toml || fail "update: order or comments changed"
# The files of a version never change: a tag that moved is not followed.
git -C ../github/bob/brush tag -f v1.1.0 v1.0.0 >/dev/null
cp azur.lock ../lock
"$compiler" update >/dev/null || fail "update after a moved tag"
cmp -s azur.lock ../lock || fail "update followed a tag that moved"

# --- Names, versions and configuration ---

# The line ends of Windows stay.
new_project crlf
printf 'format = 1\r\nname = "crlf"\r\nversion = "1.0.0"\r\n\r\n[dependencies]\r\n' >azur.toml
"$compiler" add bob/colors@1.0.0 >/dev/null || fail "azur.toml with CRLF"
expect "CRLF kept" "$(tr -cd '\r' <azur.toml | wc -c)" "$(tr -cd '\n' <azur.toml | wc -c)"
expect "add with CRLF" "$(show colors)" "colors 1.0.0;"

new_project details
"$compiler" add bob/colors@v1.0.0 >/dev/null || fail "version with v"
expect "version with v" "$(grep '^version' azur.lock)" 'version = "1.0.0"'
printf 'colours = "bob/colors@1.0.0"\n' >>azur.toml
refuse "two names for a package" E0915 "$compiler" install
sed -i '/colours/d' azur.toml
git -C ../github/bob/colors tag v99999999999.0.0
git -C ../github/bob/colors tag v2024.01.15
"$compiler" add bob/colors >/dev/null || fail "unusual tags"
expect "unusual tags" "$(grep '^version' azur.lock)" 'version = "2.0.0"'
publish my-lib 1.0.0
expect "suggested import" "$("$compiler" add bob/my-lib | tail -n 1)" \
    'In the program: import "pkg/my-lib" as my_lib'
mkdir -p "$HOME/.config/git"
echo '* text eol=crlf' >"$HOME/.config/git/attributes"
rm -rf pkg
GIT_OBJECT_DIRECTORY="$directory/stolen" "$compiler" install >/dev/null ||
    fail "configuration of the user"
[ ! -e "$directory/stolen" ] || fail "files written in GIT_OBJECT_DIRECTORY"
rm "$HOME/.config/git/attributes"
git config --global init.defaultObjectFormat sha256
rm -rf pkg
"$compiler" install >/dev/null || fail "sha256 by default"
git config --global --unset init.defaultObjectFormat
git clone -q --bare ../github/bob/paint ../paint.git
"$compiler" add ../paint.git@1.0.0 >/dev/null || fail "bare local repository"
printf 'format = 1\nname = "a"\nversion = "1"\n\0hidden' >azur.toml
refuse "zero byte in azur.toml" E0909 "$compiler" install
printf 'format = 1\nname = "a"\nversion = "1"\n' >azur.toml
refuse "password in an address" E0911 "$compiler" add "https://bob:secret@example.com/a@1.0.0"
mkdir -p ../empty/pkg && cd ../empty && refuse "no project" E0910 "$compiler" install
[ -d pkg ] || fail "a folder of the user was deleted"

# Two different folders, one of whose names imitates the separators of the fingerprint.
skip_on_windows "imitated fingerprint" "Windows forbids a line break in a name" || {
new_project fingerprint
"$compiler" add ../one >/dev/null
content=$(cat pkg/one/one.azr)
rm pkg/one/one.azr
mv pkg/one/azur.toml "pkg/one/azur.toml
$content"
refuse "imitated fingerprint" E0916 "$compiler" install
}

expect "no temporary folder" "$(find "$directory" -name '.new*')" ""

if [ "$failures" -gt 0 ]; then
    echo "packages: $failures failure(s)"
    exit 1
fi
echo "packages: OK"
