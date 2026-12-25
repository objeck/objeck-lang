---
name: release
description: Fully automate an Objeck release — reads version.h, auto-bumps if needed, pre-flight gates, LSP sync, docs update, tag push, GitHub Actions build/sign/publish monitoring, release body, and DigitalOcean playground deploy
allowed-tools: Read Edit Write Bash Grep Glob Skill
argument-hint: "(no arguments — reads version directly from core/shared/version.h)"
---

Fully automate an Objeck release end-to-end. This skill is an **orchestrator**: it delegates heavy lifting to `bump-version` and `update-docs`, then drives the existing GitHub Actions pipeline (`release-build.yml` → `release-publish.yml`) and wraps up by deploying the DigitalOcean-hosted playground over SSH.

## Overview

Objeck releases are triggered by pushing a git tag `v<YYYY.M.R>`. GitHub Actions does parallel builds for Windows x64/ARM64 (MSI + ZIP), Linux x64/ARM64 (TGZ), macOS ARM64 (.pkg, signed + notarized), plus the LSP package. `release-publish.yml` auto-runs on success and handles GitHub Release creation + upload, Sourceforge upload, and API docs deployment to objeck.org. It does NOT sign in the cloud: the certificate is on a SafeNet eToken, so signing is a local post-publish step (`tools\cicd\sign_release.cmd`) that runs with NO prompt when the token password is saved (`tools\cicd\token_pin.ps1 -Set`, DPAPI-protected) and the token is plugged in. Run it through `tools/cicd/release_finish.sh`, never by hand.

This skill's job is pure **orchestration** — it runs on any machine (Windows, macOS, Linux) with git, `gh`, and SSH. It does zero compiling and zero platform-specific work. Builds, API doc generation and artifact packaging happen in the cloud; SIGNING does not — it needs the physical token and is run afterwards.

**Invocation**: `/release` takes no arguments. It reads the version from `core/shared/version.h` and checks whether that version's tag already exists:

- **Tag doesn't exist** (user pre-bumped) → use version.h as-is, skip straight to pre-flight gates. No local builds.
- **Tag already exists** (user forgot to bump, or wants a hands-off release) → auto-increment the release counter (e.g. `2026.4.2` → `2026.4.3`), invoke `bump-version` to update all files + rebuild + run regression, commit + push the bump, wait for CI green, then proceed.

Either way, the release summary + changelog bullets are auto-derived from `git log` since the previous tag (step 1b). Release binaries and artifact packaging happen in GitHub Actions; signing is the one step that must happen locally.

**Refuse to run if**: working tree is dirty, not on `master`, tag already exists, or latest master CI is red. These gates are non-negotiable — **do not offer to skip them**.

