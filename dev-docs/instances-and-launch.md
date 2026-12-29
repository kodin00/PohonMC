# Instances and launch

Classification: PUBLIC

After reading this document you can find every file of an instance, follow how the version of the game and the mod loader are put together, create instances from code, and add a step to the launch.

An instance is one isolated installation of Minecraft. The main code is in `launcher/minecraft/`, the general launch code in `launcher/launch/`.

## An instance on disk

`InstanceList` (`launcher/InstanceList.cpp`) looks at every folder in the instance directory. A folder with a file `instance.cfg` is an instance. Its id is the name of the folder.

| Path in the instance folder | Content | Code |
| --- | --- | --- |
| `instance.cfg` | Name, icon, notes, play time, overrides of global settings, origin of a modpack | `BaseInstance`, `MinecraftInstance` |
| `mmc-pack.json` | The list of components with their versions | `PackProfile` |
| `patches/<uid>.json` | Components which were changed or added by hand | `PackProfile`, `Component` |
| `minecraft/` or `.minecraft/` | The game folder: mods, worlds, options, resource packs, logs | `MinecraftInstance::gameRoot` |
| `minecraft/mods/.index/*.pw.toml` | Where each mod came from | `launcher/modplatform/packwiz/Packwiz.cpp` |
| `mrpack/` or `flame/` | The index of the modpack from which the instance was made | the creation tasks in `launcher/modplatform/` |
| `libraries/` | Libraries only for this instance | `MinecraftInstance::getLocalLibraryPath` |
| `jarmods/` | Mods which are merged into the game jar | `MinecraftInstance::jarModsDir` |
| `natives/` | Native libraries, unpacked for a launch and removed after it | `ExtractNatives` |

`gameRoot()` returns `.minecraft` only when that folder exists and `minecraft` does not. Call `gameRoot()`, `modsRoot()`, `resourcePacksDir()` and the similar functions. Do not build these paths yourself, or your code fails for older instances.

The groups in the main window are not part of the instance. They are in `instgroups.json` in the instance directory.

A folder whose `instance.cfg` names an unknown type becomes a `NullInstance`. It is shown but cannot be edited or launched.

## Create an instance

Every way to create an instance is an `InstanceTask` (`launcher/InstanceTask.h`): vanilla, copy, import, modpack. The task does not write into the instance directory. It works in a staging folder.

```mermaid
sequenceDiagram
    participant UI
    participant List as InstanceList
    participant Staging as InstanceStaging
    participant Child as InstanceTask

    UI->>List: wrapInstanceTask(child)
    List-->>UI: InstanceStaging
    UI->>Staging: start()
    Staging->>Child: start(), with a folder in .tmp
    alt success
        Child-->>Staging: succeeded
        Staging->>List: commitStagedInstance()
        Note over Staging,List: repeated for some seconds when it fails
        Staging->>Child: committed(), only after success
        Staging->>List: destroyStagingPath(), after success or the last failure
    else failed or aborted
        Child-->>Staging: failed or aborted
        Staging->>List: destroyStagingPath()
    end
```

Because of this, a broken import leaves nothing in the user's list. The rules for a new `InstanceTask`:

- Write only below `m_stagingPath`. The task does not know its final folder.
- Write `instance.cfg` and the components before you report success. `VanillaCreationTask` in `launcher/minecraft/VanillaInstanceCreationTask.cpp` is the shortest example.
- Never start the task directly. Start what `InstanceList::wrapInstanceTask()` returns. In the main window, `MainWindow::instanceFromInstanceTask()` does both.
- The commit is repeated for some seconds when it fails. On Windows, a virus scanner may still hold the new files.
- Leave out `session.lock` when you copy a world or an instance, as `InstanceCopyTask` and `World::install` do. On Windows this file cannot be read while the game has the world open, and one unreadable file fails the whole copy. The game creates it again.

`InstanceCreationTask` (`launcher/InstanceCreationTask.h`) is the base class for modpacks. A subclass overrides `createInstance()`, which builds the instance. Two more functions are for packs which can be updated:

