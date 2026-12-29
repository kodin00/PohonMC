# Data directory and settings

Classification: PUBLIC

After reading this document you can tell which data directory a launcher uses, find any file in it, add a setting, and store new data without losing it in a migration.

The launcher keeps everything in one data directory: settings, accounts, instances, downloads and logs. It makes this directory its current directory at start-up, so the code uses relative paths such as `accounts.json`.

## Work with a directory of your own

Do not develop against your real data. A half finished change can damage your instances or your account file.

```bash
make run RUN_ARGS="--dir $HOME/pohonmc-dev"
```

An explicit directory also skips the question about data from ElyPrismLauncher.

Do not choose a directory in the temporary folder of the system, such as `/tmp`. The launcher then warns at every start with a dialog, and the start waits until someone closes it. The system may also delete the directory with your test instances.

## Which directory is used

`Application::Application` in `launcher/Application.cpp` decides. The first line which matches wins.

| Order | Source | Text after "Adjusted by" in the log |
| --- | --- | --- |
| 1 | The option `--dir`. | Command line |
| 2 | The environment variable `POHONMCLAUNCHER_DATA_DIR`. | System environment |
| 3 | A folder `UserData` in the root of the installation. Not on macOS. | Portable user data path |
| 4 | A file `portable.txt` in the root of the installation. The root itself is the data directory. Not on macOS. | Portable data path |
| 5 | In a Snap: `SNAP_USER_COMMON`. | Persistent data path |
| 6 | An ElyPrismLauncher directory which was not copied, because the user declined, closed the question, or the copy failed. | Existing ElyPrismLauncher data path, with the reason in brackets |
| 7 | The usual place of the system for application data, in the folder `PohonMCLauncher`. | Persistent data path. In the run which has made the copy, "(copied from ElyPrismLauncher)" follows. |

The usual place on Linux is `~/.local/share/PohonMCLauncher`. The code takes it from `QStandardPaths::AppDataLocation`.

The root of the installation is the folder above `bin` on Linux and the folder of the program on Windows. In a portable installation `Application::isPortable()` is true.

The name of the variable is built from `BuildConfig.LAUNCHER_NAME`. Other variables of the launcher, such as `POHONMC_JAVA_PATHS`, start with the shorter `BuildConfig.LAUNCHER_ENVNAME`. The two are easy to mix up.

## Layout

