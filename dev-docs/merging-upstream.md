# Merging upstream

Classification: PUBLIC

After reading this you can merge a newer upstream version without silently losing what makes this fork different.

PohonMC Launcher is a fork of [PineconeMC](https://github.com/ElyPrismLauncher/Launcher), itself a fork of Prism Launcher. A merge can compile, pass the tests and still undo a fork change, so review behaviour as well as conflicts.

## Do the merge

1. Add the upstream remote once, then fetch it.

   ```sh
   git remote add upstream https://github.com/ElyPrismLauncher/Launcher
   git fetch upstream --tags
   ```

2. Start a branch from `develop` and merge an upstream tag or branch, shown here as `<upstream-ref>`.

   ```sh
   git switch -c merge-upstream origin/develop
   git merge-base HEAD <upstream-ref>     # the last upstream commit already merged
   git merge --signoff <upstream-ref>
   git submodule update --init
   ```

3. Resolve conflicts, review with the lists below, and run `make test`.
4. Open a pull request into `develop` and merge it with a **merge commit**.

| Rule | Reason | What happens if you break it |
| --- | --- | --- |
| Merge, do not rebase. | `develop` is published. | Rewritten history breaks every existing clone and branch. |
| Do not squash the merge pull request. | Git finds the common ancestor through the merge commit. | The next merge presents the same upstream changes, and the same conflicts, again. |
| Keep the fork's `Launcher_VERSION_*` values or raise them. Never lower them. | Installed launchers only update to a higher version. | Users stop receiving updates. |

## Fork behaviour that must survive

### No background network requests

The fork removed the requests which the launcher made on its own. Upstream changes can bring them back without a conflict.

| Must stay true | Where to look |
| --- | --- |
| There is no network check at start-up. `PineconeNetworkCheck.cpp` and `.h` stay deleted. | `launcher/Application.cpp` |
| Accounts are not refreshed on a timer. `AccountList` has no `fillQueue`, `queueRefresh` or `m_refreshTimer`. | `launcher/minecraft/auth/AccountList.cpp` |
| The translation index is only downloaded from the **Download Languages** button. | `launcher/translations/TranslationsModel.cpp`, `launcher/ui/widgets/LanguageSelectionWidget.cpp` |
| News is only fetched after **More News** is clicked. | `launcher/ui/MainWindow.cpp` |
| There is no automatic update check. `ExternalUpdater` has no auto-check settings. | `launcher/updater/` |
| Sparkle has automatic checks and automatic updates switched off. | `launcher/updater/MacSparkleUpdater.mm`, `cmake/MacOSXBundleInfo.plist.in` |

### Own identity and data

| Must stay true | Where to look |
| --- | --- |
| Names, application ID, icons and file names are PohonMC's. | `program_info/CMakeLists.txt`, `program_info/` |
| `Launcher_APP_BINARY_NAME` is `pohonmc`, and the news, share code, updater and bug tracker URLs point to this fork. | `CMakeLists.txt` |
| The launcher has its own data folder and only copies ElyPrismLauncher data after asking. `elyprismlauncher.cfg` stays in the list of old config names. | `Application::resolveLegacyDataPath` in `launcher/Application.cpp`, `launcher/DataMigrationTask.cpp`, `tests/DataMigration_test.cpp` |
| The updater's fallback file list uses the PohonMC file names. | `PrismUpdaterApp::backupAppDir` |

### Features

| Feature | Where it lives |
| --- | --- |
| Share codes and their service | `launcher/modplatform/share/`, `launcher/ui/pages/modplatform/SharePackPage.cpp`, `launcher/ui/dialogs/SharePackDialog.cpp`, `server/share-codes/` |
| `servers.dat` handling shared by the Servers page and share codes | `launcher/minecraft/ServersDat.cpp` |
| Server requirement column in the mod list | `launcher/minecraft/mod/ModFolderModel.cpp` |
| Queueing several mods by right-click | `launcher/ui/pages/modplatform/ResourcePage.cpp`, `launcher/ui/pages/modplatform/ResourceModel.cpp` |
| Instance editing inside the main window | `Application::editInstance`, `launcher/ui/InstanceWindow.cpp`, `launcher/ui/MainWindow.cpp` |
| Game window opens on the launcher's display on macOS | `libraries/launcher/MacWindowPlacement.mm`, `launcher/minecraft/launch/MacWindowPlacement.mm` |
| Setup wizard offers an account when none exists | `launcher/ui/setupwizard/LoginWizardPage.cpp`, `bool login` in `launcher/Application.cpp` |
| The Windows MSVC package installs the Microsoft runtime next to the executable | `InstallRequiredSystemLibraries` in `CMakeLists.txt` |

The setup wizard line needs care. `AccountList::anyAccountIsValid` always returns true in this code base, so the wizard must test `m_accounts->isEmpty()`. With upstream's condition the account page never appears.

### Build, CI and repository

| Must stay true | Reason |
| --- | --- |
| Deleted workflows (`backport.yml`, `blocked-prs.yml`, `merge-blocking-pr.yml`, `publish.yml`, `update-flake.yml`) and `renovate.json` stay deleted. | They publish or label for upstream projects, with write permissions. |
| Third-party actions are pinned to commit SHAs, including ones upstream adds. | A moved tag would run new code in jobs which hold signing secrets. |
| Packaging actions receive secrets through environment variables, and `release.yml` keeps the tag check, checksums and provenance. | See [releasing.md](releasing.md). |
| The fork's workflows stay: `unit-tests.yml`, `clang-format.yml`, `markdown.yml`, `share-codes.yml`, `pages.yml`. `.github/dependabot.yml` stays. | They have no upstream counterpart to restore them from. |
| `nix/unwrapped.nix` still includes `server/share-codes/fixtures`. | The Nix package fails its tests without it. |

## What to keep from upstream

Keep every upstream copyright line, license header and credit. These names also stay, because they are working infrastructure rather than branding: the `pineconemc.ru` metadata, FML library and login callback URLs, the Ely.by client ID and the `PrismLauncher/` user agent.

## Conflicts to expect

The fork changed these often, so expect conflicts:

- `launcher/Application.cpp`, `launcher/ui/MainWindow.cpp`, `launcher/ui/pages/modplatform/ResourcePage.cpp`
- `CMakeLists.txt`, `program_info/CMakeLists.txt`, `tests/CMakeLists.txt`
- `.github/`, `launcher/updater/`, `README.md`

A "modify/delete" conflict means upstream changed a file which the fork deleted. Usually you keep the deletion with `git rm`, then check whether the upstream change also needs something in a file that still exists.

The fork renamed the `program_info` files. If upstream changes one and Git does not follow the rename, apply the change to the PohonMC file by hand.

## Review checklist

Run these on the merge branch. `HEAD^1` is `develop` before the merge.

```sh
git diff --name-status --diff-filter=A HEAD^1 HEAD    # new files: any deleted file or workflow back?
git diff HEAD^1 HEAD -- .github CMakeLists.txt program_info
git grep -nE 'fillQueue|queueRefresh|m_refreshTimer|PineconeNetworkCheck' -- launcher   # expect no output
git grep -n 'downloadIndex' -- launcher               # only the model and the button
git grep -nE 'uses: [^.]' -- .github | grep -vE '@[0-9a-f]{40}'   # expect no output: unpinned actions
make test
```

Then start the built launcher with an empty data folder and try each feature in the table above. Compare the requests it makes at start-up with those of the previous release.
