# Debugging

Classification: PUBLIC

After reading this document you can read the logs of the launcher and of the game, turn on more output, and go from a symptom to the code which causes it.

## Start with a separate data directory

```sh
make run RUN_ARGS="--dir $HOME/pohonmc-dev"
```

This keeps your own instances safe and gives you a log without old content. `make` builds with `CONFIG=Debug` by default. In such a build the assertions are active, which finds many errors in tasks early.

To run under a debugger, build with `make build` and start the program from `build/Debug/` with the same option.

For errors with memory, configure with the address sanitizer. Use GCC or Clang:

```sh
make configure CMAKE_ARGS="-DDEBUG_ADDRESS_SANITIZER=ON"
```

It is well suited to find the use of an object which was already deleted, for example an answer of a request which is read after the request is gone.

## Logs

| Log | Where |
| --- | --- |
| Launcher, this run | `logs/PohonMCLauncher-0.log` in the data directory, the terminal, and "View logs" in the help menu |
| Launcher, earlier runs | `logs/PohonMCLauncher-1.log` to `-4.log`. Every start moves them on by one. |
| Updater | `logs/prism_launcher_update.log` |
| Game, as the launcher sees it | page "Minecraft Log" of the instance |
| Game, its own files | page "Other Logs". The files are in `logs/` and `crash-reports/` in the game folder. |
| Share code service | JSON lines on the standard output of the container |

Reproduce a problem and copy the log before you start the launcher again. After five starts it is gone.

### Read the start of a log

