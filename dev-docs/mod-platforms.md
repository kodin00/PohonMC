# Mod platforms

Classification: PUBLIC

After reading this document you know how the launcher searches for and installs mods and modpacks, how it imports and exports packs, and what you must touch to add another source.

The code without a user interface is in `launcher/modplatform/`. The pages are in `launcher/ui/pages/modplatform/`. In the code, CurseForge is called "Flame".

## Two kinds of sources

| Kind | Sources | What they offer |
| --- | --- | --- |
| Full provider | Modrinth, CurseForge | Search, single mods and other resources, updates, dependencies, modpacks, export |
| Only modpacks | ATLauncher, FTB, FTB Legacy, FTB App import, Technic | A page in the dialog for new instances and one task which installs the pack |

A share code is not a source of its own in this sense. It describes a pack whose files come from elsewhere. See [share-codes.md](share-codes.md).

Decide first which kind you add. The second kind is a small, separate piece of work. The first one touches about 20 files, because many places in the code assume exactly two providers.

## The common model

`launcher/modplatform/ModIndex.h` has the types which both providers fill:

| Type | Meaning |
| --- | --- |
| `ModPlatform::ResourceProvider` | `MODRINTH` or `FLAME` |
| `ModPlatform::IndexedPack` | A project: name, author, icon, versions |
| `ModPlatform::IndexedVersion` | One file of a project: address, hash, game versions, loaders, dependencies |
| `ModPlatform::ModLoaderTypes` | Set of mod loaders |
| `ModPlatform::ProviderCapabilities` | Names and hash types of a provider |

`ResourceAPI` (`launcher/modplatform/ResourceAPI.h`) is the base class for the web API of a full provider. `ModrinthAPI` and `FlameAPI` derive from it. It contains the sequence "request, parse, call back". A provider supplies the parts which differ:

| Function | You supply |
| --- | --- |
| `getSearchURL`, `getInfoURL`, `getVersionsURL`, `getDependencyURL` | The addresses. An empty result means "not possible". |
| `documentToArray` | The list inside the answer |
| `loadIndexedPack`, `loadExtraPackInfo`, `loadIndexedPackVersion` | One JSON object turned into the common types |
| `getProjects` | A request for several projects at once |
| `getSortingMethods` | The choices for sorting |

Rules for callers:

- `searchProjects`, `getProjectInfo`, `getProjectVersions` and `getDependencyVersion` return a task which has not been started. You keep it and start it.
- The result can be null when the provider has no address for the request. Check it.
- Supply all three callbacks: `on_succeed`, `on_fail`, `on_abort`. They run while the task runs, so the object which they use must still exist. `ResourceModel` has a guard for this.
- `getDependencyVersion` does not call `on_abort`. Connect to the signal `aborted` of the returned task instead.

Answers of a server can always differ from what you expect. One broken entry in a list is skipped and logged. A broken answer as a whole must end in `on_fail`.

## Install a mod

1. `ResourceDownloadDialog` (`launcher/ui/dialogs/ResourceDownloadDialog.cpp`) shows one page for each provider. The list is a `ResourceModel`, which calls the `ResourceAPI`.
2. Every selected version becomes a `ResourceDownloadTask`. It writes the metadata of the mod and downloads the file with a check of its hash.
3. `GetModDependenciesTask` adds the mods which are needed.
4. The folder model, for example `ModFolderModel`, sees the new file.

The metadata is a small file next to the mod, `mods/.index/<name>.pw.toml`, in the format of packwiz. It says which project and version the file belongs to. Updates, export and share codes depend on it. `EnsureMetadataTask` creates it for files which the user has copied by hand, by asking the providers for the hash. The setting `ModMetadataDisabled` turns the metadata off, and then these functions cannot identify the mods.

Updates work the same way in reverse: `ResourceUpdateDialog` runs `ModrinthCheckUpdate` and `FlameCheckUpdate`, which compare the files with the newest matching version.

## Import a modpack file

`InstanceImportTask` (`launcher/InstanceImportTask.cpp`) takes a local file or an address. It reads the names in the archive. The first name which is known decides:

| File in the archive | Format | Continues in |
| --- | --- | --- |
| `modrinth.index.json` | Modrinth (`.mrpack`) | `ModrinthCreationTask` |
| `manifest.json` | CurseForge | `FlameCreationTask` |
| `bin/modpack.jar` or `bin/version.json` | Technic | `Technic::TechnicPackProcessor` |
| `instance.cfg`, in any folder | Prism Launcher, MultiMC, or this launcher | `InstanceImportTask::processMultiMC` |

