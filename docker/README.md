# docker/

Hand-kept files for building and running Objeck in containers; nothing here is generated.

- `Dockerfile` is the runtime image (Debian bookworm). `build.cmd <version> <local_path> <linux_path>` copies a Linux deploy tree to `docker/deploy/` (git-ignored), builds `objeck:<version>`, saves a `.tgz` and starts a container.
- `Dockerfile.buildenv` is an Ubuntu 24.04 image with the compiler and VM build dependencies.
- `Dockerfile.ci-repro` and `ci_repro.sh` reproduce the CI Linux build in an Ubuntu 22.04 container (`ci_repro.sh` runs inside it, with the source tree mounted read-only at `/src`).
- Benchmark images live in `perf-results/docker/`, not here.
