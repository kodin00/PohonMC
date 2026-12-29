# PohonMC Launcher program info

This directory holds what makes the built program PohonMC Launcher: its names, its artwork and the files which describe it to the operating system.

| What | Files |
| --- | --- |
| Names, application ID, user agent, environment variable prefix, authors and copyright | `CMakeLists.txt` |
| Icons used by the build | `io.github.kodin00.PohonMCLauncher.svg`, `io.github.kodin00.PohonMCLauncher.bigsur.svg` (source of the macOS icon), `io.github.kodin00.PohonMCLauncher_256.png`, `pohonmc.ico` (Windows), `pohonmc.icns` and `PohonMCLauncher.icon/` (macOS), `pohonmc.qrc.in` |
| Linux desktop integration | `io.github.kodin00.PohonMCLauncher.desktop.in`, `.metainfo.xml.in` and `.mime.xml` with the same prefix |
| Windows resources and installer | `pohonmc.rc.in`, `pohonmc.manifest.in`, `win_install.nsi.in` |
| macOS signing | `App.entitlements`, `AdhocSignedApp.entitlements` |
| Man page | `pohonmc.6.scd.in` |
| Marker for portable installs | `portable.txt` |

Files ending in `.in` are templates which CMake fills in at configure time.

After you change the logo, run `bash genicons.sh` in this directory. It makes `pohonmc.ico` and `pohonmc.icns` from the two PohonMC SVG files, and copies the logo to `launcher/resources/multimc/scalable/launcher.svg`. It needs `inkscape` and `oxipng`, plus `icotool` for the Windows icon and `iconutil`, which only macOS has, for the macOS icon. Without the tools it prints an error and leaves that icon as it was. It does not make `io.github.kodin00.PohonMCLauncher_256.png`.

The `org.prismlauncher.*` and `prismlauncher-monochrome` artwork comes from upstream.

Service URLs, client IDs and API keys are not here. They are cache variables in the root `CMakeLists.txt`, described in [dev-docs/configuration.md](../dev-docs/configuration.md).

The logos and branding in this directory have their own license, see [LICENSE](LICENSE). `pohonmc` in the file names is `Launcher_APP_BINARY_NAME`, so renaming the binary means renaming these files too.