- `updateInstance()` is called first and looks for an installed version of the same pack which can be updated instead.
- `updateInstalledInstance()` is optional. It applies the changes of an update to the installed instance itself, such as the new version of the pack. It runs when the new files are in the instance folder. Do not change the installed instance earlier, because the task and the commit can still fail.

An update is built in the staging folder too. An update which fails or is aborted before the commit leaves the instance as it was. After the commit has succeeded, `InstanceStaging` calls `committed()`. `InstanceCreationTask` then removes the files which only the old version has, and calls `updateInstalledInstance()`. Keep that order. A task which wraps another one, as `InstanceImportTask` does, has to pass `committed()` on.

A commit which fails every time keeps the files of the old version and the old version number. It is not undone completely: some new files may already be there, and may have replaced older ones. The index of the pack (`flame/` or `mrpack/`) is copied last, because the next update compares with it. So a second try still installs and removes everything it needs to. An old file is removed before the commit only if the new version has a folder with the same name.

## Components

The game version, the mod loader and the libraries are components. A `Component` has a uid and a version:

| uid | Component |
| --- | --- |
| `net.minecraft` | Minecraft |
| `org.lwjgl`, `org.lwjgl3` | The graphics library |
| `net.fabricmc.fabric-loader`, `net.fabricmc.intermediary` | Fabric |
| `org.quiltmc.quilt-loader` | Quilt |
| `net.minecraftforge` | Forge |
| `net.neoforged` | NeoForge |

The mod loaders are listed in `Component::KNOWN_MODLOADERS` in `launcher/minecraft/Component.cpp`.

`PackProfile` is the ordered list of components of one instance. It loads `mmc-pack.json`, saves it, and builds the result.

1. `reload(mode)` reads the file and starts a `ComponentUpdateTask`.
2. That task gets the details of every component, either from `patches/<uid>.json` or from the metadata. It then adds what the components require, for example the right LWJGL for a Minecraft version.
3. `getProfile()` applies the components in their order and returns a `LaunchProfile`: main class, libraries, arguments, Java versions, assets. Later components win over earlier ones.

Remember these points:

- `getCurrentTask()` is null when `reload()` had nothing left to wait for. Check it before you connect to it.
- `getProfile()` is only complete after the task has succeeded. Until then it lacks libraries or is empty.
- Changes are saved after a delay of a few seconds. Call `saveNow()` when another program or task reads the file next.
- A new `PackProfile` is not saved until it was loaded, or until you call `buildingFromScratch()`. This keeps an unread file from being overwritten.
- `customize()` writes the current data of a component to `patches/`. From then on, new metadata does not reach it, until `revert()`.

## Metadata

The launcher does not know any versions itself. It reads them from a metadata server, in the format of the Prism Launcher project. The code is in `launcher/meta/`.

| Class | File | Content |
| --- | --- | --- |
| `Meta::Index` | `index.json` | All uids |
| `Meta::VersionList` | `<uid>/index.json` | All versions of one uid |
| `Meta::Version` | `<uid>/<version>.json` | One version: libraries, main class, requirements |

Each is a `Meta::BaseEntity`. The local copy is in `meta/` in the data directory and is checked against the SHA-256 from the level above. The address of the server is `BuildConfig.META_URL`, or the user's setting `MetaURLOverride`.

`Meta::Index::loadVersion` loads one version. How much it asks the server depends on the mode and on the setting `MetaRefreshOnLaunch`:

- Online, with the setting on: it first loads the index and the list of the uid, then the version. The local copy of the version is used when its checksum is the one in the list.
- Online, with the setting off: it does not load the index and the list. Without the list there is no checksum, so it still asks the server whether the file of the version has changed. **It fails when the server cannot be reached, even if there is a local copy.**
- Offline: it uses the local copy.

A missing local copy is the usual reason why an instance which was never started cannot be launched offline.

Get the index with `APPLICATION->metadataIndex()`.

## From the button to the game

