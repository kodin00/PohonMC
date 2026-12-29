# Architecture

Classification: PUBLIC

After reading this document you know the main parts of the launcher, the order in which they start, how they find each other, and where a new piece of code belongs.

PohonMC Launcher is one C++ program with a Qt Widgets user interface. It keeps isolated Minecraft installations ("instances"), downloads what they need, and starts the game in a Java process. Most of the code comes from Prism Launcher and its ancestors, so the names and structure are often theirs.

## Big picture

```mermaid
flowchart TB
    ui[User interface<br>launcher/ui]
    app[Application<br>global services]
    inst[Instances and launch<br>launcher/minecraft, launcher/launch]
    mod[Mod platforms<br>launcher/modplatform]
    meta[Metadata<br>launcher/meta]
    net[Network and cache<br>launcher/net]
    task[Tasks<br>launcher/tasks]
    java[Java process<br>libraries/launcher]

    ui --> app
    ui --> inst
    ui --> mod
    inst --> meta
    inst --> java
    mod --> net
    meta --> net
    net --> task
```

Three ideas carry most of the code:

- A `Task` is one piece of asynchronous work with a result. Downloads, imports and launch steps are all tasks. See [tasks.md](tasks.md).
- `Application` owns the services which exist once: settings, network, cache, accounts, instances, themes. Code reaches them through the macro `APPLICATION`.
- An instance is a folder on disk with a settings file and a list of components. See [instances-and-launch.md](instances-and-launch.md).

There is no strict separation of layers. The base class of an instance, for example, also builds the menu for the launch button. Do not take that as a pattern for new code.

## Module map