The first lines say what you are looking at: version, commit, platform, and the directories. Check the line "Adjusted by" and the directory next to it before you search further. If instances seem to be lost, the launcher may simply use another data directory. [data-directory.md](data-directory.md#which-directory-is-used) explains the values.

Lines with `<>` mark the steps of the start, for example "<> Accounts loaded." If the program ends during the start, the last of these lines tells you how far it came. [architecture.md](architecture.md#start-up-order) has the order.

### Share a log

The functions for uploading and copying a log replace the user name in paths and some tokens (`launcher/logs/AnonymizeLog.cpp`). The file on the disk is not changed. If someone sends you the file itself, treat it as private. Do the same when you attach one to an issue.

## Logging categories

| Category | Content |
| --- | --- |
| `launcher.task` | Start and end of every task, wrong use of tasks |
| `launcher.task.net` | Requests in general |
| `launcher.task.net.download`, `launcher.task.net.upload` | Every request with its address, redirects, errors |
| `launcher.task.net.metacache`, `launcher.task.net.metacache.http` | Decisions of the cache |
| `launcher.task.minecraft.skins` | Skins |
| `launcher.instance.profile`, `launcher.instance.profile.resolve` | Components and how they are resolved |
| `launcher.auth.credentials` | Answers of login servers, with tokens. **Never turn this on in a log which leaves your computer.** |

Code without a category uses `qDebug()`, `qInfo()`, `qWarning()` and `qCritical()`.

### Change the output

The rules are in a file `qtlogging.ini`, in the group `[Rules]`. The launcher uses the first file which it finds:

1. `qtlogging.ini` in the data directory,
2. the folder for application data of the user, if the data directory is the usual one,
3. the file which is installed with the program.

The installed file is `launcher/qtlogging.ini` in the repository. It turns off the debug level of some categories which write a lot, among them `launcher.task` and `launcher.task.net.metacache`. So the log of an installed launcher does not show when a task starts and succeeds. It does show warnings and errors, such as a failed task and the messages about wrong use of tasks. Without any of the three files, as in a build directory, the defaults of Qt apply, and the start and end of every task appear too.

To see everything about tasks and downloads, copy the file into your data directory and change these lines:

```ini
[Rules]
launcher.task.debug=true
launcher.task.net.download.debug=true
launcher.task.net.metacache.debug=true
```

Your file replaces the installed one, it is not added to it. The log says "Loading logging rules from:" with the path, and then lists the rules.

The environment variable `QT_LOGGING_RULES` also works. Qt gives it priority over the file:

```sh
QT_LOGGING_RULES="launcher.task.debug=true" make run RUN_ARGS="--dir $HOME/pohonmc-dev"
```

## From the symptom to the cause

### The program does not start

| Symptom | Look at |
| --- | --- |
| It ends at once with code 0, and a window of another launcher appears. | A launcher of the same version already runs with this data directory. It has received the request. Use another `--dir`. |
| It ends with code 1 and "Unable to redirect command to already running instance". | The other launcher does not answer. End it. |
| A message about an update or a lock appears at the start. | A file `.prism_launcher_update.lock` or `.prism_launcher_update.fail` in the data directory, left by an update which did not finish. Read the log of the updater first. The lock file also stays when the updater tried to roll a failed update back and could not restore every file. The files of the old version are then in the folder `backup_<version>-<commit>` of the installation, so keep that folder. |
| It crashes before the window appears. | A service is used before it exists. Look at the last line with `<>`. See [architecture.md](architecture.md#consequences). |
| A test crashes, the program does not. | The code uses `APPLICATION`, which is not valid in tests. Use `APPLICATION_DYN`, or pass the value in. See [testing.md](testing.md). |
| The first start asks questions or shows the wizard again and again. | The condition of a wizard page is never fulfilled. See [ui.md](ui.md#setup-wizard). |

### Something hangs

| Symptom | Look at |
| --- | --- |
| A progress dialog never closes. | A task without a result. Turn on the debug level of `launcher.task` and look for a "starting" without an end. See [tasks.md](tasks.md#common-mistakes). |
| A list in a dialog loads for ever. | The callback for a failure is missing, or the answer could not be read and nobody was told. |
| The window does not react. | Work in the main thread. Stop in the debugger and look at the stack. |
| The launch stands still. | The last line in the game log shows the last step which did something. The order is in [instances-and-launch.md](instances-and-launch.md#the-steps). |

### Network

| Symptom | Look at |
| --- | --- |
| CurseForge is missing everywhere. | There is no API key, so `SupportsFlame` is not set. See [configuration.md](configuration.md). |
| CurseForge answers 403. | The key is not valid, or the request does not go through `Net::ApiDownload`. |
| Old data although the server has new data. | The cache. Use "Clear Metadata Cache" in the help menu. In code: [networking.md](networking.md#download-through-the-cache). |
| A new game version is missing. | The metadata. Look at the date of `meta/index.json` in the data directory and at the setting `MetaURLOverride`. |
| A checksum does not match. | The server has replaced a file, or a proxy changes it. The log has both values. |
| It works for you but not behind a company proxy. | A request which uses its own `QNetworkAccessManager`. |
| It works in the terminal but not in the launcher. | Compare the user agent and the headers. `launcher.task.net.download` shows the address. |

### Instances and launch

| Symptom | Look at |
| --- | --- |
| An instance is not in the list. | The folder needs an `instance.cfg`. The log has a line for each loaded instance. |
| The game does not start, and there is no message. | A page of the open editor refuses to save, or an update is running. See `Application::launch`. |
| "Game crashed" | The process ended with a code other than 0. The game log and `crash-reports/` are the places to look for the reason. |
| It starts online but not offline. | Files or metadata which were never downloaded. |
| A setting of the instance has no effect. | The gate of the override is off. See [data-directory.md](data-directory.md#settings-of-an-instance). |
| A change in the component list is lost. | The file is saved with a delay. Was the launcher killed? Is `mmc-pack.json` writable? |

### Share codes

See [share-codes.md](share-codes.md#when-something-fails).

## Ask the right questions in a bug report

- The version and the platform, from the start of the log.
- What the user did, step by step, and what happened.
- The log of the run in which it happened, copied with the function in the launcher.
- For a problem with the game: does it happen without mods?

Never ask for `accounts.json`, `accounts.json.broken` or `accounts-old.json`.
