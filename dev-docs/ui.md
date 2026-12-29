# User interface

Classification: PUBLIC

After reading this document you can find the code behind any window of the launcher, add a page to the instance editor, the settings or the dialog for new instances, and avoid the usual mistakes with windows and texts.

The user interface is made with Qt Widgets. The code is in `launcher/ui/`. Many forms are `.ui` files which you edit with Qt Designer. Others are written in C++.

## Map

| Part | Code |
| --- | --- |
| Main window | `launcher/ui/MainWindow.cpp`, `launcher/ui/MainWindow.ui` |
| List of instances | `launcher/ui/instanceview/`, with `InstanceList` as its model |
| Instance editor and console | `launcher/ui/InstanceWindow.cpp`, pages in `launcher/ui/pages/instance/` |
| Settings | pages in `launcher/ui/pages/global/`, shown by `launcher/ui/pagedialog/PageDialog.cpp` |
| New instance | `launcher/ui/dialogs/NewInstanceDialog.cpp`, pages in `launcher/ui/pages/modplatform/` |
| Install and update mods | `launcher/ui/dialogs/ResourceDownloadDialog.cpp`, `launcher/ui/dialogs/ResourceUpdateDialog.cpp` |
| Progress of a task | `launcher/ui/dialogs/ProgressDialog.cpp`, `launcher/ui/widgets/ProgressWidget.cpp` |
| Messages | `launcher/ui/dialogs/CustomMessageBox.cpp` |
| First start | `launcher/ui/setupwizard/`, `Application::createSetupWizard` |
| Themes, icons, background pictures | `launcher/ui/themes/` |
| Log of the launcher | `launcher/ui/ViewLogWindow.cpp` |

## Main window

`MainWindow` shows the instances and starts everything else. The menus, toolbars and actions are in `MainWindow.ui`. A slot named `on_<action>_triggered` is connected by its name.

Functions which you will need:

| Function | Use |
| --- | --- |
| `runModalTask(task)` | Run a task with a progress dialog, show errors and warnings |
| `instanceFromInstanceTask(task)` | The same for a task which creates an instance. It adds the staging step |
| `addInstance(url, extraInfo)` | Open the dialog for a new instance, for example with an address filled in |
| `processURLs(urls)` | Handle everything which comes from outside: files dropped on the window, links from the browser, the command line |
| `setInstanceActionsEnabled(enabled)` | Turn the actions for the selected instance on or off |

`processURLs` receives data from other programs. A web page can call it with a link. Ask the user before you act on an address, as the import of a pack does.

## Two forms of the instance window

`InstanceWindow` exists in two forms:

| Form | Opened by | Shown as | First page |
| --- | --- | --- | --- |
| Editor | `Application::editInstance` | A page inside the main window, with a button to go back | `version` |
| Console | `Application::showInstanceWindow` | A window of its own | `console` |

They have the same pages. Each instance has at most one of them at a time.

- Ask `window->isWindow()` to know which form you have. Only the console counts as an open window of the program.
- Opening another instance closes the current editor first. The editor asks its pages to save. If one refuses, the old editor stays and `editInstance` returns false.
- When a game starts, the open window saves all pages and shows the page `console`.
- When the instance is deleted, the window closes without saving.

## Pages

Most of the user interface consists of pages. A page is a `QWidget` which is also a `BasePage` (`launcher/ui/pages/BasePage.h`). `PageContainer` shows a list of them at the side and one at a time in the middle.

| Function | Meaning |
| --- | --- |
| `id()` | Fixed name, used in code to open the page. Do not translate it. |
| `displayName()`, `icon()` | What the list shows |
| `apply()` | Save. Return false when the user must correct something first. |
| `shouldDisplay()` | False hides the page from the list. It is asked again when the instance starts or stops. |
| `openedImpl()`, `closedImpl()` | The page is shown or hidden. Start and stop expensive work here. |
| `helpPage()` | Name of the help page. An empty name does nothing. |
| `retranslate()` | The language has changed |

Rules:

- The constructor of every page runs when the window opens, also for hidden pages. Load files and send requests in `openedImpl()`. Otherwise every page slows down the opening of the window.
- `apply()` is called for all pages, also for pages which were never opened or are hidden. It must then not overwrite anything with empty fields.
- `apply()` runs before each launch while the window is open. If it returns false, the game does not start. Show the reason in that case.

### Add a page to the instance editor

1. Create the class in `launcher/ui/pages/instance/`. `NotesPage` is the smallest example.
2. Add it in `InstancePageProvider::getPages()` in `launcher/InstancePageProvider.h`. The order there is the order in the list.
3. Add the `.cpp` and `.h` files to `launcher/CMakeLists.txt`.

