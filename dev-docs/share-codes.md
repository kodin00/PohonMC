# Share codes

Classification: PUBLIC

After reading this document you can follow a share code from the button in one launcher to the new instance in another, run the whole chain on your computer, and change the format without breaking anyone.

A share code such as `PM-XXXX-XXXX-XXXX` names a list of mods. The list is called the manifest. It has the versions, hashes and addresses of the mods, but not the mods themselves.

## The parts

| Part | Where | Role |
| --- | --- | --- |
| Contract | `server/share-codes/SPEC.md` | The one description of the codes, the HTTP API and the manifest. **Every change starts here.** |
| Fixtures | `server/share-codes/fixtures/` | Example manifests, and `expectations.json` with what each receiver must do with them |
| Launcher | `launcher/modplatform/share/SharePack.cpp`, `launcher/ui/dialogs/SharePackDialog.cpp`, `launcher/ui/pages/modplatform/SharePackPage.cpp` | Makes and opens codes |
| Service | `server/share-codes/` | Stores manifests. A Node program without dependencies |
| Pohon Craft (called "miho" in its code) | another repository | A server manager. Opens codes, and makes codes for its servers |

This document explains how the parts work together. It does not repeat the rules of the format or the operation of the service. For those, read [SPEC.md](../server/share-codes/SPEC.md) and the [README of the service](../server/share-codes/README.md).

## Kinds of codes

| Kind | Made by | Life |
| --- | --- | --- |
| Snapshot code | the launcher, without a login | Fixed content, 7 days |
| Server code | Pohon Craft, with the service token | Can be updated and deleted, does not expire |
| Legacy code, `POHON1:` | older launchers | Holds the whole manifest in its text. The launcher still opens it. Nothing makes it any more |

## End to end

```mermaid
sequenceDiagram
    participant A as Launcher of the sender
    participant S as Share code service
    participant B as Launcher of the receiver
    participant P as Pohon Craft
    participant M as Modrinth, CurseForge

    A->>M: which of the files without a known address do you have? (Modrinth only, by hash)
    A->>S: POST manifest
    S->>S: validate
    S-->>A: PM code
    Note over A,B: The sender gives the code to a friend
    B->>S: GET code
    S-->>B: manifest
    B->>B: validate, show the preview
    B->>M: download the files
    Note over P: Pohon Craft opens the same code<br>and installs the mods for a server
    P->>S: GET code
    P->>M: download the files
```

### Make a code

1. The user chooses "Share Modpack" in the main window or on the page for mods. `SharePackDialog::showForInstance` runs.
2. `SharePackExportTask` builds the manifest. It uses `ModrinthPackExportTask` to find an address for each mod. The address comes from the index of the pack from which the instance was made, if the file has not changed, or from the metadata in `mods/.index`. Only the remaining files are looked up, at Modrinth and by their hash. CurseForge is not asked, so a mod from there needs its metadata. A mod without an address becomes a manual file, marked with `pohonManualDownload`. This also happens when Modrinth does not answer. The user then sees a warning.
3. `SharePack::sanitizeForExport` cleans names and paths, so that the result passes the validation. An unusual file name costs one entry, not the whole code.
4. In the dialog, the user says for each mod whether the server needs it. The answers are kept in `mods/.pohon-server-requirements.json` in the instance.
5. `ShareCodeCreateTask` validates the manifest again, sends it, and reads the code from the answer.

### Open a code

1. The page "Share Code" in the dialog for new instances is `SharePackPage`. `SharePack::normalizeShortCode` accepts lower case, spaces and missing dashes.
2. `ShareCodeFetchTask` gets the manifest. `SharePack::parseManifest` validates it. The launcher does not trust the service.
3. The preview shows each mod with what will happen to it. `SharePack::launcherAction` decides that.
4. `SharePackImportTask` creates the instance. It writes a Modrinth index with `SharePack::installIndex`, adds the server of the manifest to `servers.dat`, and hands the rest to `ModrinthCreationTask`.

### On the side of Pohon Craft

SPEC.md, section 4, says what Pohon Craft installs. In short, it takes only files from Modrinth, skips mods which are only for the client, and lists CurseForge files and manual files for the user to upload. It refuses packs for Quilt.

## Three validators, one set of rules

The rules of the manifest are implemented three times:

| Program | Validator | Tested by |
| --- | --- | --- |
| Launcher | `SharePack::validate` | `tests/SharePack_test.cpp` |
| Service | `validateManifest` in `server/share-codes/validate.mjs` | `server/share-codes/test/validate.test.mjs` |
| Pohon Craft | in its own repository | its own tests, with a copy of the fixtures |

