# Images and diagrams

Diagrams and icons used by the documentation and the builds. The architecture documentation itself is [../architecture.md](../architecture.md), with Mermaid diagrams that render on GitHub.

## Diagrams

| File | Shows | Used by |
|---|---|---|
| `objeck-architecture.svg` | the whole toolchain on one page (v2026.11.4, with agents and MCP) | the main README, `docs/architecture.md`, the website |
| `design3.svg` | runtime components | `core/vm/README.md` |
| `jit_design.svg` | JIT frame layout | `core/vm/arch/jit/README.md`, `core/vm/arch/jit/amd64/README.md` |
| `compiling2.svg` | compilation flow | `core/compiler/README.md` |

## Icons and branding

- `Gear.ico`: Windows icon
- `Gear.icns`: macOS icon, used by `deploy_macos_arm64.sh`
- `setup_icons/`: icons `deploy_windows.cmd` puts into the installer tree
- `gear_wheel_256.png`: logo, 256x256
- `social-preview.png`: the repository's social preview image

## Adding diagrams

Prefer Mermaid inside a Markdown file: it is text, so it can be reviewed and updated with the code.
