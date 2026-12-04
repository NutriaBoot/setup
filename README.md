# edk2-setup (SetupPkg)

Generic UEFI Setup Utility for upstream EDK II: an independent HII Form Browser,
Setup front end, Boot Menu and boot triggers. Builds as an external package via
`PACKAGES_PATH`; upstream EDK II is **not modified**.

The UI is selected at build time and only the selected one is linked in:

| Build | UI library | Extra |
| --- | --- | --- |
| `SETUP_UI=TUI` (PC) | [edk2-tui](../edk2-tui) `TuiPkg` | — |
| `SETUP_UI=GUI` (Tablet) | [edk2-gui](../edk2-gui) `GuiPkg` | [edk2-virtual-keyboard](../edk2-virtual-keyboard) |

## Layout

| Path | Contents |
| --- | --- |
| `edk2/` | upstream EDK II, pinned (git submodule, `edk2-stable202611`) |
| `SetupPkg/` | Form Browser, Setup app, Boot Menu, boot triggers |
| `scripts/` | build / platform generation / QEMU harness |
| `tests/` | QEMU acceptance tests |

## Build (WSL / Linux)

```sh
git clone --recursive <this repo>   # plus sibling edk2-tui, edk2-gui, edk2-virtual-keyboard
scripts/build.sh OvmfPkg/OvmfPkgX64.dsc X64 DEBUG     # unmodified upstream baseline
```

Build output goes to `$EDK2_UI_WORKSPACE` (default `~/.cache/edk2-ui-ws`).

## License

BSD-2-Clause-Patent. See `License.txt`.
