# Signing the Windows executables, not just the installers

Status: scripts landed, opt-in (`sign_release.cmd <V> --binaries`), not yet rehearsed with the real token.
Landed: `package_windows.ps1` (shared MSI and zip recipe, called by `deploy_windows.cmd`),
`signing_manifest.txt`, `signing_thirdparty.txt`, `signing_lists.py` and its CI test, `sign_tree.ps1`,
`repack_signed.ps1`, `sign_with_saved_pin.ps1 -Tree`, and `check_release_signatures.ps1 -Binaries`.
Rehearsed 2026-12-06 on the release machine with the real token, locally and without uploading: the published
v2026.12.0 x64 zip was verified against `SHA256SUMS`, 16 executables were signed and verified (Valid, CN=Randy
Hollines, timestamped), third-party DLLs stayed unsigned, and the MSI and zip were rebuilt in 155 s with only the
signed files and `signing.txt` changed. Not yet rehearsed: ARM64, signing the rebuilt MSI, the upload, and
SHA256SUMS regeneration (all outward-facing; they need a throwaway release or the first live use).
Still to do: make `--binaries` the default and update SIGNING.md, the release skill and README.

## The gap

`tools/cicd/sign_release.cmd` signs the two `.msi` files and nothing else. Checked on the
published v2026.12.0 x64 portable zip with `Get-AuthenticodeSignature` (2026-12-06):

| In the zip | Signed |
|---|---|
| `bin/obc.exe obr.exe obd.exe obi.exe obb.exe obu.exe`, `app/ObLauncher.exe`, `lib/native/misc/obn.exe` | no |
| `lib/native/libobjk_*.dll` (crypto, diags, lame, ml, odbc, onnx, opencv, sdl) | no |
| Microsoft `msvcp140*.dll`, `vcruntime140*.dll`, `concrt140.dll`, `onnxruntime*.dll` | yes, by Microsoft |
| `opencv_world*.dll`, `SDL2*.dll`, `libogg`, `libopus`, `libtiff`, `libwebp`, `libmodplug`, `libmp3lame`, `nghttp2` | no (third party) |

Both packages are built from one staging tree. `deploy_windows.cmd` runs `wix build` over
`core/utils/setup/objeck.wxs` (`<Files Include="$(var.SourceDir)\**" />`) and then
`Compress-Archive` over the same tree, so the MSI carries the same unsigned executables. The MSI
container is signed; the files inside it are not. What that costs a user: SmartScreen and
antivirus products judge a downloaded zip's executables by their own signature, and an installed
`obr.exe` shows no publisher.

Signing does not by itself remove a SmartScreen prompt (reputation builds up per certificate and
per file hash), so do not promise that. It gives a verifiable publisher on every first-party
binary, which the zip currently has nowhere.

## What to sign, and what not to

Sign first-party PE files only. Signing a third-party DLL with our certificate would claim
authorship of code we did not write, and a Microsoft-signed DLL must not be re-signed.

First-party: `obc obr obd obi obb obu obn` `.exe`, `ObLauncher.exe`, `libobjk_*.dll`.
The list lives in `tools/cicd/signing_manifest.txt` (one path pattern per line, relative to the
tree), and a test fails if the tree holds a PE that is neither in the manifest nor in a second list,
`tools/cicd/signing_thirdparty.txt`. A new native library cannot then ship unsigned by accident, and a
new third-party DLL cannot be signed by accident. `.obe`, `.obl` and `.obs` are bytecode or source,
not PE files, and are not signed.

## Why this cannot move into CI

The key is on a SafeNet eToken and is not exportable; a hosted runner has no USB port
([SIGNING.md](../../SIGNING.md)). So whichever design is chosen, some signing happens on the
release machine after the build. The only question is where the packaging happens relative to it.

## Options

**A. Sign the finished packages (today).** Cheap, but it can only sign the MSI container. Rejected as
the answer to this problem.

**B. Local repack from a signed tree (recommended).** After publish, on the release machine:
1. Download the published `objeck-windows-<arch>_<V>.zip` and extract it (this is the exact staging
   tree CI packaged).
2. Sign every file the manifest names, one `signtool` run per architecture (SHA-256, Sectigo
   timestamp, certificate chosen by thumbprint, as `sign_release.cmd` does).
3. Verify each with `signtool verify /pa`, and check no byte outside the signed files changed.
4. Package from the signed tree with the same two commands CI uses, extracted into
   `tools/cicd/package_windows.ps1` and called by both `deploy_windows.cmd` and the repack, so
   there is one recipe: `wix build ... objeck.wxs` (WiX 5.0.2 pinned, as in `release-build.yml`)
   and `Compress-Archive`.
