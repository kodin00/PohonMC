# Configuration

Classification: PUBLIC

After reading this you can build the launcher against your own services and keys, and override settings at run time without rebuilding.

Configuration happens at two levels:

1. **Build time.** CMake cache variables are written into `buildconfig/BuildConfig.cpp.in` and become the global `BuildConfig` object.
2. **Run time.** The command line, environment variables and the user's settings override some of them.

## Setting CMake variables

```sh
make configure CMAKE_ARGS=-DLauncher_SHARE_CODES_BASE_URL=http://127.0.0.1:8080
make build
```

```sh
cmake --preset linux -DLauncher_SHARE_CODES_BASE_URL=http://127.0.0.1:8080
```

| Trap | Why | What to do |
| --- | --- | --- |
| `make build CMAKE_ARGS=...` changes nothing in an existing build directory. | `make build` only configures a build directory which was never configured successfully. | Run `make configure CMAKE_ARGS=...` first. |
| Editing a default in `CMakeLists.txt` changes nothing. | The old value stays in the CMake cache. | Pass the value with `-D`, or configure a fresh build directory. |
| A value containing `$` arrives damaged through `CMAKE_ARGS`. | `make` expands `$` itself. | Call `cmake` directly and pass it from an environment variable: `"-DLauncher_CURSEFORGE_API_KEY=$MY_KEY"`. |

## Services and URLs

All of these are defined in the root `CMakeLists.txt`.

| CMake variable | Used for | Run-time override (setting) |
| --- | --- | --- |
| `Launcher_META_URL` | Version metadata | `MetaURLOverride` |
| `Launcher_LEGACY_FMLLIBS_BASE_URL` | FML libraries for Minecraft 1.5.2 and older | `LegacyFMLLibsURLOverride` |
| `Launcher_SHARE_CODES_BASE_URL` | Share code service | None |
| `Launcher_NEWS_RSS_URL` | Atom feed shown by **More News** | None |
| `Launcher_UPDATER_GITHUB_REPO` | Repository the updater reads releases from | None |
| `Launcher_LOGIN_CALLBACK_URL` | Page the browser lands on after signing in | None |
| `Launcher_TRANSLATION_FILES_URL` | Translation downloads | None |
| `Launcher_TRANSLATIONS_URL` | "Help us with translations" link | None |
| `Launcher_BUG_TRACKER_URL` | Bug report menu entry, hidden when empty | None |
| `Launcher_DISCORD_URL` | Discord menu entry, hidden when empty | None |
| `Launcher_WIKI_URL`, `Launcher_HELP_URL` | Help links. `%1` in the help URL is the page id. | None |

`Launcher_NEWS_OPEN_URL` is still defined, but no code reads it.

End `Launcher_META_URL`, `Launcher_LEGACY_FMLLIBS_BASE_URL` and `Launcher_TRANSLATION_FILES_URL` with a slash, because file names are appended to them. Without it, requests go to the wrong path. Leave the slash off `Launcher_SHARE_CODES_BASE_URL`, because the launcher appends `/api/v1/share-codes`.

The asset server has no CMake variable. Its default is `BuildConfig.DEFAULT_RESOURCE_BASE` in `buildconfig/BuildConfig.h`, and the `ResourceURLOverride` setting replaces it.

To run the share code service yourself, see [its README](../server/share-codes/README.md).

## API keys and client IDs

| CMake variable | Service | CI secret | Setting | When empty |
| --- | --- | --- | --- | --- |
| `Launcher_MSA_CLIENT_ID` | Microsoft sign-in | `MSA_CLIENT_ID` | `MSAClientIDOverride` | The launcher hides the button which adds a Microsoft account. |
| `Launcher_ELY_CLIENT_ID` | Ely.by sign-in | None | `ElyClientIDOverride` | Ely.by sign-in has no client ID to send. |
| `Launcher_CURSEFORGE_API_KEY` | CurseForge | `CURSEFORGE_API_KEY` | `FlameKeyOverride` | CurseForge browsing and downloads are turned off. |
| `Launcher_IMGUR_CLIENT_ID` | Screenshot upload | `IMGUR_CLIENT_ID` | None | Uploads are sent without a client ID. |

The defaults committed in `CMakeLists.txt` come from upstream and are public. Treat them as exposed: whoever distributes a build should use their own keys, or set them to `""`. Never commit a new key. Pass it at configure time, or through the CI secret. The terms attached to each service are linked next to the variable in `CMakeLists.txt`.

## Build behaviour