The table in [AGENTS.md](../AGENTS.md#repository-map) covers the whole repository. This one names the modules inside `launcher/` and the first file to open.

| Module | Job | Start with |
| --- | --- | --- |
| `launcher/` (top level) | Application, instance list, import, copy, file system helpers | `Application.cpp`, `InstanceList.cpp`, `FileSystem.h` |
| `launcher/tasks/` | Base class for asynchronous work and groups of tasks | `Task.h` |
| `launcher/net/` | HTTP requests, cache, checksums | `NetRequest.h`, `NetJob.h` |
| `launcher/settings/` | Settings with defaults, old names and overrides | `SettingsObject.h` |
| `launcher/meta/` | Versions of Minecraft, mod loaders and libraries, from the metadata server | `Index.h`, `BaseEntity.h` |
| `launcher/minecraft/` | The Minecraft instance, components, accounts, worlds, mods, skins | `MinecraftInstance.cpp`, `PackProfile.h` |
| `launcher/launch/` | The launch task and the general launch steps | `LaunchTask.h`, `LaunchStep.h` |
| `launcher/java/` | Find, check and install Java | `JavaUtils.cpp`, `JavaInstallList.h` |
| `launcher/modplatform/` | Modrinth, CurseForge and other sources, share codes | `ResourceAPI.h`, `ModIndex.h` |
| `launcher/ui/` | Windows, dialogs, pages, themes | `MainWindow.cpp`, `BasePage.h` |
| `launcher/archive/` | Read and write zip and other archives | `ArchiveReader.h`, `ExtractZipTask.h` |
| `launcher/logs/` | Parse the game log, remove private data from logs | `LogParser.h`, `AnonymizeLog.h` |
| `launcher/updater/` | Update check and the separate updater program | `PrismExternalUpdater.cpp` |
| `launcher/translations/` | Languages: download, choose, load | `TranslationsModel.cpp` |
| `launcher/tools/` | Profilers and MCEdit | `BaseProfiler.h` |

Outside `launcher/`, two folders matter for the running program:

- `libraries/launcher` is the small Java program which starts the game. It is compiled to `NewLaunch.jar`.
- `buildconfig/` turns CMake variables into the global object `BuildConfig`: names, addresses, client ids. See [configuration.md](configuration.md).

### How it is built

Nearly all C++ code goes into one static library, `Launcher_logic`. The program itself is only `launcher/main.cpp` plus that library. The tests link the same library. The source lists are in `launcher/CMakeLists.txt`, one list for each module. A file which is in no list is not compiled, and its first user fails at link time.

## Start-up order

`launcher/main.cpp` creates the `Application` object. Its constructor does nearly all of the start-up, in this order:

| Step | Result | Services which exist afterwards |
| --- | --- | --- |
| 1 | Read the command line. | |
| 2 | Choose the data directory and make it the current directory. | |
| 3 | Look for a launcher which already runs with this directory. If there is one, send it the request and end. | |
| 4 | Open the log and load the logging rules. | log |
| 5 | Offer to import data from PolyMC, MultiMC or Prism Launcher. | |
| 6 | Register all global settings and the pages of the settings dialog. | `settings()` |
| 7 | Create the network manager and set the proxy. | `network()` |
| 8 | Load icons and themes. | `icons()`, `themeManager()` |
| 9 | Load the instances. | `instances()` |
| 10 | Load the accounts. | `accounts()` |
| 11 | Open the download cache and register its folders. | `metacache()` |
| 12 | Create the translations, profilers and tools. | `translations()`, `profilers()` |
| 13 | Find out what is available: Microsoft login, CurseForge, GameMode, MangoHud. | `capabilities()` |
| 14 | Look at the marks which an update has left behind. | |
| 15 | Show the setup wizard if it is needed. Otherwise continue with the main action. | |

Then `main()` looks at `status()`. `Failed` ends the program with code 1. `Succeeded` ends it with code 0, for example because another launcher took over. In the other cases it starts the event loop.

`Application::performMainStartupAction()` is the last part. It runs directly, or after the wizard is finished. It launches the instance from `--launch`, opens the editor for `--show`, or shows the main window. Then it creates the updater, empties `.tmp` in the instance folder and imports the addresses from the command line. From here on the status is `Initialized`.

The part after "Then" does not always run. A start with `--launch` ends before it, unless `--show-window` is given, and so does a start with `--show` when the editor opens. Do not put clean-up which must always happen at the end of this function.

### Consequences

- A service is null before its step. Code which runs during start-up and uses a later service crashes. If you add a service, create it after everything its constructor uses.
- All relative paths depend on step 2. `"accounts.json"` or `"cache"` means "inside the data directory". Never change the current directory.
- Until the status is `Initialized`, messages from a second launcher are dropped with "It will be ignored" in the log. The only exception is the answer of a browser login.
- A second launcher is recognised by data directory and version together. Two different versions can run at the same time on the same directory, and each can overwrite the settings which the other has saved.
- `metadataIndex()` and `javalist()` are created at the first call, so the order does not matter for them.
- `updater()` is null when the updates are turned off, when the updater program is not installed, and after a start with `--launch` or `--show`. Always check it.

## The Application object

`APPLICATION` is a cast of `QCoreApplication::instance()` to `Application*`. The cast is not checked. In a test it gives a pointer to an object of another type, which is not null but must not be used.

| Macro | Without an `Application`, as in a test | Use it |
| --- | --- | --- |
| `APPLICATION` | not null and not usable, usually crashes | in code for the user interface and in code which runs only in the program |
| `APPLICATION_DYN` | null, can be checked | in code which a test may reach |

Prefer to pass what a class needs in its constructor. `ShareCodeCreateTask` takes the network manager and the address of the service as parameters, so it does not know `Application` at all.

`Application` also keeps the open windows and the running launches:

- `launch(instance, ...)` saves the open editor pages and creates a `LaunchController`. It refuses while an update is running.
- `kill(instance)` aborts the controller.
- `editInstance(instance)` opens the editor inside the main window. `showInstanceWindow(instance, page)` opens the console in a window of its own. See [ui.md](ui.md).
- The program ends when no window is open and no game is running. If you add a top-level window, it must be counted in `m_openWindows`. Otherwise the program ends under it, or never ends.

## Command line

The options are defined at the top of the constructor of `Application`.

| Option | Effect |
| --- | --- |
| `--dir` | Use this data directory. |
| `--launch <id>` | Launch the instance. The id is the name of its folder. |
| `--server`, `--world`, `--profile`, `--offline` | Details for `--launch`. Without it they are an error. When there is no account with the name in `--profile`, the launcher shows a warning and the main window, and does not launch. |
| `--show-window` | With `--launch`: show the main window too. |
| `--show <id>` | Open the editor of the instance. |
| `--import <address or file>` | Import a pack or resource. The option can be left out. |
| `--alive` | Write the file `live.check` once the data directory and the log are ready, for automatic checks. |

A plain start, a second start and a link in the browser all come through here. Addresses end in `MainWindow::processURLs`.

## Where to put new code

| You add | Put it | Also |
| --- | --- | --- |
| A download or an API call | next to its user, as a small `Task` | [networking.md](networking.md) |
| A source for mods or modpacks | `launcher/modplatform/<name>/` and `launcher/ui/pages/modplatform/<name>/` | [mod-platforms.md](mod-platforms.md) |
| A global setting | `registerSetting` in the constructor of `Application`, a control on a page in `launcher/ui/pages/global/` | [data-directory.md](data-directory.md#settings) |
| A setting for one instance | `MinecraftInstance::loadSpecificSettings`, as an override | [data-directory.md](data-directory.md#settings) |
| A step before or after the game starts | `launcher/minecraft/launch/`, added in `MinecraftInstance::createLaunchTask` | [instances-and-launch.md](instances-and-launch.md) |
| A page in the instance editor | `launcher/ui/pages/instance/` and `launcher/InstancePageProvider.h` | [ui.md](ui.md) |
| An address, a client id or a feature switch | a CMake variable and `buildconfig/` | [configuration.md](configuration.md) |
| A change to share codes | `server/share-codes/SPEC.md` first | [share-codes.md](share-codes.md) |

Two habits make upstream merges easier. Put new code of this fork into its own files, and keep changes in upstream files small. [merging-upstream.md](merging-upstream.md) explains how the merges are done.

Rules for style, licence headers and commits are in [AGENTS.md](../AGENTS.md) and [CONTRIBUTING.md](../CONTRIBUTING.md).
