# Developer documentation

Classification: PUBLIC

Start here if you want to change PohonMC Launcher. These documents explain how the code works and why it is built this way. They are for people who know C++ and have not seen this code before.

The documents describe the code of the `develop` branch. When you change behaviour which is described here, change the document in the same pull request.

## First steps

1. Build and test the launcher with the commands in [AGENTS.md](../AGENTS.md#build-run-test).
2. Run it with a data directory of its own, so that your real instances are safe: `make run RUN_ARGS="--dir $HOME/pohonmc-dev"`. Do not use a directory in the temporary folder of the system, see [data-directory.md](data-directory.md#work-with-a-directory-of-your-own).
3. Read [architecture.md](architecture.md) and [tasks.md](tasks.md). Nearly everything else builds on these two.
4. Read [CONTRIBUTING.md](../CONTRIBUTING.md) before you write code for a pull request.

## Entry points

| I want to ... | Read |
| --- | --- |
| understand how the program is put together | [architecture.md](architecture.md) |
| find the place for new code | [Where to put new code](architecture.md#where-to-put-new-code) |
| write something which takes time, or fix a dialog which never closes | [tasks.md](tasks.md) |
| download a file or call a web API | [networking.md](networking.md) |
| add a setting | [Settings](data-directory.md#settings) |
| know which file holds what | [data-directory.md](data-directory.md) |
| store new data of the user | [Which files are copied](data-directory.md#which-files-are-copied) |
| change how the game is started | [From the button to the game](instances-and-launch.md#from-the-button-to-the-game) |
| understand versions, mod loaders and metadata | [Components](instances-and-launch.md#components) |
| add a source for mods or modpacks | [mod-platforms.md](mod-platforms.md) |
| change the import or export of packs | [Import a modpack file](mod-platforms.md#import-a-modpack-file) |
| change share codes | [Change the format](share-codes.md#change-the-format) |
| run the share code service and the launcher together | [Run it all locally](share-codes.md#run-it-all-locally) |
| add a page, a dialog or a step in the setup wizard | [ui.md](ui.md) |
| find the cause of a bug | [debugging.md](debugging.md) |
| write or run tests | [testing.md](testing.md) |
| change an address, a client id or a build option | [configuration.md](configuration.md) |
| take over changes from the upstream project | [merging-upstream.md](merging-upstream.md) |
| publish a release | [releasing.md](releasing.md) |

## All documents

| Document | Content |
| --- | --- |
| [architecture.md](architecture.md) | Big picture, modules, start-up order, global services, command line |
| [tasks.md](tasks.md) | The contract of a `Task`, ownership, wrapping, abort, common mistakes |
| [networking.md](networking.md) | Requests, jobs, cache, checksums, retries, headers |
| [instances-and-launch.md](instances-and-launch.md) | Files of an instance, components, metadata, launch steps, accounts |
| [mod-platforms.md](mod-platforms.md) | Modrinth, CurseForge and others, import, export, how to add a source |
| [share-codes.md](share-codes.md) | Share codes from end to end, how to change the format |
| [data-directory.md](data-directory.md) | Choice and layout of the data directory, settings, migration |
| [ui.md](ui.md) | Main window, instance editor, pages, settings, setup wizard, themes |
| [debugging.md](debugging.md) | Logs, logging categories, symptoms and causes |
| [testing.md](testing.md) | How to write and run tests |
| [configuration.md](configuration.md) | Build variables, addresses, keys and client ids |
| [merging-upstream.md](merging-upstream.md) | How changes from PineconeMC and Prism Launcher are merged |
| [releasing.md](releasing.md) | How a release is made |

## Words

| Word | Meaning |
| --- | --- |
| Instance | One isolated installation of Minecraft, with its own mods and settings |
| Component | One building block of an instance: Minecraft, a mod loader, a library |
| Metadata, meta | The descriptions of versions which the launcher downloads |
| Task | One piece of asynchronous work |
| Flame | The name of CurseForge in the code |
| OneSix | The old name of the only real type of instance, still used in `instance.cfg` |
| Staging | The temporary folder in which a new instance is built |
| miho | The name of Pohon Craft in its own code |
| Upstream | PineconeMC, and above it Prism Launcher |

## Rules for these documents

- `docs/` is the public website. Developer documents belong in `dev-docs/`.
- Name code by its file and its function or class. Do not use line numbers, because they change.
- Say why a rule exists and what happens when it is broken.
- Never write down the value of a key, a token or a client id. Names are enough.
- Put `Classification: PUBLIC` under the title. Do not add anything which must not be public.
- Check the file with markdownlint, as `.github/workflows/markdown.yml` does.