| CMake variable | Default | Effect |
| --- | --- | --- |
| `Launcher_USE_PCH` | `ON` | Precompiled headers. See [testing.md](testing.md#build-without-precompiled-headers) for when to turn them off. |
| `Launcher_BUILD_PLATFORM` | `unknown` | Label shown in the About dialog. The presets take it from the `BUILD_PLATFORM` environment variable. |
| `Launcher_BUILD_ARTIFACT` | empty | Which release asset the updater downloads. The presets take it from `ARTIFACT_NAME`. Outside macOS the updater is only built when this and `Launcher_UPDATER_GITHUB_REPO` are both set. |
| `Launcher_ENABLE_JAVA_DOWNLOADER` | `ON`, but `OFF` on Linux and BSD | Built-in Java download. The presets and the `Makefile` turn it on. |
| `MACOSX_SPARKLE_UPDATE_FEED_URL`, `MACOSX_SPARKLE_UPDATE_PUBLIC_KEY` | empty | The macOS updater is only built when both are set. |
| `Launcher_GLFW_LIBRARY_NAME`, `Launcher_OPENAL_LIBRARY_NAME` | Per platform | Names of the system libraries to look for. |
| `Launcher_APP_BINARY_NAME` | `pohonmc` | Binary and config file name. It also selects the `program_info/<name>.*` files, so those must exist. |
| `Launcher_QT_VERSION_MAJOR` | `6` | Only `6` is accepted. |
| `ENABLE_LTO` | `OFF` | Link time optimisation. The presets turn it on; the `Makefile` only for `CONFIG=Release`. |
| `BUILD_TESTING` | `ON` | Build the tests. |
| `DEBUG_ADDRESS_SANITIZER` | `OFF` | Address sanitizer in `Debug` and `RelWithDebInfo` builds. |
| `USE_CLANG_TIDY` | `OFF` | Run `clang-tidy` while compiling. |

The version (`Launcher_VERSION_MAJOR`, `_MINOR`, `_PATCH`) and the names, application ID and user agent in `program_info/CMakeLists.txt` are ordinary variables, not cache variables. Passing them with `-D` does not override them: edit the file.

## CI secrets and variables

Set these in the GitHub repository settings. A missing value does not fail the build unless noted.

| Name | Kind | Used by | When missing |
| --- | --- | --- | --- |
| `CURSEFORGE_API_KEY`, `MSA_CLIENT_ID`, `IMGUR_CLIENT_ID` | Secret | `build.yml` | The committed default is used, without a warning. |
| `GPG_PRIVATE_KEY`, `GPG_PRIVATE_KEY_ID` | Secret | `build.yml`, Linux packaging | The AppImage is not signed. A key ID which matches no key fails the job. |
| `APPLE_CODESIGN_CERT`, `APPLE_CODESIGN_PASSWORD`, `APPLE_CODESIGN_ID` | Secret | `build.yml`, macOS packaging | The app is signed ad hoc. |
| `APPLE_NOTARIZE_APPLE_ID`, `APPLE_NOTARIZE_TEAM_ID`, `APPLE_NOTARIZE_PASSWORD` | Secret | `build.yml`, macOS packaging | The app is not notarized. |
| `SPARKLE_ED25519_KEY` | Secret | `build.yml`, macOS packaging | No Sparkle signature in the run summary. |
| `AZURE_CLIENT_ID`, `AZURE_TENANT_ID`, `AZURE_SUBSCRIPTION_ID` | Secret | `build.yml`, Windows packaging | Windows files are not signed. |
| `CI_HAS_ACCESS_TO_AZURE`, `AZURE_SIGNING_ACCOUNT`, `AZURE_CERTIFICATE_PROFILE` | Variable | `build.yml`, Windows packaging | Windows files are not signed. |
| `CACHIX_CACHE_NAME` (variable), `CACHIX_AUTH_TOKEN` (secret) | Both | `nix.yml` | No Nix binary cache is used or filled. |

## Run-time overrides

### Data folder

The launcher picks its data folder in this order.

1. `--dir <path>` (`-d`) on the command line.
2. The `POHONMCLAUNCHER_DATA_DIR` environment variable.
3. On Windows and Linux, a portable install: a `UserData` directory, or a `portable.txt` file, in the install root.
4. The user's application data folder.

The launcher only offers to copy data from ElyPrismLauncher when it ends up at 4, and not inside a Snap package. The code is in the `Application` constructor in `launcher/Application.cpp`.

### Environment variables

| Variable | Effect |
| --- | --- |
| `POHONMCLAUNCHER_DATA_DIR` | Data folder, see above. |
| `POHONMC_JAVA_PATHS` | Extra Java executables to offer, separated by `:` (`;` on Windows). |
| `POHONMC_DISABLE_GLVULKAN` | Any non-empty value turns off the 3D skin preview, which needs OpenGL. |
| `QT_LOGGING_RULES` | Qt logging categories. It wins over `qtlogging.ini`. |

The two prefixes really do differ: `POHONMCLAUNCHER_` comes from the launcher name and `POHONMC_` from its environment prefix.

### Settings

**Settings > Services** (`launcher/ui/pages/global/APIPage.cpp`) stores these in `pohonmc.cfg` in the data folder. An empty value means "use the built value".

| Setting | Replaces |
| --- | --- |
| `MetaURLOverride`, `ResourceURLOverride`, `LegacyFMLLibsURLOverride` | The metadata, asset and FML library servers |
| `MSAClientIDOverride`, `ElyClientIDOverride`, `FlameKeyOverride` | The client IDs and the CurseForge key |
| `ModrinthToken` | Nothing by default. Sent to the Modrinth API to read private data. |
| `TechnicClientID` | The client ID sent to Technic |
| `UserAgentOverride` | The user agent. `$LAUNCHER_VER` becomes the launcher version. |
| `PastebinType`, `PastebinCustomAPIBase` | The log paste service |

The three server settings must be `http` or `https` URLs, otherwise they are reset at startup. The settings page adds a missing trailing slash and changes `http` to `https` for every host except localhost.

Keys and tokens are stored in `pohonmc.cfg` as plain text. Do not attach that file to a bug report.

### Log filtering

Put a `qtlogging.ini` file with a `[Rules]` section in the data folder. It replaces the installed rules (`launcher/qtlogging.ini`) as a whole, so copy that file and edit the copy.