| Path | Content | Can be downloaded again |
| --- | --- | --- |
| `pohonmc.cfg` | Global settings, including API keys and tokens which the user has entered. Do not share it. | no |
| `accounts.json` | Accounts with their login tokens. Never share or attach this file. | no |
| `instances/` | One folder for each instance, plus `instgroups.json` and `.tmp/`. See [instances-and-launch.md](instances-and-launch.md). | no |
| `mods/` | The user's central mods folder. | no |
| `icons/` | Icons for instances. | no |
| `skins/` | Skins which the user has saved. | no |
| `themes/`, `iconthemes/`, `catpacks/` | Themes and background pictures of the user. | no |
| `java/` | Java versions which the launcher has installed. | yes |
| `libraries/`, `assets/` | Game files, shared by all instances. | yes |
| `meta/` | Metadata about versions. | yes |
| `translations/` | Language files. | yes |
| `cache/` | Packs, icons and other downloads. | yes |
| `metacache` | The index of the cached files. See [networking.md](networking.md#download-through-the-cache). | yes |
| `logs/` | `PohonMCLauncher-0.log` to `PohonMCLauncher-4.log`, and the log of the updater. | no |
| `qtlogging.ini` | Optional. Your own logging rules. See [debugging.md](debugging.md#logging-categories). | no |
| `<name>_nomigrate.txt` | The user does not want to be asked about data from that launcher. | no |

The launcher does not overwrite an account list or a group file which it could not read completely. Before it saves the next time, it renames the old file and then writes a new one.

| File | Set aside when |
| --- | --- |
| `accounts.json.broken` | `accounts.json` could not be opened or parsed, or one of its accounts could not be loaded. It holds login tokens: never share it. |
| `instgroups.json.broken`, in the instance folder | `instgroups.json` could not be read or parsed, or its format is unknown. |

A number in brackets follows when the name is taken, as in `accounts.json.broken(1)`. When the file cannot be renamed, nothing is saved. The launcher never reads these files again, so whoever wants the content back must repair it by hand. An account list of an unknown format version is renamed to `accounts-old.json` as soon as it is read, and holds tokens too.

The user can move `instances`, `mods`, `icons`, `skins` and `java` with the settings `InstanceDir`, `CentralModsDir`, `IconsDir`, `SkinsDir` and `JavaDir`. Always read the setting. A path which you build from the name `instances` is wrong for these users. While an instance runs, a change of `InstanceDir` is only saved and `InstanceList` stays in the old folder. The setting then does not name the folder in use, until the next start or until it is changed again while no instance runs. `InstanceList` also stays in the old folder when the new one cannot be created.

## Settings

Global settings are in `APPLICATION->settings()`. Each one must be registered before it is used, with its default value. The global ones are registered in the constructor of `Application`.

```cpp
m_settings->registerSetting("NumberOfConcurrentDownloads", 6);
m_settings->registerSetting({ "MaxMemAlloc", "MaxMemoryAlloc" }, defaultMemory);
```

| Rule | What happens otherwise |
| --- | --- |
| Register a setting before `get` and `set`. | `get` returns an empty value without a message. `set` writes "Setting doesn't exist." to the log and changes nothing. |
| Register each name once. | The second call returns null. |
| To rename a setting, keep the old name as a further name in the list. | The users lose their value. With the list, the old name is still read, and the next change writes the new name and removes the old one. |
| When you change many values, hold a `SettingsObject::Lock`. | The file is written again for every single value. |
| Never put a password or a token under a name which you then log. | Logs are shared in public bug reports. |

On macOS a setting whose name ends in `Dir` also needs one with the ending `DirBookmark`. The sandbox needs the bookmark to open a folder outside the data directory. Without it, `get` of such a path logs an error and returns an empty text, and `set` of an existing folder uses a null pointer and crashes.

The file format is an INI file with a `ConfigVersion`. `launcher/settings/INIFile.cpp` converts older versions when it loads them.

### Settings of an instance

Every instance has its own file, `instance.cfg`. Many of its values can override a global setting. Each group has a gate, a yes or no setting which turns the override on.

```cpp
auto memorySetting = m_settings->registerSetting("OverrideMemory", false);
m_settings->registerOverride(global_settings->getSetting("MaxMemAlloc"), memorySetting);
```

- While the gate is off, `get` returns the global value, even when the instance has a value of its own.
- `set` stores the value in the instance but does not open the gate. If you set an override from code, set the gate as well. Otherwise your value has no effect.
- `registerPassthrough` is for values which the launcher finds out itself, such as the version of the chosen Java. A change always goes to the global setting, and also to the instance when the gate is on.

The general overrides are in `launcher/BaseInstance.cpp`, those of Minecraft in `MinecraftInstance::loadSpecificSettings`. For a setting which makes sense for one instance, add the global setting, the override, and the control in `launcher/ui/widgets/MinecraftSettingsWidget.cpp`, which both settings pages share.

### Settings which replace build values

These settings are empty by default. When the user fills one in on the page "Services", it replaces the value which was compiled in.

| Setting | Replaces |
| --- | --- |
| `MSAClientIDOverride` | the client id for the Microsoft login |
| `ElyClientIDOverride` | the client id for the Ely.by login |
| `FlameKeyOverride` | the CurseForge API key |
| `ModrinthToken` | nothing; adds the user's Modrinth token |
| `UserAgentOverride` | the user agent. `$LAUNCHER_VER` is replaced by the version. |
| `MetaURLOverride` | the address of the metadata server |
| `ResourceURLOverride` | the address of the Minecraft assets |
| `LegacyFMLLibsURLOverride` | the address of the old Forge libraries |
| `TechnicClientID` | the client id for Technic |

The build values are described in [configuration.md](configuration.md).

## Migration from other launchers

There are three mechanisms. They run at different times.

| Mechanism | From | Code |
| --- | --- | --- |
| Copy or keep a whole data directory | ElyPrismLauncher | `Application::resolveLegacyDataPath` |
| Copy the user's data on the first start | PolyMC, MultiMC, Prism Launcher | `Application::handleDataMigration` |
| Take over the settings file in the data directory | the same launchers | the file list for `INISettingsObject` in `launcher/Application.cpp` |

### ElyPrismLauncher

Earlier versions of PohonMC used the directory of ElyPrismLauncher directly. Now the launcher offers to copy it. The decision is made by `DataMigration::decideLegacyDataAction`, a function without side effects which is tested in `tests/DataMigration_test.cpp`:

```mermaid
flowchart TD
    A{Own directory<br>has content?} -- yes --> own[Use the own directory]
    A -- no --> B{Old directory has<br>a settings file?}
    B -- no --> own
    B -- yes --> C{User has<br>declined before?}
    C -- yes --> old[Use the old directory]
    C -- no --> D[Ask the user]
    D -- copied --> own
    D -- start empty --> own
    D -- keep sharing --> old
    D -- closed without an answer --> old
    D -- copy failed --> old
```

- The copy goes to `<directory>.migration-partial` first and is renamed at the end. A crash in the middle therefore does not leave half a data directory.
- A lock file, `<directory>.migration.lock`, stops a second launcher from asking at the same time.
- After a failed copy or a closed question the launcher uses the old directory and asks again at the next start.
- The marker for "declined" is in the old directory, because the own directory does not exist in that case.
- "Start empty" is only offered to users who have not used PohonMC in the old directory yet.

### Which files are copied

`launcher/DataMigrationTask.cpp` holds two lists of paths:

- `launcherDataFilter`: what all related launchers have in common.
- `sameLayoutDataFilter`: this list plus `skins/`, `java/`, `catpacks/`, `iconthemes/`, `translations/` and the markers.

Everything which is not listed is left behind. Caches are left out on purpose. The translations can be downloaded again too, but the launcher does not do that on its own, and the copied settings name the language in use. Without them it would fall back to English.

**When you store something new in the data directory which cannot be downloaded again, add it to `sameLayoutDataFilter`** and to `tests/DataMigration_test.cpp`. Otherwise it is lost without a message when a user's data is copied.

## Rules for writing files

- Write a file which must survive a crash with `QSaveFile`, or with `FS::write` from `launcher/FileSystem.h`. A plain `QFile` leaves an empty file when the disk is full.
- Check the result of writing and tell the user. "Nothing happened" is not a message.
- Do not write a file which you could not read before. An unreadable list is not an empty list, and saving the empty one destroys the user's data.
- Names from the internet become paths. Use `FS::RemoveInvalidPathChars` or `FS::RemoveInvalidFilenameChars`, and refuse a path which leaves the target folder. `RemoveInvalidPathChars` keeps the separators `/` and `\`, and printable characters which take two UTF-16 units, such as most emoji. `RemoveInvalidFilenameChars` replaces them, because instance folders get their names from it and Java on Windows often cannot use such a path.