All three read the fixtures. A rule which has no fixture can drift apart without anyone noticing. Then one program makes a code which another one refuses.

## Change the format

Keep to this order. The rule behind it: everybody must be able to read the new form before anybody writes it.

1. **Contract.** Change `SPEC.md`. Decide whether the change is compatible.
2. **Fixtures.** Add one valid manifest which uses the new form, and one invalid manifest for each new rule. Add both to `expectations.json`.
3. **Service.** Change `validate.mjs` until its tests pass. Deploy the service.
4. **Readers.** Teach the launcher and Pohon Craft to accept the new form. Copy the fixtures to Pohon Craft, so that both copies are identical. Release both.
5. **Writers.** Only now let a program write the new form.

| Shortcut | Result |
| --- | --- |
| A writer is released before the service. | The service answers 422, and nobody can make a code. |
| A writer is released before the readers. | Friends with the older version cannot open the code. |
| The fixtures differ. | Both test suites pass although the programs disagree. |
| A rule is only relaxed in the launcher. | The user sees an error from the service after the launcher said that all is well. |

Is the change compatible? Ask what a program does which does not know it:

- A new optional field which others may ignore is compatible. Check that all three validators really ignore unknown fields in that place.
- A new value for an existing field is not compatible. Older launchers refuse the manifest.
- An incompatible change needs a new `formatVersion`. Older launchers refuse an unknown version with a clear message, and cannot be changed any more. Think about whether you can do without it.

Stored server codes live for ever. The readers must go on accepting every version which was ever written.

Two more rules come from the purpose of the service:

- A manifest is public to everyone who has the code. It must never contain personal data, such as a name of a user, a local path, or the IP address of a player.
- Downloads are only allowed from the hosts in the contract. If the list is longer in one program than in another, codes break. If it contains a host where anyone can put files, it becomes a way to spread malware.

## Run it all locally

You need Node 26 or newer and a build environment for the launcher.

Start the service with a database of its own:

```sh
cd server/share-codes
mkdir -p /tmp/share-codes
DATA_DIR=/tmp/share-codes node server.mjs
```

Build a launcher which uses it, and run it with its own data directory:

```sh
make configure CMAKE_ARGS="-DLauncher_SHARE_CODES_BASE_URL=http://127.0.0.1:8080"
make run RUN_ARGS="--dir $HOME/pohonmc-dev"
```

The address has no slash at the end. It stays in the CMake cache of `build/`, also after another `make configure` without it. Before you make a build for others, remove it from the cache, which brings back the default:

```sh
make configure CMAKE_ARGS=-ULauncher_SHARE_CODES_BASE_URL
```

Removing `build/` has the same effect.

Then make an instance with a few mods, share it, and open the code in the same launcher. To test two launchers, start the second one with another `--dir`.

You can test the service without the launcher:

```sh
curl --header 'Content-Type: application/json' \
  --data-binary @server/share-codes/fixtures/v2-full.json \
  http://127.0.0.1:8080/api/v1/share-codes
```

Server codes need the setting `SHARE_SERVICE_TOKEN`. The README of the service shows it. Use an invented value on your computer, never the real one.

## Test

| What | How |
| --- | --- |
| Launcher | `make test`, or only the test `SharePack` with `ctest --test-dir build -C Debug -R SharePack` |
| Service | `cd server/share-codes && node --test` |
| Image | `server/share-codes/test/smoke-image.sh`, as in the README of the service |

In CI, `.github/workflows/share-codes.yml` runs the tests of the service and of the image when something in `server/share-codes/` changes. A push to `develop` also publishes a new image. It does not deploy it.

The Nix build runs the tests of the launcher too. `nix/unwrapped.nix` lists the fixtures as part of its sources. If you move them, change it there.

## When something fails

| The user sees or you find | Look at |
| --- | --- |
| "This is not a share code" | `SharePack::normalizeShortCode`; the text has too few characters or wrong ones |
| The code is unknown or has expired | HTTP 404. Snapshot codes end after 7 days |
| Too many requests | HTTP 429. The service has limits per address and per day, see the README of the service |
| The service refuses a new code | HTTP 422. The validators of the launcher and the service disagree. The reason is in the answer and in the log of the launcher |
| A mod is marked as missing | When the code was made, the mod had no metadata with an allowed address, and Modrinth did not know the file or did not answer. For a mod from CurseForge, look for its file in `mods/.index` and at the setting `ModMetadataDisabled` |

The texts for each HTTP status are in `SharePack::createErrorMessage` and `SharePack::fetchErrorMessage`.