It unpacks the archive into the staging folder of the instance and starts the right task there. [Create an instance](instances-and-launch.md#create-an-instance) explains staging.

To add a format, add its file name to the detection, a value to the type, and a task derived from `InstanceCreationTask`. Choose a file name which other formats do not use.

Treat every pack as hostile. A name in the archive or in the index can contain `../`. Refuse a path which leaves the game folder, check the hash of every download, and do not run anything from the pack.

The index of the pack is kept in the instance, in `mrpack/` or `flame/`. The update of a pack compares the old index with the new one to find out which files it may remove.

## Export a modpack

| Export | Code | Result |
| --- | --- | --- |
| Modrinth | `ModrinthPackExportTask` | `.mrpack` |
| CurseForge | `FlamePackExportTask` | CurseForge zip |
| Launcher | `launcher/ui/dialogs/ExportInstanceDialog.cpp` | zip of the instance |
| List of mods | `ExportToModList` | text, Markdown, HTML and others |
| Share code | `SharePackExportTask` | see [share-codes.md](share-codes.md) |

The first two look at the archives in some folders of the game: for CurseForge mods and resource packs, for Modrinth also shader packs and texture packs. For a mod they first use the metadata in `mods/.index`, when it names the same provider (CurseForge) or an address which the format allows (Modrinth). They look up the other archives at the provider by hash. A file which is identified in one of these ways becomes an entry in the index of the pack. Every other file is copied into the pack as an override.

## Add a source for modpacks only

1. Create `launcher/modplatform/<name>/` with the parser and an install task derived from `InstanceTask`. `launcher/modplatform/technic/SingleZipPackInstallTask.cpp` is a short example.
2. Create `launcher/ui/pages/modplatform/<name>/` with a page derived from `ModpackProviderBasePage`. When the user selects a pack, the page calls `NewInstanceDialog::setSuggestedPack(name, task)`. When nothing valid is selected, it calls it without a task, which disables the button.
3. Add the page in `NewInstanceDialog::getPages()`.
4. If you cache answers, register a base for `HttpMetaCache` in `launcher/Application.cpp`.
5. Put addresses and ids into `buildconfig/`, see [configuration.md](configuration.md).
6. Add the files to `launcher/CMakeLists.txt`, and the credits to `COPYING.md` if you use foreign code.
7. Test the parser with recorded answers in `tests/testdata/`.

## Add a full provider

Do the steps above for its modpacks. Then derive from `ResourceAPI`, extend `ResourceProvider`, and visit every place in this list. Search for `ResourceProvider::` to see whether the list is still complete.

| Place | What depends on the provider |
| --- | --- |
| `launcher/modplatform/ModIndex.cpp` | Name, hash types, address of a project page. `getMetaURL` treats everything except CurseForge as Modrinth. |
| `launcher/modplatform/helpers/HashUtils.cpp` | Which hash identifies a file |
| `launcher/modplatform/packwiz/Packwiz.cpp` | Reading and writing the section `[update]` of the metadata |
| `launcher/modplatform/EnsureMetadataTask.cpp` | Finding a project by its hash |
| `launcher/minecraft/mod/ResourceFolderModel.cpp`, `launcher/minecraft/mod/tasks/GetModDependenciesTask.cpp` | Dependencies, including mods which exist at both providers |
| A class derived from `CheckUpdateTask` | Finding updates |
| `launcher/ui/dialogs/ResourceUpdateDialog.cpp` | Sorting files by provider, and which provider to try next |
| `launcher/ui/dialogs/ChooseProviderDialog.cpp` | The question which provider to use |
| `launcher/ui/dialogs/ResourceDownloadDialog.cpp` | `getPages()` of the five dialogs for mods, resource packs, texture packs, shader packs and data packs, and the page for changing a version |
| `launcher/ui/dialogs/ExportPackDialog.cpp`, `launcher/ui/MainWindow.cpp` | Export |
| `launcher/net/ApiHeaderProxy.h` | Headers and keys for its hosts |
| `launcher/modplatform/share/SharePack.cpp` | Which downloads a share code may contain. This is a change of a format, see [share-codes.md](share-codes.md#change-the-format). |

The order of the values in `ResourceProvider` matters. `ChooseProviderDialog` uses the number of a button as the value. Add a new value at the end.

A `switch` without a `default` helps you: the compiler reports the missing case. An `if` with an `else` does not. Look at those by hand.

## Availability of CurseForge

CurseForge needs an API key. Without one, `Application::updateCapabilities()` does not set `SupportsFlame`, and the pages of CurseForge do not appear. If you test and they are missing, look at the key first. See [configuration.md](configuration.md).

Some authors on CurseForge do not allow downloads by other programs. Such a file has no address. The launcher then shows `BlockedModsDialog` (`launcher/ui/dialogs/BlockedModsDialog.cpp`), where the user downloads the files in the browser. Your code must handle a version with an empty `downloadUrl`.
