# Objeck Language Release Process

**Version:** 2.3
**Last Updated:** 2026-12-24

This document is an overview of how an Objeck release is built and published with GitHub Actions, and of the steps that still happen by hand. The authoritative step-by-step procedure, with every gate, is the release skill: [`.claude/skills/release/SKILL.md`](../.claude/skills/release/SKILL.md).

## 📋 Table of Contents

1. [Overview](#overview)
2. [Prerequisites](#prerequisites)
3. [Quick Release Guide](#quick-release-guide)
4. [Detailed Workflow](#detailed-workflow)
5. [Manual Steps](#manual-steps)
6. [Troubleshooting](#troubleshooting)
7. [Manual Fallback](#manual-fallback)

---

## Overview

Building, packaging and publishing are automated with GitHub Actions: pushing a `vYYYY.M.P` tag starts them, and the GitHub Release is published about 25 minutes later with warm caches, or up to about 80 when the windows-arm64 leg has to rebuild OpenCV from source. Some steps are not automated: verifying every platform before the tag, Windows code signing, the playground deploy and the objeck.org API docs upload. See [Manual Steps](#manual-steps).

### What's Automated

✅ **Build Process**
- Windows x64/ARM64 (MSI + ZIP)
- Linux x64/ARM64 (TGZ)
- macOS ARM64 (`.pkg` installer and notarized `.zip`; a `.tgz` is still published so that older copies of `obu` can self-update)
- LSP package (ZIP, including the VS Code `.vsix`)

✅ **Code Signing (macOS only)**
- Developer ID signing of the macOS binaries and `.pkg`
- Notarization of the `.pkg` and `.zip`

✅ **Distribution**
- GitHub Releases (automatic upload, with a `SHA256SUMS` manifest)
- Sourceforge (mirrors the GitHub release through a GitHub webhook)

✅ **Documentation**
- API documentation generation (the `api-docs` artifact of the build run; `docs/api.zip` is not committed)

❌ **Not Automated** (see [Manual Steps](#manual-steps))
- Windows MSI signing (the certificate is on a hardware token)
- Playground deploy
- API documentation upload to objeck.org

---

## Prerequisites

### One-Time Setup (Already Done)

The release workflows use these GitHub Secrets (repository settings):

| Secret Name | Purpose | Required |
|-------------|---------|----------|
| `APPLE_CERTIFICATE_BASE64`, `APPLE_CERTIFICATE_PASSWORD` | macOS Developer ID Application certificate | ✅ Yes |
| `APPLE_INSTALLER_CERT_BASE64`, `APPLE_INSTALLER_CERT_PASSWORD` | macOS Developer ID Installer certificate | ✅ Yes |
| `KEYCHAIN_PASSWORD` | Temporary CI keychain | ✅ Yes |
| `APPLE_ID`, `APPLE_TEAM_ID`, `APPLE_APP_PASSWORD` | macOS notarization | ✅ Yes |
| `SOURCEFORGE_SSH_KEY`, `SOURCEFORGE_USERNAME` | Sourceforge SFTP upload | No — declared manual |
| `PLAYGROUND_HOST`, `PLAYGROUND_SSH_KEY` | Playground deploy | No — declared manual |
| `OBJECK_ORG_SSH_KEY`, `OBJECK_ORG_USER` | objeck.org API docs deploy | No — declared manual |
| `NTFY_TOPIC` | Push notification when a build fails | Optional |

Windows signing has no secret: it is done locally with a hardware token (see [SIGNING.md](../SIGNING.md)).

The `RELEASE_MANUAL_STEPS` repository **variable** (currently `sourceforge,playground,docs`) names the publish steps handled outside CI. `release-publish.yml` runs each of those jobs when its secrets are set, skips it when the step is listed in the variable, and fails it otherwise. `tools/cicd/check_release_config.sh` checks all of this before a tag.

**Note:** `GITHUB_TOKEN` is automatically provided by GitHub Actions.

### Developer Requirements

- Git command line tools and an authenticated GitHub CLI (`gh`)
- Write access to the repository
- Ability to create and push tags
- For signing: the Windows release machine, with the SafeNet eToken and the Windows SDK's `signtool`
- For the manual publish steps: SSH access to the playground host and upload access to objeck.org, both held outside the repository

---

## Quick Release Guide

### Pre-Release Checklist

Before tagging, ensure the following are updated (the `bump-version` and `update-docs` skills do most of it):

1. **Version string** in `core/shared/version.h` (`VER_NUM` and `VERSION_STRING`), and the same version in `core/release/update_version.ps1`, which `deploy_windows.cmd` regenerates `version.h` from
2. **Release notes** in `CHANGELOG.md`, `README.md`, `docs/readme.txt`, `docs/readme.html`, `docs/web/readme.html` and `programs/deploy/util/readme/readme.json.in` (regenerate `readme.json` from it)
3. **Download URLs** in `README.md` Quick Start section
4. **Web playground** version in `programs/web-playground/backend/app/config.py` (`objeck_version`). NOT `frontend/index.html` -- its version tag is an empty span filled at runtime from `/api/health`, so editing it does nothing
5. **LSP** (in this repository, under `tools/lsp`) — if `core/compiler/lib_src` changed, regenerate both copies of `objk_apis.json` (`tools/lsp/server/objk_apis.json` and `tools/lsp/clients/vscode/server/objk_apis.json`) with `tools/lsp/server/doc_json/gen_json.sh`; the release build does the rest
6. **Clean working tree** — no uncommitted changes, `.gitignore` up to date

### Creating a New Release

The release skill runs these steps with their gates; this is the outline.

1. **Pass the release train:** at the exact commit to be tagged, every target passes `tools/cicd/verify_platform.sh` / `tools\cicd\verify_platform.cmd`, a `release-build.yml` dispatch from a branch (a dry run) is green, and `tools/cicd/check_release_config.sh` and `tools/cicd/check_open_issues.sh <VERSION>` pass.

2. **Ensure your local repository is up to date:**
   ```bash
   git checkout master
   git pull origin master
   ```

3. **Create and push a version tag:**
   ```bash
   # Format: vYYYY.M.P (e.g., v2026.2.1)
   git tag v2026.2.1
   git push origin v2026.2.1
   ```

4. **Wait for automation:**
   - GitHub Actions automatically triggers both build and publish
   - Monitor progress at: https://github.com/objeck/objeck-lang/actions, or with `tools/cicd/watch_release.sh <VERSION>` (exit 0 = green, 1 = failed, 2 = still running when it stopped watching, which is not a failure)
   - Builds take 15–70 minutes; the windows-arm64 leg is the long one when its vcpkg cache misses
   - Publishing auto-triggers on build success (~10 minutes)

5. **Finish by hand:** sign the Windows installers and replace the generic GitHub Release body with the release notes (`tools/cicd/post_release.sh <VERSION> --sign --body <file>`), deploy the playground and upload the API docs. See [Manual Steps](#manual-steps).

6. **Verify the release:**
   - GitHub: https://github.com/objeck/objeck-lang/releases
   - Sourceforge: https://sourceforge.net/projects/objeck-lang/files/
   - API Docs: https://objeck.org/api/latest/
   - Playground: https://playground.objeck.org/api/health

---

## Detailed Workflow

### Step 1: Release Build (`release-build.yml`)

**Trigger:** Git tag matching `v*.*.*` (e.g., `v2026.2.1`), or a manual dispatch from a branch, which is a dry run: it cannot publish

**What Happens:**
1. **Version extraction** from git tag
2. **Version file updates** (automatic)
3. **Parallel platform builds:**
   - Windows x64 (MSI + ZIP)
   - Windows ARM64 (MSI + ZIP; cross-compiled on the x64 runner)
   - Linux x64 (TGZ)
   - Linux ARM64 (TGZ)
   - macOS ARM64 (`.pkg` and `.zip`, signed and notarized, plus the `.tgz`)
   - LSP package (ZIP)

   Every leg except Windows ARM64 then compiles and runs a small program with the toolchain it is about to ship, and checks that it reports the tag's version.
4. **API documentation generation** (a job that runs before the build jobs; its `api-docs` artifact is downloaded by each of them and deployed to objeck.org by Release Publish)
5. **macOS install test:** installs the `.pkg` on clean `macos-14` and `macos-26` runners; a failure fails the run, so nothing is published
6. **Artifact uploads** (retained for 7 days)

**Duration:** 15–70 minutes

**Monitoring:**
```bash
# View workflow status
gh run list --workflow=release-build.yml

# Watch live logs
gh run watch
```

### Step 2: Release Publish (`release-publish.yml`)

**Trigger:** Automatic when a Release Build of a `vYYYY.M.P` tag succeeds; builds of branches and of pre-release tags such as `v2026.9.2-rc1` are skipped (also supports manual dispatch)

**What Happens:**
1. **Download build artifacts**
2. **Binary renaming** with version numbers
3. **Signature check** of the Windows MSIs: it only reports, since CI cannot sign (see [Manual Steps](#manual-steps))
4. **GitHub Release creation:**
   - Release notes generation
   - Binary uploads, with a generated `SHA256SUMS`
   - Tag association
5. **Sourceforge upload** (runs when its secrets are set; currently declared manual)
6. **Playground deploy** (likewise; currently declared manual)
7. **API documentation deployment** (likewise; currently declared manual)

**Duration:** ~10 minutes

**Automatic Trigger:** The publish workflow runs automatically when a tag's Release Build completes successfully.

**Manual Trigger (fallback):**
```bash
# Get the run ID from the release build
RUN_ID=$(gh run list --workflow=release-build.yml --limit 1 --json databaseId --jq '.[0].databaseId')

# Trigger publish workflow
gh workflow run release-publish.yml \
  -f version=2026.2.1 \
  -f run_id=$RUN_ID
```

Or use the GitHub Actions UI:
1. Go to **Actions** → **Release Publish**
2. Click **Run workflow**
3. Enter version and run ID
4. Click **Run workflow**

**Post-Publish:** The generated GitHub Release body has no changelog. Replace it with release notes matching the format of previous releases (see `docs/readme.txt` for content) by passing the file to `post_release.sh --body`, which publishes it and checks that every file it names is a real asset.

---

## Manual Steps

These happen after `release-publish.yml` goes green. `tools/cicd/post_release.sh <VERSION>` checks the outcome of each (assets, binaries in every archive, signatures, `SHA256SUMS`, the release body, the playground, the site). Without `--sign`, `--body`, `--playground` or `--site` it changes nothing, except that it regenerates and re-uploads a `SHA256SUMS` that no longer matches the published files -- and then requests a re-signing, because regenerating the manifest invalidates its signature and `obu` refuses a manifest it cannot verify.

### 0. One command for everything after the tag

On the Windows release machine, from Git Bash, right after `git push origin v<VERSION>`:

```bash
tools/cicd/release_finish.sh <VERSION> --body release-notes.md
```

It waits for the build and the packages, signs the installers, deploys the playground and the site engine, runs every release gate, flips the README and objeck.org markers in a PR (merged only when its checks are all green), uploads the site pages and API docs, and re-runs the gates. `--dry-run` reports what each step would do without changing anything; `--from N` resumes at a step. The numbered sections below describe the pieces it runs.

### 1. Sign the Windows installers

The certificate is on a SafeNet eToken, so CI cannot sign. On the Windows release machine, with the token plugged in:

```bash
tools/cicd/post_release.sh <VERSION> --sign --body <release-notes.md>
```

`--sign` runs `tools/cicd/sign_release.cmd`, which downloads the published MSIs, signs them in a single `signtool` run (one token password prompt; `focus_token_logon.ps1` raises the "Token Logon" window if it opens out of sight) and verifies them, uploads them back and regenerates `SHA256SUMS` (signing changes the bytes); the token asks for its password. Regenerating the manifest invalidates `SHA256SUMS.minisig`, so it also triggers `resign-manifest.yml` and fails if that run does not succeed -- since #723 phase 3 a manifest whose signature does not verify is one `obu update` refuses outright. `post_release.sh` then re-checks the signatures, the manifest against the published files, and the signature against the published manifest. Details: [SIGNING.md](../SIGNING.md).

**Unattended signing.** To sign without anyone at the keyboard, save the token password once with `powershell -File tools\cicd\token_pin.ps1 -Set` (it is typed hidden, or imported once from a text file you made with `-Import <file> -DeleteSource`, which overwrites and deletes the plain text; keep that file out of synced folders such as Dropbox, because a synced copy outlives the delete; it is stored encrypted for your Windows account on that machine, in `%USERPROFILE%\.objeck\token_pin.dpapi`; check it with `sign_with_saved_pin.ps1 -Dir <folder> -WhatIf`). While that file exists `sign_release.cmd` uses it and never shows the prompt, after checking each installer against `SHA256SUMS`. `tools\cicd\auto_sign.ps1` does the whole job for the latest release when it is ready, and `auto_sign.ps1 -Install` runs it every 30 minutes. Two safety rules are deliberate: a signing failure is never retried (a wrong password locks a SafeNet token), and any process running as you on that machine can use the saved password while the token is plugged in, so unplug the token when you are not releasing if that matters. `token_pin.ps1 -Remove` returns to the interactive prompt. Log: `%USERPROFILE%\.objeck\auto_sign.log`.

### 2. Deploy the playground

Run `programs/web-playground/deploy/update.sh <VERSION>` on the playground host over SSH, or use the `deploy-playground` skill; `post_release.sh --playground` does the same. It is done when https://playground.objeck.org/api/health reports `v<VERSION>` and a program run through the playground reports the same version from `System.Runtime->GetVersion()`.

### 3. Upload the API docs to objeck.org

The tag build's `api-docs` artifact holds the generated docs as `api.zip` (`docs/api.zip` is not committed; `gh run download <build run> -n api-docs`). Upload the contents of its `api/` folder to objeck.org's `/api/latest/`, the only path the site serves; there are no per-version directories. It is done when https://objeck.org/api/latest/index.html shows `v<VERSION>` in its footer.

### 4. Update the Objeck-served site

objeck.org is served by Objeck itself: `programs/examples/site_server.obs` runs under `core/release/objeck-org-site.service` on the droplet (127.0.0.1:8081), with Caddy (`core/release/objeck-org.Caddyfile`) terminating TLS in front of it. A release therefore updates the site twice. The pages and `api/latest/` are uploaded by `release-publish.yml` through `core/release/deploy_website.sh` (step 3 above); the engine that serves them is the toolchain in `/opt/objeck-site/deploy`, which `post_release.sh <VERSION> --site` replaces with the release's own `objeck-linux-x64_<VERSION>.tgz` (the old tree stays as `deploy.prev`, `site_server` is recompiled from the tag, the service is restarted and rolled back if it does not answer). The same gate then reads the live site back: `readme.html` names the release, `api/latest` is stamped with it, and the engine on the box executes it. `SITE_HOST` (default `playground`, an ssh alias for root on the droplet) and `SITE_URL` (default `https://www.objeck.org`) override the target.

`deploy_website.sh` defaults to the user `objeckorg`, reads the live site at `https://www.objeck.org` (override with `--site-url`), and takes the key from `--key` or `OBJECK_ORG_KEY`. Run it with `--dry-run` first: it reaches the server and writes nothing. If it cannot connect it prints ssh's reason and what to do; a machine that talked to the old host keeps a stale key for the name (`ssh-keygen -R objeck.org` after checking the fingerprint against the server's `ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub`).

After the DNS cutover the CI deploy secrets must point at the droplet: `OBJECK_ORG_USER=objeckorg` (the key authorized for that user); the host name `objeck.org` then resolves to the droplet by itself.

Sourceforge is declared manual too, but needs nothing: it mirrors the GitHub release through a webhook.

---

## Troubleshooting

### Build Failures

**Problem:** A platform build fails

**Solution:**
1. Check the workflow logs: https://github.com/objeck/objeck-lang/actions
2. Review the specific step that failed
3. Common issues:
   - **Dependency installation failure** → Cached packages may be corrupted. Re-run workflow to refresh cache.
   - **Compilation error** → Fix code issues and push to master, then re-tag.
   - **Test failure** → Fix tests and re-push.

**Re-running:**
```bash
# Delete the tag
git tag -d v2026.2.1
git push origin :refs/tags/v2026.2.1

# Fix issues, commit, push

# Re-create tag
git tag v2026.2.1
git push origin v2026.2.1
```

### Code Signing Issues

**Problem:** `sign_release.cmd` fails, or `post_release.sh` reports an installer as unsigned

**Solution:**
1. Plug in the SafeNet eToken and check that its client software sees it
2. Check certificate expiration and renewal: `sign_release.cmd` selects the certificate by `THUMBPRINT`, which must match the one on the token (the comment above it has the command that prints the current value)
3. Check that `SIGNTOOL` in `sign_release.cmd` points at an installed Windows SDK
4. Verify timestamp server is accessible (`http://timestamp.sectigo.com`)

`tools/cicd/check_release_signatures.ps1 <VERSION>` reports the signature status of the published MSIs at any time.

### Upload Failures

**Problem:** A Sourceforge, playground or API docs job fails

**Solution:**
1. If the job says its credentials are not configured, its secrets are unset and the step is not listed in `RELEASE_MANUAL_STEPS`: set the secrets, or declare it manual (`gh variable set RELEASE_MANUAL_STEPS --body '<existing>,<step>'`)
2. Verify SSH keys are valid and not expired
3. Check network connectivity from GitHub Actions
4. Verify remote directories exist and have write permissions
5. Can be skipped using workflow inputs if needed

**Skip uploads:**
```bash
gh workflow run release-publish.yml \
  -f version=2026.2.1 \
  -f run_id=$RUN_ID \
  -f skip_sourceforge=true \
  -f skip_playground=true \
  -f skip_docs_deploy=true
```

### Artifact Not Found

**Problem:** Release publish can't find build artifacts

**Solution:**
1. Ensure the release build completed successfully
2. Verify the run ID is correct
3. Check artifact retention (7 days by default)

**Finding the correct run ID:**
```bash
gh run list --workflow=release-build.yml --limit 5
```

---

## Manual Fallback

If the automated process fails completely, you can build and publish by hand.

### Emergency Manual Release

1. **Build locally:**
   ```bash
   # Windows
   cd core/release
   deploy_windows.cmd x64 deploy
   deploy_windows.cmd arm64 deploy

   # Linux
   ./deploy_posix.sh x64 deploy
   ./deploy_posix.sh arm64 deploy

   # macOS
   ./deploy_macos_arm64.sh deploy
   ```

2. **Sign MSI files** (with the eToken plugged in; select the certificate by the thumbprint in `tools/cicd/sign_release.cmd`, since `/a` can pick another certificate in the store):
   ```cmd
   signtool sign /tr http://timestamp.sectigo.com /td sha256 /fd sha256 /sha1 <thumbprint> setup.msi
   ```

3. **Rename binaries:**
   ```bash
   # Build rename tool
   obc -src programs/deploy/util/deploy_rename.obs -lib misc
   obr deploy_rename.obe <directory> <version>
   ```

4. **Generate `SHA256SUMS`** over the renamed, signed files (`sha256sum * > SHA256SUMS`) and publish it with them

5. **Upload manually:**
   - GitHub Releases: https://github.com/objeck/objeck-lang/releases/new
   - Sourceforge: Use SFTP client
   - objeck.org: Use rsync/scp

---

## Version Numbering

Objeck uses calendar versioning: `YYYY.M.P`

- **YYYY**: Year (e.g., 2026)
- **M**: Month (1-12, no leading zero)
- **P**: Release number within the month, starting at 0

**Examples:**
- `2026.2.0` - First release of February 2026
- `2026.2.1` - Second release of February 2026
- `2026.12.0` - First release of December 2026

**Git Tags:**
Always prefix with `v`: `v2026.2.1`

---

## Continuous Integration

Every push to `master`, and every pull request against it, triggers the CI build workflow (`ci-build.yml`), which:

1. Builds all 5 platforms in parallel
2. Runs test suites
3. Runs regression tests
4. Generates build artifacts

**Purpose:** Catch issues early before release

**Monitoring:**
- Status badges on README
- GitHub Actions dashboard
- A failure on `master` opens or updates a tracking issue, and sends a push notification when `NTFY_TOPIC` is set

---

## Release Checklist

Use this checklist for each release:

- [ ] All tests passing on master (CI green)
- [ ] Version number updated in `core/shared/version.h` and `core/release/update_version.ps1`
- [ ] Release notes updated in `CHANGELOG.md`, `README.md`, `docs/readme.txt`, `docs/readme.html`, `docs/web/readme.html`, `readme.json.in`
- [ ] Download URLs in `README.md` point to new version
- [ ] Web playground version updated (`backend/app/config.py`, `objeck_version`)
- [ ] Both copies of `objk_apis.json` regenerated if `core/compiler/lib_src` changed
- [ ] `check_release_config.sh` and `check_open_issues.sh` pass
- [ ] Every target verified at the commit to be tagged (`verify_platform`), and a release build dry run is green
- [ ] Git tag created and pushed (`git tag vX.Y.Z && git push origin vX.Y.Z`)
- [ ] Release build workflow completed successfully
- [ ] Release publish workflow completed (auto-triggered)
- [ ] Windows MSIs signed, `SHA256SUMS` regenerated **and re-signed** (`post_release.sh --sign`; gate `[4b]` must pass, or `obu update` refuses the release)
- [ ] GitHub Release body updated with proper release notes (`post_release.sh --body`)
- [ ] GitHub Release verified with all platform assets
- [ ] Playground deployed and reporting the new version
- [ ] Sourceforge mirror shows the release
- [ ] API docs uploaded to objeck.org (`/api/latest/` shows the new version)
- [ ] Downloads tested on at least one platform

---

## Support

- **Issues:** https://github.com/objeck/objeck-lang/issues
- **Step-by-step procedure:** `.claude/skills/release/SKILL.md`
- **CI/CD Architecture:** See `docs/CI_CD.md`
- **Code Signing:** See `SIGNING.md`
- **Workflow Files:** `.github/workflows/`

---

## Changelog

| Version | Date | Changes |
|---------|------|---------|
| 2.3 | 2026-12-24 | Restored the signing paths that control characters had corrupted |
| 2.2 | 2026-09-19 | Windows signing is a local post-publish step; added the manual steps (signing, playground, API docs), the release train and `RELEASE_MANUAL_STEPS`; macOS ships `.pkg` + `.zip`; points at the release skill for the procedure |
| 2.1 | 2026-02-26 | Added pre-release checklist, clarified auto-trigger, LSP update step |
| 2.0 | 2026-02-10 | Fully automated CI/CD release process |
| 1.0 | 2024-xx-xx | Manual release process |