5. Sign the new MSI (today's step), upload the MSI and zip with `--clobber`, regenerate
   `SHA256SUMS`, and let `resign-manifest.yml` re-sign the manifest (today's steps).

One token session covers the executables and the MSI, so the existing unattended path
(`token_pin.ps1`, `auto_sign.ps1`) still works unchanged. WiX is the only new tool on the release
machine (`dotnet tool install --global wix --version 5.0.2`). `signtool` can sign ARM64 files on an
x64 host and `wix build -arch arm64` does not run the target code, so the machine that signs does
not need ARM64 hardware.

**C. Two-phase CI.** CI stops before packaging, the release machine signs the tree and uploads it, a
second workflow packages it. WiX stays on the runner and the packages are reproducible, but a
release then cannot publish until a token is plugged in, and the publish path gains a second
workflow to keep green. Worth revisiting only if B's local WiX build ever disagrees with CI's.

**D. A cloud signing service** (Azure Trusted Signing, a hosted HSM) would let CI sign everything and
removes the token. It needs a different certificate and an identity-validation process, and it ends
the "plug the key in" control the maintainer wants today. Not recommended now.

## What B changes in the repository

| File | Change |
|---|---|
| `tools/cicd/package_windows.ps1` | new: the MSI and zip recipe, taken from `deploy_windows.cmd` lines 1188-1252 |
| `core/release/deploy_windows.cmd` | call it instead of inlining the commands |
| `tools/cicd/signing_manifest.txt`, `signing_thirdparty.txt` | new: first-party and third-party PE lists |
| `tools/cicd/sign_tree.ps1` | new: sign the manifest's files in a tree, verify each, refuse any file not listed |
| `tools/cicd/sign_release.cmd` | per architecture: download the zip, extract, `sign_tree.ps1`, `package_windows.ps1`, then today's MSI signing and upload |
| `tools/cicd/check_release_signatures.ps1` | also verify the executables inside the published zips, and inside each MSI (`msiexec /a` administrative extract), against the manifest |
| `tools/cicd/test_signing_manifest.py`, CI `tools` job | fail if a PE in a built tree is on neither list |
| `.claude/skills/release/SKILL.md`, `SIGNING.md`, `README.md` note | replace "the executables inside the zips are not signed" |

`update_sha256sums.ps1` and `resign-manifest.yml` need no change: they already regenerate and
re-sign the manifest from whatever assets are on the release.

## Failure policy

Unchanged from `auto_sign.ps1`: never retry after a signing failure, because a token locks after a few
wrong passwords. The repack is the new place something can go wrong after a successful signing, so it
must fail closed: if `wix build` or the zip step fails, leave the published packages untouched (the
upload is the last step) and say which step to resume from. Signing is idempotent per tree, so a
resume does not sign twice.

## Checks that make it trustworthy

1. After the upload, download the published zip and MSI and run `Get-AuthenticodeSignature` on every
   manifest file: all `Valid`, all by `CN=Randy Hollines`, all timestamped.
2. Compare the file list of the repacked zip with the original: identical names, only the signed
   files' bytes differ.
3. Install the repacked MSI silently on a clean machine and run `obr --version` and a regression
   subset from the installed tree; the five-platform gate (`verify_platform.cmd`) is not enough
   because it tests the unsigned tree CI built.
4. Verify the signed `SHA256SUMS` against every published asset (gate 4, already there).

## Rollout

1. Land the scripts and the manifest test with no behaviour change (the manifest test alone already
   catches unlisted binaries).
2. Rehearse on a non-release tag that cannot publish, using a throwaway GitHub release in a fork or
   a draft, with the real token and the real certificate. A rehearsal needs the token plugged in.
3. First live use on the next release, with the token armed by the maintainer, running through
   `release_finish.sh`; keep today's MSI-only path as `--msi-only` until one release has gone through.

## Decisions and open questions

- ~~Is the Sectigo certificate EV or OV?~~ Answered from the signed v2026.12.0 MSI: it is a standard
  (OV, individual-validated) code-signing certificate, `CN=Randy Hollines, O=Randy Hollines, S=Colorado, C=US`,
  issued by `Sectigo Public Code Signing CA R36`, policy `2.23.140.1.4.1` (the baseline code-signing
  policy; EV would show `2.23.140.1.3`), valid 2025-05-25 to 2028-05-25. SmartScreen reputation therefore
  builds up over time and a prompt can persist for a while after signing; an EV certificate would remove
  it at once. Renewal is due before 2028-05-25 (update `THUMBPRINT` in `sign_release.cmd`).
- **Decided (maintainer, 2026-12-06): yes.** The portable zip carries a `signing.txt` naming the
  certificate subject, issuer and thumbprint, so a user can check the publisher without relying on the OS dialog.
- **Decided (maintainer, 2026-12-06): yes.** One rehearsal with the real token and certificate before the first
  live release is acceptable; the maintainer arms the key for it.