Mods, resource packs and similar folders share `ExternalResourcesPage` and a model derived from `ResourceFolderModel`. Start there for a new kind of folder.

### Add a page to the settings

1. Create the class in `launcher/ui/pages/global/`. Load the values in the constructor and write them in `apply()`.
2. Add it where the constructor of `Application` fills `m_globalSettingsProvider`.
3. Register the settings, see [data-directory.md](data-directory.md#settings).

`Application::ShowGlobalSettings(parent, pageId)` opens the dialog. "OK" calls `apply()` on every page, and so does closing the window. "Cancel" does not save. While the dialog is open, the settings file is not written. After the changes, `Application::globalSettingsApplied` is emitted. Connect to it if your window shows a setting.

The settings for Minecraft and Java are used in two places, for all instances and for one. They are widgets of their own: `MinecraftSettingsWidget` and `JavaSettingsWidget` in `launcher/ui/widgets/`. They receive an instance or null.

### Add a page to the dialog for new instances

See [mod-platforms.md](mod-platforms.md#add-a-source-for-modpacks-only). The page gives the dialog a ready but not started `InstanceTask` with `setSuggestedPack`. The dialog owns this task and deletes it when the page suggests another one.

## Setup wizard

`Application::createSetupWizard()` decides at every start whether the wizard is needed and with which pages:

| Page | Appears when |
| --- | --- |
| `LanguageWizardPage` | no language is chosen |
| `JavaWizardPage` | Java is not found, or the name of the computer has changed. Never when the setting `AutomaticJavaDownload` or `IgnoreJavaWizard` is on |
| `AutoJavaWizardPage` | the user was not asked yet about automatic Java downloads, `AutomaticJavaDownload` and `AutomaticJavaSwitch` are off, and `JavaWizardPage` is not shown. Only in builds which can download Java |
| `PasteWizardPage` | an old setting for the upload of logs is still there |
| `ThemeWizardPage` | the chosen theme or icon theme does not exist |
| `LoginWizardPage` | there is no account, and the Microsoft login is available |

The main window appears only after the wizard. To add a page, derive from `BaseWizardPage`, write its condition into `createSetupWizard()`, and make sure that the page itself ends the condition. Otherwise the wizard comes back at every start.

To see the wizard, start with an empty data directory: `make run RUN_ARGS="--dir $HOME/pohonmc-dev"`. If you have test instances there which you want to keep, rename the directory first.

## Themes

`ThemeManager` loads three kinds of themes. The built-in ones are in the program. The user's own are in the data directory.

| Kind | Classes | Folder of the user | Setting |
| --- | --- | --- | --- |
| Colours and style | `SystemTheme`, `DarkTheme`, `BrightTheme`, `CustomTheme` | `themes/<name>/theme.json`, or `.qss` and `.css` files | `ApplicationTheme` |
| Icons of the interface | `IconTheme` | `iconthemes/<name>/` | `IconTheme` |
| Background picture | `CatPack` | `catpacks/` | `BackgroundCat` |

- Take icons with `QIcon::fromTheme(name)`. Add a new icon to every icon theme in `launcher/resources/`, or it is missing for the users of the others.
- Take colours from the palette. A fixed colour is unreadable in the dark or in the bright theme. Look at your change in both.
- Icons of instances are something else. They are managed by `IconList` in `launcher/icons/`.

## Windows and geometry

- The size of a window is saved in a setting, as Base64 of `saveGeometry()`. The setting must be registered, or the log says "Setting doesn't exist." and the size is not saved.
- A top-level window which the user can keep open must be counted by `Application`. See [architecture.md](architecture.md#the-application-object).
- A dialog on the stack with `exec()` runs its own event loop. Meanwhile the user can close other windows, and objects can be deleted. Check pointers again after `exec()`. A `QPointer` helps.
- Do not block the main thread. While a function reads many files, the window does not react. Use a task.

## Texts

- Put every visible text into `tr()`. Use whole sentences with `%1`. A sentence which is glued together from parts cannot be translated.
- Give the translators a hint with a comment `//:` in the line above when a text is short or has several meanings.
- Use `BuildConfig.LAUNCHER_DISPLAYNAME` for the name of the program.
- Text from the internet, such as a description of a mod, can contain HTML. A label shows it as rich text unless you call `setTextFormat(Qt::PlainText)`.
- Tell the user what happened and what to do next. An error with a code alone does not help.

## Check your change

Look at the change with the dark and the bright theme, with a long language such as German, and with a small window. There are no automatic tests for windows. Keep the logic outside of the widget, where a test can reach it. See [testing.md](testing.md).