```mermaid
flowchart TD
    A[Application::launch] --> B[LaunchController]
    B --> C{Account<br>usable?}
    C -- needs login --> D[Refresh or ask the user]
    D --> C
    C -- yes --> E[MinecraftInstance::createLaunchTask]
    E --> F[LaunchTask runs its steps]
    F --> G[Java process]
    F -- a step fails --> H[finalize the steps, report the error]
```

- `Application::launch` saves open editor pages and creates the controller.
- `LaunchController` (`launcher/LaunchController.cpp`) talks to the user. It chooses the account, refreshes the login, and decides between normal, offline and demo mode. The result is an `AuthSession`.
- `LaunchTask` runs a list of `LaunchStep` objects one after another. It also owns the `LogModel` with the output of the game.

### The steps

`MinecraftInstance::createLaunchTask` puts the list together. The order matters.

| Step | Job | Only when |
| --- | --- | --- |
| `CreateGameFolders` | Create the folders of the game | |
| `LookupServerAddress` | Resolve the server to join | a server is given with the default port |
| `MinecraftLoadAndCheck` | Load the components | |
| `AutoInstallJava`, `CheckJava`, `VerifyJavaInstall` | Install, start and check Java | |
| `PreLaunchCommand` | Command of the user | a command is set |
| `ElyPatchTask` | Prepare the login library for Ely.by | the account wants it |
| `ClaimAccount` | Mark the account as in use | online |
| `FoldersTask`, `LibrariesTask`, `LegacyFMLLibrariesTask`, `AssetUpdateTask` | Download what is missing | online |
| `EnsureOfflineLibraries` | Check that the libraries are there | offline |
| `ModMinecraftJar` | Build a jar with jar mods | |
| `ScanModFolders` | Read the mods, for the log | |
| `EnsureAvailableMemory` | Warn about too little memory | |
| `PrintInstanceInfo` | Write the facts about the launch to the log | |
| `ExtractNatives`, `ReconstructAssets` | Prepare files | |
| `LauncherPartLaunch` | Start Java and watch the process | |
| `PostLaunchCommand` | Command of the user, after the game | a command is set |
| `QuitAfterGameStop` | End the launcher | the setting is on |

`LaunchController` adds a few steps in front which only print text.

`LauncherPartLaunch` starts Java with `NewLaunch.jar` from `libraries/launcher`. It sends the launch script (main class, arguments, session) through the standard input of the process and not on the command line, so other programs cannot read the token from the process list. The Java side is `libraries/launcher/org/prismlauncher/EntryPoint.java`. If you change the script, change both sides.

### Add a step

1. Derive from `LaunchStep` in `launcher/minecraft/launch/`, or take a normal `Task` and wrap it in a `TaskStepWrapper`. Prefer the wrapper when the work is a download.
2. Add it in `createLaunchTask`. A step which reads the components must come after `MinecraftLoadAndCheck`. A step which reads downloaded files must come after the downloads, and must also work in offline mode, where there are none.
3. Follow the [task contract](tasks.md#the-contract). A step without a result stops the launch for ever.
4. Write messages with `emit logLine(text, MessageLevel::Launcher)`. The user sees them in the game log.
5. Undo temporary things in `finalize()`. It runs for all started steps in reverse order, after a success and after a failure.

A step can stop and wait for the user interface. It emits `readyForLaunch()` or `progressReportingRequest()` and continues in `proceed()`, which the controller calls. `TaskStepWrapper` uses the second form to show its progress dialog.

### Secrets in the log

The game log is something users post in public. `MinecraftInstance::createCensorFilterFromSession` lists the values which are replaced before a line is shown: tokens, session ids, the profile id. If you pass a new secret to the game, add it there. Otherwise it appears in uploaded logs.

## Accounts

Accounts are in `launcher/minecraft/auth/`. `AccountList` reads and writes `accounts.json`. A `MinecraftAccount` is of the type Microsoft, Ely.by or offline. A login is an `AuthFlow`, a chain of `AuthStep` objects in `launcher/minecraft/auth/steps/`. The browser sends the answer of a login to an address which the launcher receives through `Application::oauthReplyRecieved`.

Never write account data to the log with the normal functions. The category `launcher.auth.credentials` is there for it and is off by default.
