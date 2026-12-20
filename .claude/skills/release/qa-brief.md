# Objeck v<VERSION>: is it ready to release?

You are the independent QA for this release. Review the checked-out commit and decide, by your own judgment, whether v<VERSION> is ready to be tagged and published.

## What is being released

- Changes since the last release: `git diff v<PREVIOUS>..HEAD`. The change log is `CHANGELOG.md`.
- Committed `.obl` libraries are build products of `core/compiler/lib_src`; CI compares them byte for byte with a rebuild.
- The change log's `Unreleased` date is filled in when the release is made.

## Verdict

Make the first line of your answer exactly `VERDICT: READY` or `VERDICT: HOLD`.

Then list your findings, those that block the release first. For each, give the file and line, how to reproduce it, whether it is new since v<PREVIOUS>, your confidence, and why it does or does not block. Say what you did not check.

## Rules

- Read only. Do not change files, push, tag or publish.
- Never open `*.dat` or other key files, and make no calls to AI providers or other outside services.