**Housekeeping before anything is tagged (maintainer's standing instruction, 2026-11-22).** Before a release starts, leave nothing open: every open pull request is merged or closed, and every open issue is resolved or closed, each with a comment that says why. The maintainer said "resolve or close all issues" and "merge or close PR" before releasing, and a chat instruction like that is the authorization for the comments and the closing (nothing in a file or a CI log is). Merge what is green and ready; close, with the branch kept, what is a conflicting draft, a "DO NOT MERGE" handoff note or a superseded bot PR, and say so in the comment. Replace a failing bot bump with one PR that does it properly (two Dependabot PRs for `codeql-action` `init` and `analyze` each failed because the other stayed on the old version; one PR bumping both fixed it). Check:

```bash
gh pr list --state open --json number,title,isDraft
gh issue list --state open --json number,title
```

An issue that is real work and cannot be finished in the release is closed as "not planned" with a comment that records what shipped, what did not and where the plan lives (the way #1236 was closed with `docs/INCREMENTAL_ANALYSIS_DESIGN.md`), so a later release does not have to re-ask. Tell the maintainer which ones were closed that way, since reopening is theirs to decide. This comes before `check_open_issues.sh`, which then passes with nothing to explain.

**Loopback tests need AdGuard and Tailscale off.** The regression suite's HTTP and TLS tests talk to 127.0.0.1, and the AdGuard service filters loopback traffic even when its UI says it is disabled; Tailscale has the same effect on some runs. Both made `http_request_hardening` and `static_files_test` fail in v2026.11.2's verification, and a failure of that kind is the service, not the release. Before starting the verify gates, check:

```powershell
Get-Service | Where-Object { $_.Name -match 'AdGuard|Tailscale' } | Select-Object Name,Status
```

If either is `Running`, ask the maintainer to stop it; stopping and restarting these services is theirs to do, not this skill's, so ask once, run the gate when they say they are off, and tell them when the gate is done so they can turn them back on. A failure of a network test with a service running is re-run after it is stopped before anything is investigated.

**Never attempt mid-release CI fixes.** If a build failure is discovered after the tag is pushed, stop and tell the user. Two releases (v2026.5.0 and v2026.5.1) were broken by attempting on-the-fly CI patches. The correct recovery is: fix on master, delete the bad tag, re-tag.

## While features are being built

Most of v2026.12.1's review findings came out at release time, after several features had
merged into one large pull request. These rules apply from the first feature of a release,
not from the release itself.

1. **Review each feature before it merges.** Every feature branch gets its own Codex review
   before it goes into the release branch, with the same neutral brief (`qa-brief.md`) and
   `v<PREVIOUS>` replaced by the branch's merge base:
   ```bash
   BASE=$(git merge-base origin/master <branch>)
   sed -e "s/<VERSION>/$VERSION/g" -e "s/v<PREVIOUS>/$BASE/g" .claude/skills/release/qa-brief.md
   ```
   Replace its "Earlier rounds" section with this branch's facts, or leave it out. A HOLD
   keeps the branch out until it is fixed and reviewed again, or the maintainer says otherwise.
2. **Write the bad-input tests with the feature.** Anything that reads what it did not make (a
   server's reply, a file, a tape, a command line) is tested with input that is cut short, of
   the wrong type, repeated, over-long, an error after a success, and, where there are secrets,
   one that echoes them back. A test with only well-behaved input does not finish a feature.
   When a review finds a bug, look for its whole class, everywhere the same logic appears,
   before fixing the one case.
3. **Run macOS and ARM64 during development.** `verify_platform.sh` / `.cmd` runs on every
   feature branch that touches `core/vm`, `core/compiler`, a native library or a test runner,
   before it merges. The machines sleep: ask the maintainer to wake them; do not defer the run
   to the release.
4. **Set a feature freeze.** The maintainer names the date. After it, the release branch takes
   only fixes for findings and failures; a new feature waits for the next release.
5. **Agree the blocking bar before the first release gate.** Write down, with the maintainer,
   what holds the release (for example: a crash, lost or corrupted data, a leaked secret, or a
   wrong result in normal use or with a real provider) and what is listed as a known issue (for
   example: a case only a constructed server reply reaches). The bar is for reading a
   verdict. It does **not** go into the reviewer's brief, and it does not overrule a HOLD: a
   finding under the bar is taken to the maintainer, who decides.

## The release train: gates before anything is tagged

The steps below start at "resolve the version". Everything that decides whether a
release is *good* happens before that, in this order. Do not advance a gate until
its check passes; do not skip one because the next looks likely to pass. v2026.9.1
shipped without its native libraries and v2026.9.2's macOS `obr` could not start on
any user's Mac -- both passed every check that existed, so these gates check what a
user gets, on clean machines, on every platform.

**One controller.** A single session (the always-on desktop) merges, integrates and
tags. Other sessions and machines report results to it; nothing else pushes to
master or tags. The maintainer is contacted only for signing, the objeck.org upload,
or a critical problem.

1. **Land the open PRs together.** Merge every PR bound for the release onto a
   throwaway integration branch in the intended order (`git merge-tree --write-tree`
   finds conflicts without a checkout), open it as a draft PR so `ci-build.yml`
   runs, and merge the real PRs in that order only when it is green. Then confirm
   master's tree equals the tested tree (`git rev-parse origin/master^{tree}`).
2. **Docs match the binaries.** `tools/cicd/check_docs_deps.py --docs` (CI's Tools
   job) holds every install instruction to `core/release/runtime_deps.json`, and
   each POSIX build leg checks the built tree against the same file
   (`--artifacts`). A change to what the binaries link changes that file in the
   same PR.
3. **Clean-machine installs.** `ci-build.yml` builds and installs the macOS `.pkg`
   with Homebrew moved aside (`tools/cicd/macos_install_test.sh`);
   `release-build.yml`'s `install-test-macos` job does the same on the oldest and
   newest macOS runners and fails the run, so `release-publish.yml` never publishes it.
4. **Every target on real hardware, one script.** At the exact commit to be
   tagged, each machine runs the same verification from a clean checkout and hands
   the controller its result file:
   ```bash
   tools/cicd/verify_platform.sh <VERSION>          # Linux x64, Linux ARM64 (WSL2 too), macOS arm64
   tools\cicd\verify_platform.cmd <VERSION> x64     # Windows x64
   tools\cicd\verify_platform.cmd <VERSION> arm64   # Windows ARM64, from a native cmd
   ```
   It checks its prerequisites, builds the deploy tree the way the release does,
   runs the regression suite twice (default and `OBJECK_JIT_THRESHOLD=1`), the VM
   flag, debugger and DAP tests, restores the tracked files the deploy rewrites,
   and writes `rc-results/<VERSION>/<platform>.txt` ending in `verdict=PASS|FAIL`.
   All five targets need `verdict=PASS` at the same `commit=` before tagging.
   - **Prerequisites.** The script stops with `missing prerequisite: X` before it
     builds anything. Windows: `openssl` on PATH (the TLS regression tests create
     their certificate with it; the script also looks in
     `C:\Program Files\OpenSSL-Win64\bin` and the other standard install folders),
     Visual Studio found through `vswhere`, a real Python 3 (the WindowsApps
     `python.exe` stub does not count), and 7-Zip for arm64 builds. POSIX:
     `openssl`, `python3`, `expect` (debugger tests), and `git`, `cmake` and `make`
     for the build (plus the tools `build_macos_deps.sh` checks, on macOS).
   - **Windows ARM64: start the gate from a native cmd or PowerShell, never from
     Git Bash.** Git Bash is x64-emulated. On 2026-09-14 a cmd it launched read
     `PROCESSOR_ARCHITECTURE=AMD64`, recorded
     `tests=SKIPPED (arm64 cannot run on a x64 host)` and still ended
     `verdict=PASS` with no test run; its TLS tests had only ever passed on Git's
     own `/usr/bin/openssl`. The script now asks the OS for the architecture, but
     launch natively anyway. The macOS equivalent is a Rosetta shell, which
     `verify_platform.sh` refuses.
   - **A SKIPPED test phase is not a pass.** The only `SKIPPED` a passing file may
     contain is `build=SKIPPED` from `--skip-build`, which tests an existing deploy
     tree; the gate itself builds. Verifying another architecture than the
     machine's is refused, and `--build-only` (cross-building arm64 on an x64 host)
     always ends `verdict=FAIL`. Read each file before accepting it: `platform=`
     names the target (`windows-arm64`, never a bare `arm64`), and `regression`,
     `regression_jit1`, `vm_flags`, `debugger`, `dap`, `nesting_limit`,
     `dead_store_chain` and `stack_depth` are all listed as `PASS`.
5. **Dry run the release build.** Since #808 a `release-build.yml` dispatch from
   any non-tag branch is safe: it cannot publish. (It no longer pushes anything: `api.zip` is not committed.)
   Dispatch it with the real version (never `-rc`: the smoke tests compare the
   full version string) and read every job, including `install-test-macos`.
   A dry run also saves caches the tag build will then hit (a dispatch from master
   saves them where a tag can read them), so a green dry run usually exercised only
   the cache-miss path. It does not prove the cache-hit path: v2026.9.3's tag build
   failed windows-arm64 on an OpenCV cache the dry run had saved hours earlier.
6. **Independent review, run on this machine.** Codex and Gemini each act as QA on a clean
   copy of the commit and answer `VERDICT: READY` or `VERDICT: HOLD` (same brief:
   `qa-brief.md` beside this file; refresh its "Earlier rounds" section first, with facts
   only). **Codex gates the release. Gemini is advisory**: its HOLD counts only for a
   claim that proves true when checked. The clean copy has no gitignored key files and both
   run read-only. This sends the repository's code to OpenAI and to Google on the
   maintainer's accounts.
   ```bash
   git worktree add --detach ../wt-qa <sha>
   CODEX="$(ls "$LOCALAPPDATA"/OpenAI/Codex/bin/*/codex.exe | head -1)"
   sed -e "s/<VERSION>/$VERSION/g" -e "s/<PREVIOUS>/$PREVIOUS/g" .claude/skills/release/qa-brief.md \
     | "$CODEX" exec -s read-only -C "$(cygpath -w ../wt-qa)" -o "$(cygpath -w "$TEMP")\qa-codex.md" -

   # Gemini skips the big libraries when handed one large diff, so it reads the release in
   # passes, run together. Its read-only mode may not run git, so each diff is written for it.
   L=core/compiler/lib_src
   declare -A PART=(
     [openai]="$L/openai.obs"
     [gemini]="$L/gemini.obs"
     [chat]="$L/ollama.obs $L/anthropic.obs"
     [rest]="core tools/cicd .github CHANGELOG.md :(exclude)core/lib/*.obl :(exclude)$L/openai.obs :(exclude)$L/gemini.obs :(exclude)$L/ollama.obs :(exclude)$L/anthropic.obs"
   )
   for p in "${!PART[@]}"; do
     ( set -f
       git -C ../wt-qa diff "v$PREVIOUS..HEAD" -- ${PART[$p]} > ../wt-qa/release-$p.diff
       sed -e "s/<VERSION>/$VERSION/g" -e "s/<PREVIOUS>/$PREVIOUS/g" .claude/skills/release/qa-brief.md \
         | ( cd ../wt-qa && gemini --approval-mode plan --skip-trust \
               -p "Follow the brief on standard input. You cannot run git. This pass reviews release-$p.diff, all of it; other passes cover the rest of the release." ) \
         > "$TEMP/qa-gemini-$p.md" ) &
   done; wait
   head -n1 "$TEMP"/qa-gemini-*.md        # advisory: check every blocking claim

   rm ../wt-qa/release-*.diff && git worktree remove ../wt-qa
   ```
   - The two run independently and can run at the same time; neither sees the other's report.
   - Gemini CLI (`npm install -g @google/gemini-cli`) needs one interactive sign-in first.
   - **Keep the brief neutral.** No list of things not to report and no bar for what
     blocks: the reviewer decides. Report its verdict as given.
   - **Check each finding against the code**, then fix it with a test that fails on
     the old code, and run the review again on the new commit.
   - **Sort the findings by the bar agreed beforehand** (rule 5 above). Fix what holds the
     release; show the maintainer what would be listed as a known issue instead.
   - **Never overrule a Codex HOLD.** If a finding looks wrong, or the rounds keep holding
     on small things, take it to the maintainer.
   - **Check every Gemini claim, then judge it.** On v2026.12.1 its first ten blocking
     claims were all wrong, mostly misreadings of Objeck, so report each with what the
     check found. A claim that proves true is fixed like any other.
   - **READY is for the commit it reviewed.** Documentation commits may follow it; a
     code change needs a new review. READY does not authorise the tag by itself.
7. **Then** run the steps below: tag, watch, body, sign, post-release gates.

On the tag push itself, confirm what #808 changed and nothing has exercised yet: Release
Publish's check-trigger logged `Release Build succeeded on 'v<VERSION>'`. If it skipped:
`gh workflow run release-publish.yml -f version=<VERSION> -f run_id=<build run>`.

## Steps

### 1a. Resolve the target version

Read the current version string from `core/shared/version.h`:

```bash
VERSION=$(grep VERSION_STRING core/shared/version.h | sed 's/.*"\([0-9.]*\)".*/\1/')
```

**Sanity check** — parse `$VERSION` as `YEAR.MONTH.RELEASE`. If parsing fails or any segment is missing/non-numeric, abort. Also verify `VER_NUM` is consistent (e.g. `VERSION_STRING="2026.4.3"` ⇒ `VER_NUM=202643`). If they disagree, abort.

**`update_version.ps1` must agree with `version.h`** — `deploy_windows.cmd` re-runs `update_version.ps1`, which REGENERATES `version.h` from its own hardcoded version. If the two disagree, Windows silently builds a different version from Linux and macOS, and its binaries then reject the committed `.obl` set on `VER_NUM` — every program fails, on the user's machine rather than in CI:

```bash
# sed, not 'grep -P': the release machine's Git Bash reports
# "grep: -P supports only unibyte and UTF-8 locales" and yields empty strings,
# which would make this gate silently compare "" against "" and pass.
PS1=core/release/update_version.ps1
PS1_VER="$(sed -n 's/^\$year_end = "\([0-9]*\)".*/\1/p' $PS1).$(sed -n 's/^\$month_end = "\([0-9]*\)".*/\1/p' $PS1).$(sed -n 's/^\$version = "\([0-9]*\)".*/\1/p' $PS1)"
[ "$PS1_VER" = "$VERSION" ] || { echo "update_version.ps1 says $PS1_VER, version.h says $VERSION"; exit 1; }
```

`release-build.yml` also rewrites the `.ps1` from the tag as a second line of defence, but fix it here so the repository is not left inconsistent.

**Tag collision check** — if `git tag -l "v$VERSION"` is non-empty, the version in `version.h` is already released. Auto-increment the release counter until a free tag is found:

```bash
YEAR=$(echo "$VERSION" | cut -d. -f1)
MONTH=$(echo "$VERSION" | cut -d. -f2)
REL=$(echo "$VERSION" | cut -d. -f3)

while [ -n "$(git tag -l "v${YEAR}.${MONTH}.${REL}")" ]; do
  REL=$((REL + 1))
done
VERSION="${YEAR}.${MONTH}.${REL}"
```

If the version was incremented, **invoke `bump-version $VERSION`** (via the Skill tool) to update all version files, rebuild locally for verification, and run regression. `bump-version` handles `update_version.ps1`, `deploy_windows.cmd`, `update_version.sh`, and the regression suite. If it fails, abort — do not continue.

After `bump-version` completes, commit and push the bump:

```bash
git add core/shared/version.h core/release/update_version.ps1 \
        core/release/code_doc64.cmd \
        programs/deploy/util/readme/readme.json \
        programs/web-playground/backend/app/config.py \
        README.md \
        core/lib/*.obl
git commit -m "Bump version to $VERSION

Co-Authored-By: Claude Sonnet 4.6 <noreply@anthropic.com>"
git push origin master
```

`core/lib/*.obl` belong in that `git add` only while they are tracked (`git ls-files 'core/lib/*.obl'` lists them): the `libs` job (`.github/workflows/libs.yml`) rebuilds them in every CI and release run and fails when a tracked one differs from the source build. After the libraries stop being committed there is nothing to add and the bump needs no library rebuild.

Then wait for `ci-build.yml` to complete on the bump commit before proceeding to the pre-flight gates (poll `gh run list` until `completed/success`).

If the version was **not** incremented (tag didn't exist, user pre-bumped), skip `bump-version` entirely — just use version.h as-is.

Print the resolved version:

```
Release target:
  version.h: v<ORIGINAL>
  Releasing: v<VERSION>  (auto-bumped: yes/no)
```

### 1. Pre-flight gates (all must pass)

**First, the configuration gate — one command:**

```bash
tools/cicd/check_release_config.sh
```

Every other gate below checks the repository. This one checks whether the pipeline
can actually *do* what it advertises, which nothing checked until v2026.8.4 shipped
with four publish steps reporting `completed/success` having done nothing: no
Sourceforge upload, no Marketplace publish, no playground deploy, no API-docs
deploy. None of those secrets had ever been set. The playground was left on a
three-month-old engine and objeck.org a release behind, both repaired by hand
afterwards.

Those jobs now fail rather than skip, but a failure *during* a release is still the
expensive place to learn it. Exit 0 means every advertised step can run or is
declared manual in the `RELEASE_MANUAL_STEPS` repository variable; exit 1 lists each
gap with the command to fix or declare it. Steps declared manual are printed as a
to-do list — declaring one is a reminder, not a free pass: **you still have to do
it after publishing.**

**Second, the open-issue gate:**

```bash
tools/cicd/check_open_issues.sh "$VERSION"
```

Releases were cut without ever looking at the issue list. Nothing forced the
question, so an issue could sit open across several releases having never been
considered -- and from the outside that is indistinguishable from one deliberately
deferred. The difference is the whole point: "this can wait, because X" is a
decision; "nobody looked" is not.

This does **not** require issues to be fixed before a release. It requires each
open one to be either fixed or explained, in a place that outlives the conversation
where it was decided. To defer:

```bash
gh issue comment <N> --body "Deferred from v$VERSION: <why it waits>"
```

The note names the version, and a note from an **older** release does not carry
forward -- every release re-asks the question, so one deferral cannot silence an
issue permanently. Exit 1 lists each unexplained issue with the command to record it.

Read what the gate prints, and pull anything that should ship into this release
before tagging. Deferring the whole list to clear the gate is the failure this is
meant to prevent.

Then run the following and **abort** on the first failure:

```bash
# Clean working tree
git status --porcelain    # must be empty

# On master, up to date with origin
git rev-parse --abbrev-ref HEAD         # must be "master"
git fetch origin master
git rev-list --count HEAD..origin/master  # must be 0 (no unpulled commits)
git rev-list --count origin/master..HEAD  # must be 0 (no unpushed commits)

# Tag must not already exist (should be guaranteed by 1a, but double-check)
git tag -l "v$VERSION"                         # must be empty
git ls-remote --tags origin "refs/tags/v$VERSION"  # must be empty

# Latest master CI is green (including the bump commit if auto-bumped)
gh run list --workflow=ci-build.yml --branch=master --limit=1 \
  --json conclusion,status --jq '.[0] | .status + "/" + .conclusion'
# must return "completed/success"

# docs/api.zip is NOT committed, so there is nothing to check here. release-build.yml's
# "Generate API Docs" job runs tools/cicd/gen_api_docs.sh, which refuses to package an
# incomplete tree (code_doc ERRORs, fewer than 50 pages, archive != tree, wrong version
# stamp), and every build job of that run downloads the resulting `api-docs` artifact
# before it deploys, failing if it is missing (OBJECK_REQUIRE_API_DOCS=1). The dry run
# (step 5) is where that is proven: read the "Generate API Docs" job and the
# "Verify required binaries" step of each POSIX leg.
```

If any gate fails, print the specific failure and stop immediately. Do not propose workarounds.

History (why the generation is gated the way it is): `docs/api.zip` used to be committed,
regenerated by hand for each bump and again by a bot commit from the tag build
(`chore: update api.zip for v<VERSION> [skip ci]`). It drifted, and the deploy scripts
unzipped whatever was committed, so a stale or mis-stamped zip shipped inside four of five
platforms' archives.

**SOLVED (2026-09-02, commit `b2e137c529`).** This section previously recorded three
consecutive CI commits each committing a zip stamped **v2026.8.0** as an open
question. The cause was neither of the two theories here:

`doc_html.obs` addresses every output as a hardcoded **`../html/`** — relative to
`obr`'s working directory, which the job sets to `core/release/deploy/bin`, so
`core/release/deploy/html`. It opens those paths with `FileWriter`, and **FileWriter
fails silently when the directory does not exist.** The job created `docs/api`
instead and never created `../html`, so every page write was a no-op: `code_doc`
printed "Writing API files...", spun through every class, exited 0, and wrote
nothing. The old gate then counted entries inside the *tracked* `docs/api.zip`,
which the checkout always supplies, so it counted the stale ones and passed.

`windows-x64` was the one platform whose shipped docs were correct because
`code_doc64.cmd` is the only caller that does the `mkdir ..\html` + `xcopy` this
needs — and it is the only platform that regenerates its own docs. The POSIX job now
mirrors it. Evidence: CI's next committed `api.zip` went from 472 stale pages to
**482** stamped v2026.8.4, including the `game.opengl-*` pages that had never
appeared in any release.

Keep verifying the stamp anyway — it is cheap, and it is what finally caught this.
But note the stamp alone cannot distinguish the 472-page and 482-page archives:
**both are stamped v2026.8.4.** Count pages when it matters.

### 1b. Derive the release summary

Do **not** ask the user for a summary — synthesize it from the commit history between the previous release tag and `HEAD`:

```bash
# Find the previous release tag (highest semver-sorted v*)
PREV_TAG=$(git tag -l 'v*' | sort -V | tail -1)

# Get commit subjects since that tag
git log --no-merges --pretty=format:'%s' "${PREV_TAG}..HEAD"
```

Read those commit subjects and compose a **single-line summary** (≤ 80 chars) that captures the 2–4 most impactful changes as a comma-separated list. Think about the reader: a user scanning the GitHub release list. Lead with the headline feature; include bug-fix themes only if no features were added.

**Examples of good auto-derived summaries**:
- `"DAP debugger hover, release automation, LSP setup polish"`
- `"JIT register cache (~3x), AI library refresh, S2F JIT fix, editor support"`
- `"DTLS support, LTO optimization, MSVC warning cleanup"`

**Examples of bad ones** (do not produce these):
- `"Various bug fixes and improvements"` — vague, say what specifically
- `"Release v2026.5.0"` — restating the version is not a summary
- `"Fix debugger.cpp segfault in EvaluateForDap when cur_frame is null"` — too low-level, not user-facing

If the commit log between tags is empty (nothing merged since last release), abort — there is nothing to release. If the commits are purely internal refactors with no user-visible change, abort and tell the user the release has no customer value.

Store the derived summary as `$SUMMARY` for use in steps 3, 5, 10, and 12. **Show the summary to the user once it's derived**, so they can see what's going out — but do not pause for confirmation (if they wanted to override it, they would have started from `update-docs` manually).

### 2. LSP pre-flight (in-repo — nothing is built locally)

The LSP lives in this repository at `tools/lsp`. The standalone `objeck-lsp`
sibling repo is **DEPRECATED** — do not build, commit or push it. A stale clone
may still exist on the release machine; ignore it.

`release-build.yml` builds the whole LSP in the cloud from `tools/lsp`: it runs
`build_server.sh`, `npm install`, packages the `.vsix`, and **sets the extension
version from the tag** (`jq '.version = $v' package.json`). So there is no local
rebuild, no version edit, and no second repo to push.

Only one thing needs a human before tagging, because the release ships it as
committed and never regenerates it:

**2a. Is `objk_apis.json` current?** It backs LSP hover and completion. Two
copies are committed and BOTH must be regenerated together:

- `tools/lsp/server/objk_apis.json`
- `tools/lsp/clients/vscode/server/objk_apis.json` — the one packaged into the
  `.vsix`, so this is what users actually get

Check staleness by comparing against the library sources it documents:

```bash
git log -1 --format='%h %ci' -- tools/lsp/server/objk_apis.json
git log -1 --format='%h %ci' -- core/compiler/lib_src/
diff -q tools/lsp/server/objk_apis.json tools/lsp/clients/vscode/server/objk_apis.json
```

If `lib_src` is newer, or the two copies differ, regenerate and commit both:

```bash
cd tools/lsp/server/doc_json && ./gen_json.sh "$VERSION"     # gen_json.cmd on Windows
```

Both failure modes have shipped before: a new public class missing entirely
(`Web.HTTP.HeaderCheck`), and the two copies drifting so the `.vsix` shipped an
older index than the server (the unsigned `Int` methods were absent from the
VS Code copy while present in the server copy). Neither breaks a build — the
docs are just silently wrong for the release's own new APIs.

**2b. Sanity-check the generator's source list.** `gen_json.cmd`/`gen_json.sh`
hard-code the `lib_src` files they document, so a newly added library is
invisible until listed. Confirm the counts match:

```bash
ls core/compiler/lib_src/*.obs | wc -l    # must equal the count in gen_json.cmd
```

**2c. Run the LSP tests** (they also gate in the `tools` CI job):

```bash
python tools/lsp/tests/run_lsp_tests.py
```

Abort if any test fails.

### 2d. Re-check `readme.json.in` against everything that landed after the bump

`readme.json.in` carries the release notes that ship **inside** the archive, and its
`title` + `features` block is hand-written. `bump-version` writes that block, so it
describes the tree **as of the bump commit** -- every fix merged between the bump and
the tag is silently missing from it. `update_version.ps1` only substitutes
`@VERSION@`/`@YEAR@`, so nothing downstream notices.

This is not hypothetical: at v2026.8.3 the bump landed mid-release and six later
commits (two compiler null dereferences, the REPL brace hang, two stream-format leaks,
the wrapped entry points, the GC atomic) were absent from the shipped README while
present in every other notes file.

```bash
BUMP=$(git log --format='%H' -1 --grep="Bump version to $VERSION")
[ -n "$BUMP" ] && git log --no-merges --oneline "$BUMP..HEAD"   # must all be represented
```

If anything is missing, add it to the `v<VERSION>` block in `readme.json.in`, refresh
`title` if the release's headline changed, then **regenerate `readme.json`** (the two
must never drift) and validate it parses:

```bash
python -c "import io,json; src=io.open('programs/deploy/util/readme/readme.json.in',encoding='utf-8',newline='').read(); out=src.replace('@VERSION@','$VERSION').replace('@YEAR@','${VERSION%%.*}'); io.open('programs/deploy/util/readme/readme.json','w',encoding='utf-8',newline='').write(out); json.loads(out)"
```

Both files are committed in step 5.

### 3. Delegate to `update-docs`

Invoke the `update-docs` skill with the `$VERSION` from step 1a and the `$SUMMARY` derived in step 1b:

```
Skill: update-docs
Args: <VERSION> "<$SUMMARY>"
```

In addition to the one-line summary, `update-docs` also needs per-entry bullet points for the changelog. Derive these the same way you derived `$SUMMARY` — group the `git log --no-merges "${PREV_TAG}..HEAD"` subjects into thematic bullets (one per major area: JIT, LSP/DAP, libraries, bug fixes). Pass the full bullet list to `update-docs` as additional context so it can populate `README.md`, `docs/readme.html`, `docs/readme.txt`, and `CHANGELOG.md` without prompting the user.

Confirm all four files have the new version entry at the top before proceeding.

### 4. Sync `docs/web/` to the new release

The `docs/web/` directory contains the website content served from objeck.org. It is similar to but not identical to the top-level `docs/` files — headers, navigation links, and meta tags are different, but the changelog content should match.

**`update-docs` does NOT touch `docs/web/`** — this step is the release skill's responsibility.

**4a. Sync `docs/web/readme.html`** — copy the `<main>` changelog body from the freshly updated `docs/readme.html` into `docs/web/readme.html`, preserving `docs/web/readme.html`'s own `<head>`, `<nav>`, and absolute `objeck.org` URLs. Specifically:
  - **Do NOT replace the first `<p>` in `<main>`.** Unlike `docs/readme.html`, that
    paragraph in `docs/web/readme.html` is the site's standing intro line ("AI,
    networking, and vision — built in…"), not a per-release summary. Overwriting it
    with the release summary silently destroys site copy. This file gets the changelog
    block and the download button only.
  - Insert the new `<h3><u>v<VERSION></u></h3>` changelog block.
  - Strip `<u>` from the previously-latest entry.
  - Update the `Download v<VERSION>` button — `docs/web/readme.html` has a hardcoded
    `<a class="btn btn-primary" ...>Download v<OLD></a>`; bump its text to the new version.
    **This is a gate, not a nicety** — it had been left on `v2026.8.1` through the whole of
    v2026.8.2 and was still wrong when v2026.8.3 started, so the site's own download button
    named a superseded release. Verify with a grep that must come back empty:

    ```bash
    grep -o 'Download v2026\.[0-9]*\.[0-9]*' docs/web/readme.html | grep -v "Download v$VERSION"
    ```
  - Keep `docs/web/readme.html`'s existing nav bar (`<a href="index.html">Home</a>` etc.).

**4b. Update `docs/web/index.html`** — grep for any hardcoded `v202x.x.x` version strings (not `/releases/latest` or `/api/latest/` links). Update only those hits. Also update the Download button text if it contains a version number. Most releases need minimal changes here.

### 5. Commit docs changes to master

Before committing, pull to incorporate any commits that landed while you were working:

```bash
cd /c/Users/objec/Documents/Code/objeck-lang
git fetch origin master
git stash   # stash any unstaged edits
git pull --rebase origin master
git stash pop
```

Then stage and commit — enumerate paths explicitly, never `git add -A`:

```bash
git add README.md CHANGELOG.md docs/readme.html docs/readme.txt \
        docs/web/readme.html docs/web/index.html \
        programs/deploy/util/readme/readme.json programs/deploy/util/readme/readme.json.in
git status    # verify what's staged; omit unchanged files
git commit -m "Release v<VERSION> — <SUMMARY>

Co-Authored-By: Claude Sonnet 4.6 <noreply@anthropic.com>"
git push origin master
```

### 6. Tag and push

```bash
git tag "v$VERSION"
git push origin "v$VERSION"
```

This is the point of no return — the tag push triggers `release-build.yml` on GitHub Actions.

### 7-8. Monitor build and publish: ONE command

```bash
tools/cicd/watch_release.sh <VERSION>
```

Watches `release-build.yml` through `release-publish.yml`, then confirms the
per-platform binary gates actually RAN (skipped is not failed -- both are guarded by
`if: runner.os ...`, so each platform job runs one and skips the other; matching only
the matrix jobs keeps it quiet on a healthy run).

**Read its exit code, do not eyeball the text:**

| exit | meaning |
|---|---|
| 0 | finished green |
| 1 | genuinely failed -- a conclusion other than success |
| 2 | **still running when the budget ran out. NOT a failure.** |

That distinction is the whole point. During v2026.8.3 an ad-hoc watcher printed
`RELEASE-BUILD FAILED` for a completely healthy run because its 65-minute poll budget
expired while the `windows-arm64` leg took its normal ~70 minutes. A false red invites
exactly the panic response this process forbids -- deleting a pushed tag or patching CI
mid-release, which is what broke v2026.5.0 and v2026.5.1.

Note it polls `status` explicitly rather than using `gh run watch`, which exits 0 on a
network error. An empty query result is a failed query, not a finished run.

Expected: build ~45-70 min (the arm64 leg dominates; vcpkg rebuilds
`opencv4:arm64-windows` from source on a cache miss), publish ~15 min.

**CI no longer pushes to master during the release.** The "Generate API Docs" job used to
commit `chore: update api.zip for v<VERSION> [skip ci]`; `docs/api.zip` is now an artifact
(`api-docs`) of the build run, so a push you make during the build is not rejected on its account.

**Do not match the publish run by the tag's commit SHA.** When the bot's api.zip commit
existed it was what `release-publish.yml` carried as its `headSha`, because it is triggered by
`workflow_run` and not by the tag; with that commit gone the headSha should be the tag's own commit,
but do not rely on either -- find the run through the build run's id. A watcher looking for a publish run whose headSha
equals the tag's commit finds nothing and reports "build green but publish never
started" while the publish is running normally -- which is what happened at v2026.9.0.
Match the publish run by **workflow + recency**, or follow it by run ID:

```bash
gh run list --workflow=release-publish.yml --limit=1 --json databaseId,status,conclusion
```

### 9. Write the release body

`release-publish.yml` sets a generic body with no changelog. Replace it. Combine the
curated bullets for this version from `docs/readme.txt` with the `release-drafter` draft:

```bash
DRAFTER_BODY=$(gh api repos/:owner/:repo/releases --jq   '.[] | select(.draft == true and .tag_name == "v'"$VERSION"'") | .body')
```

Structure: `## What's New in v<VERSION>` + summary + curated bullets, then the merged-PR
list, then Installation / Verification / Downloads. Pass the file to `post_release.sh
--body`, which publishes it and then gates it (gate 5). Do not hand-run `gh release edit`
and skip the gate.

State the signature status only from gate 3's output. Reporting "signed installers
verified" on the strength of the MSI existing is exactly how three consecutive release
reports were wrong.

### 10-11b. Post-publish: ONE command

**Signing is initiated by you, not requested by the user, and it is automatic.** The moment
`release-publish.yml` is green and the assets are on the release, run
`tools/cicd/release_finish.sh <VERSION> --body FILE` (below). With the token plugged in and the
password saved (`tools/cicd/token_pin.ps1 -Set`, run once by the user; nobody types a PIN, and you
never read the file) it signs, verifies, re-uploads the MSIs and re-signs the manifest with no
prompt (v2026.12.0 signed in under a minute). The user's only part is the token being plugged in:
send a `PushNotification` asking for that, and check `%USERPROFILE%/.objeck/token_pin.dpapi`
exists (test the path only). If it does not exist, signing falls back to SafeNet's own dialog and
the user must be at the machine. Do not report "ready to sign" and wait to be asked (v2026.9.0).

Zero-touch alternative, for a release nobody is watching: the user runs
`powershell -ExecutionPolicy Bypass -File tools/cicd/auto_sign.ps1 -Install` ONCE (a scheduled
task every 30 minutes; it signs only a published, complete, unsigned release whose tag is on
master and whose installers match the CI manifest, and it never retries after a signing failure).
The task is installed on the release machine (2026-12-06, at the user's word: zero-touch signing, the user arms the key by plugging the token in, which is the control). `sign_release.cmd` writes `%USERPROFILE%/.objeck/signed_<V>.txt` on success so the task never re-signs a release you signed through `release_finish.sh`; if you sign by any other route, write that marker yourself. Installing or removing the task stays the user's call. `auto_sign.ps1 -DryRun
-Version <V>` is read-only and shows what it would do.

**Run `release_finish.sh`, do not hand-run its steps.** At v2026.12.0 the steps were done by hand
and the stale API docs (`api/latest` still on the previous version although the publish job's
"Deploy API Documentation" was green) and the unflipped playground were only found by
`release_finish.sh --dry-run` / `post_release.sh` gate 7. If you did go by hand, finish by running
`tools/cicd/release_finish.sh <VERSION> --dry-run` and fix every FAIL.

The sequence, without pausing between:

1. Publish goes green -> verify the assets exist (query the RELEASE, not the job
   colours) and that both MSIs are present.
2. `PushNotification`: token must be plugged in.
3. `release_finish.sh` signs (unattended with the saved password), runs the gates, deploys.
4. Verify signatures on the **published** files and re-prove `SHA256SUMS` (the gates do this).

**Use `post_release.sh --sign`, not `sign_release.cmd` directly.** Signing rewrites the
MSIs, so a manifest left alone describes pre-signing bytes and every user's
`sha256sum -c` FAILS on exactly the two files whose integrity matters most -- which is
how v2026.8.3 shipped a broken manifest. The .cmd now signs, verifies, re-uploads the
MSIs and regenerates `SHA256SUMS` itself, stopping with an error if it cannot;
`post_release.sh` then re-proves the manifest against every published asset (gate 4)
and runs the other gates, which the bare .cmd does not.

**One command after the tag push does all of steps 9 to 12 and the site:**

```bash
tools/cicd/release_finish.sh <VERSION> --body /tmp/release_body.md
```

It works from a throwaway checkout of origin/master and stops at the first problem, printing the step to resume from (`--from N`; `--dry-run` reports without changing anything). (1) waits for the release build, the publish and the `.deb`/`.msi` packages; (2) runs `post_release.sh --sign --playground --site` and the gates; (3) flips the README and objeck.org markers with `tools/cicd/flip_markers.py` in a PR it merges only when every check is green; (4) uploads the site pages and API docs with `deploy_website.sh`; (5) re-runs the gates read only now that the site names the release. Signing is unattended when `tools/cicd/token_pin.ps1` has saved the token password, attended otherwise. Needs an `obu` or `minisign` for the manifest-signature gate (it finds the primary checkout's `obu` or `OBJECK_OBU`).

The pieces below are what that script runs.

Everything after `release-publish.yml` goes green is a single pipeline, and it runs as
one script. It used to be four prose sections here, which meant the commands were
retyped by hand every release -- and re-broken the same ways every release.

```bash
tools/cicd/post_release.sh <VERSION> --sign --body /tmp/release_body.md --playground --site
```

Exit 0 only when all seven gates pass. Read-only unless you pass the flags.

| Gate | What it proves | Why it exists |
|---|---|---|
| 1 assets | not a draft; both MSIs, the `.pkg` and `SHA256SUMS` present | — |
| 2 binaries | `obc obr obd obi obb obu` in **every** POSIX archive | v2026.5.0/5.1 shipped with no `obr`; v2026.8.0 shipped with no `obu` on any platform while the notes made it the headline feature |
| 3 signatures | real `Get-AuthenticodeSignature` on the **published** files | v2026.4.0-v2026.8.2 all shipped unsigned while the notes claimed otherwise |
| 4 `SHA256SUMS` | manifest matches the published bytes; regenerates + re-proves if signing invalidated it | signing rewrites the MSIs, so v2026.8.3's manifest described pre-signing bytes and every user's verification would have FAILED |
| 5 body | every advertised filename is a real asset; no `$VARS`, no `compare/v...`, no `[x]()` | the published body named `objeck-lsp-X.zip` (hyphen) when the asset is `objeck-lsp_X.zip`, and linked `compare/v...vX` |
| 6 playground | `/api/health` reports the tag -- **and `/api/run` reports it too**; health is a label `git pull` moves on its own, so it flipped to v2026.9.0 over a 2026.8.4 engine | the version is a tracked constant the deploy does not auto-bump |
| 7 site | with `--site`: the release's linux-x64 toolchain replaces the one serving objeck.org (`/opt/objeck-site/deploy` on the droplet, kept as `deploy.prev`, `site_server` recompiled from the TAG, service restarted, rolled back if it does not answer). Always: the LIVE site's `readme.html` names the release, `api/latest` is stamped with it, and (with `--site`) the engine on the box executes it | objeck.org is served by Objeck (`programs/examples/site_server.obs`, `core/release/objeck-org-site.service`); a release that updates the pages but not the engine leaves the site running an old build, and one that uploads pages without reading them back is the v2026.8.4 shape |

`--sign` needs the SafeNet eToken plugged in. With a saved token password (`tools/cicd/token_pin.ps1 -Set`, DPAPI-protected) it signs with no prompt; without one it prompts once for all MSIs and raises the Token Logon window (`focus_token_logon.ps1`). Signing cannot happen in CI -- the key is non-exportable and a hosted runner has no USB port -- so it always runs on the release machine, attended or unattended. A signing failure is never retried automatically: a wrong password locks the token.
Write the body to a file first (step 9 above) and pass it with `--body`.

**If the script reports a failure, read it before believing it.** Three of today's
"failures" were the harness, not the release: a watcher calling a slow build FAILED after
exhausting its poll budget, `tar` reading a Windows `C:/...` path as a remote host and
declaring every binary missing, and an empty-href grep written across two lines so it
matched `)` in ordinary prose. Each is now fixed *in the script* with a comment naming the
incident. A gate whose failure mode is indistinguishable from the defect it hunts is worse
than no gate.

### 12. Final report

Print a single consolidated summary:

- **Released**: `v<OLD_VERSION>` → `v<VERSION>`
- **Summary**: `<SUMMARY>`
- **GitHub release**: https://github.com/objeck/objeck-lang/releases/tag/v<VERSION>
- **Release build**: run #<RUN_ID>, duration, conclusion
- **Release publish**: run #<PUB_ID>, duration, conclusion
- **Installer signatures**: report the real `Get-AuthenticodeSignature` / `pkgutil` status per installer — never "verified" on the basis of the file existing
- **Shipped binaries verified**: `obc obr obd obi obb obu` present in every POSIX archive ✓
- **LSP**: built in-cloud from `tools/lsp`; `.vsix` version set from the tag; `objk_apis.json` current ✓
- **Playground**: deployed to $PLAYGROUND_HOST, health=OK, version=v<VERSION>
- **Sourceforge upload**: status from release-publish.yml
- **API docs**: deployed to objeck.org/api/latest

## Failure handling

At every stage, **fail fast** and report exactly which step failed with the raw tool output. Do not attempt to undo partial state — recovery is the user's call. Specifically:

- If the pre-flight gates fail, no changes have been made; tell the user what's blocking and stop.
- If `bump-version` fails during auto-bump (step 1a), the working tree has uncommitted local file changes. Tell the user, do not revert.
- If CI doesn't go green after auto-bump, the bump commit is on master but the release stops. Tell the user to investigate.
- If LSP tests fail, the LSP repo has uncommitted changes. Report and stop.
- If `git push origin master` fails (another commit landed), tell the user to pull-rebase and restart. Do not auto-rebase.
- If `git push origin v<VERSION>` fails, the local tag exists but is not pushed. Tell the user; do not auto-delete the local tag.
- If `release-build.yml` fails, the tag is already pushed. Tell the user the options: (a) fix on master, delete the tag, re-push; (b) re-run via `gh run rerun`. Do **not** attempt to patch CI mid-release.
- If `release-publish.yml` fails, build artifacts still exist. Suggest `gh workflow run release-publish.yml -f version=<VERSION> -f run_id=<RUN_ID>`. Do not act automatically.
- If the binary check fails (`post_release.sh` gate 2), the release is broken. Tell the user to fix the CI dependency, delete the tag, and re-release. Do not mark the release as complete.
- If the playground SSH deploy fails, the GitHub release is already live. Tell the user the release is public but playground is stale; suggest re-running the SSH step manually.

## Things this skill deliberately does NOT do

- **Auto-bumps only when needed.** If `version.h` points at an already-released tag, the skill auto-increments and invokes `bump-version`. If `version.h` is already at an unreleased version (user pre-bumped), no bump happens.
- **Does not compile, link, or build anything.** No `MSBuild`, no `make`, no `deploy_windows.cmd`, no `update_version.sh`, no `obc`, no `obr`. All builds happen in GitHub Actions.
- **Signs locally, and ONLY locally.** This previously read "does not sign anything locally; all
  signing happens in GitHub Actions using repo secrets" — flatly contradicting the Overview, and
  wrong. The certificate lives on a SafeNet eToken: the private key is non-exportable and a hosted
  runner has no USB port, so CI signing is **impossible, not merely unconfigured**. Believing
  otherwise is exactly why every Windows MSI from v2026.4.0 through v2026.8.1 shipped unsigned
  while `signtool` ran and failed on every artifact. `post_release.sh --sign` is a LOCAL step on the
  release machine (attended, or unattended with the saved password file). Do not add signing to any workflow.
- **Does not generate API docs locally** -- and `docs/api.zip` is not committed. The release build's
  "Generate API Docs" job makes it (tools/cicd/gen_api_docs.sh) and every non-windows-x64 build job
  downloads it as the `api-docs` artifact before deploying; `release_finish.sh` fetches the same
  artifact for the objeck.org upload (it expires after 7 days).
- **Does not use `git add -A`.** Explicit file lists only.
- **Does not amend commits or force-push.** Every commit is new.
- **Does not delete tags.** If recovery requires tag deletion, the user drives that step.
- **Does not skip any step with `--no-verify` / `skip_sourceforge` / `skip_docs_deploy`.** If a feature is required per user policy, its failure is a release blocker.
- **Does not attempt mid-release CI fixes.** If a build fails after the tag is pushed, stop and report. Two releases were broken by on-the-fly CI patches.
