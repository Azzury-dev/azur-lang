# Publishing a version

1. **Write the version.** Put the same number, for example `1.2.0`, in `src/version.h`
   (`AZUR_VERSION`) and in `editors/vscode/package.json`. Add the summary to `docs/progress.md`,
   commit, push on `main`, and wait for the tests to be green.
2. **Push a tag.** First a candidate, to try it, then the version:
   ```
   git tag v1.2.0-rc1 && git push origin v1.2.0-rc1
   git tag v1.2.0 && git push origin v1.2.0
   ```
3. **Check the page** https://github.com/Azzury-dev/azur-lang/releases, about 20 minutes later. It
   holds five files: `setup.exe`, `.zip`, `.tar.gz`, `.vsix` and `SHA256SUMS`. A tag with `-rc` gives a
   pre-release, that GitHub does not offer as the latest version. Install the files of the final
   version too: they are built again, perhaps with a more recent LLVM 23 than the candidate.

The number in the files has no `-rc1`: `azur --version` says `1.2.0` for a candidate too.

## If something fails

Nothing is published if a test fails on one of the two systems, or if the tag and the two numbers
differ. Correct, then push another tag: `-rc2`, or a new number. Never move a tag that was published:
some people may already have its files.

If only GitHub had a problem, *Re-run failed jobs* is enough. If the job `publish` stopped in the
middle, first delete the draft that it left on the page of the releases.

## What protects the releases

- Only `release.yml` publishes, for a tag pushed by the account Azzury-dev. Its job `publish` is the
  only one with the right to write, and it runs no code of the project.
- A pull request from another repository runs the tests without any secret nor right to write.
  Never use `pull_request_target`, which would give them.
- The actions used are designated by their commit: nobody can change them behind a version number.
- **To do once**, in the settings of GitHub: *Rules*, *New tag ruleset*, target `v*`, and forbid to
  create, move and delete these tags, except for the administrators. As long as only one account can
  write to the repository, nothing else is needed. With a second one, this rule is the real
  protection: they could change the condition of `release.yml` in their own tag.

## What the files contain

| File | Made by |
| --- | --- |
| `azur-VERSION-windows-x64-setup.exe` | `release/package.sh` and `windows/setup.iss`, with Inno Setup |
| `azur-VERSION-windows-x64.zip` | `release/package.sh`: the same files, without installation |
| `azur-VERSION-linux-x64.tar.gz` | `release/package.sh`, in Ubuntu 22.04 for the old computers |
| `azur-VERSION.vsix` | `make vscode` |

They contain LLVM, curl and other projects: `release/licenses.sh` adds their licenses. The version of
curl is in `release/build_curl.sh`, with its fingerprint. On Linux, OpenSSL is the one of Ubuntu 22.04.
Both also go into the programs that use `std/http`: a security update of one of them needs a new
version of azur.
Windows shows a warning for `setup.exe`, because it is not signed: a certificate must be bought.
