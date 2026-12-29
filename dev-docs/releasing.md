# Releasing PohonMC Launcher

Classification: PUBLIC

After reading this you can cut a release, check it before users see it, and recover when a step fails.

A release is made by pushing a tag. `.github/workflows/release.yml` builds every platform and creates a **draft** GitHub release. Nothing reaches users until you publish that draft.

```mermaid
flowchart TD
    A[Version bump merged into develop] --> B[Push tag X.Y.Z]
    B --> C{verify_version: tag equals CMake version?}
    C -- no --> D[Delete the tag, fix, tag again]
    C -- yes --> E{build_release: all platforms build and pass tests?}
    E -- no --> F[Re-run failed jobs, or fix and tag again]
    E -- yes --> G[create_release: draft with assets and SHA256SUMS]
    G --> H[attest_release: build provenance]
    H --> I[You check the draft and publish it]
```

## Rules

| Rule | Reason | What happens if you break it |
| --- | --- | --- |
| The tag is exactly `MAJOR.MINOR.PATCH`, with no `v` prefix. | The in-app updater compares release tags with the version compiled into the launcher. | `verify_version` fails and nothing is built. |
| Push no other tags. | `release.yml` runs for every tag. | A tag such as `backup-1` starts a release run that fails in `verify_version`. |
| Keep the release asset names that `release.yml` produces. | Installed launchers choose their download by matching the asset name against the artifact name they were built with (`PrismUpdaterApp::validReleaseArtifacts` in `launcher/updater/prismupdater/PrismUpdater.cpp`), and AppImages look up a fixed `.zsync` name. | Installed copies report that there is no asset for their platform, or stop updating. |
| Never move or reuse the tag of a published release. | Installed launchers update only to a higher version number. | People who already installed the release never get the replacement. |

## 1. Bump the version

Open a pull request into `develop` with these changes.

1. In `CMakeLists.txt`, set `Launcher_VERSION_MAJOR`, `Launcher_VERSION_MINOR` and `Launcher_VERSION_PATCH`. Keep each on its own `set(...)` line, because `release.yml` reads them with `sed`.
2. In `nix/unwrapped.nix`, update the `MAJOR.MINOR` part of `version = "MAJOR.MINOR-unstable-${date}"`. A patch release leaves it unchanged.

The release entry in the Linux metainfo file is generated from the CMake version and the build date (`program_info/io.github.kodin00.PohonMCLauncher.metainfo.xml.in`), so you do not edit it.

## 2. Check before tagging

1. Merge the pull request and wait for the `Build` workflow (`.github/workflows/build.yml`) on `develop` to pass. It builds and tests every platform. Pull requests only run the Linux tests.
2. Rehearse the Release configuration. Builds from `develop` are Debug builds, except the Windows MSVC ones, so a problem which only appears in Release would otherwise show up after you tag:

   ```sh
   gh workflow run build.yml --ref develop -f build-type=Release
   ```

   Start it after the build from step 1 has finished. `build.yml` cancels an older run for the same branch, so a new run of either kind stops the other. The rehearsal does not use the `Release` environment, so it says nothing about secrets which are stored only there.
3. Download at least one installer from the rehearsal run and start it.
4. Confirm the version on the commit you are about to tag:

   ```sh
   git fetch origin
   git show origin/develop:CMakeLists.txt | grep 'set(Launcher_VERSION_'
   ```

A branch named `release-*` also triggers `Build` when pushed. A branch named `release/...` does not.

## 3. Tag

Replace `12.2.0` with your version and `<commit>` with the commit you checked.

```sh
git tag 12.2.0 <commit>
git push origin 12.2.0
```

`release.yml` then runs these jobs in order.

| Job | What it does |
| --- | --- |
| `verify_version` | Compares the tag with the three version lines in `CMakeLists.txt`. |
| `build_release` | Runs `build.yml` with `build-type: Release` in the GitHub environment `Release`, including the tests and code signing. |
| `create_release` | Renames the build artifacts, adds a source archive, writes `SHA256SUMS` and creates the draft release. |
| `attest_release` | Records a build provenance attestation for every file listed in `SHA256SUMS`. |

The tag also starts `.github/workflows/nix.yml`, which builds the Nix release package. It is separate from the release run.

## 4. Check the draft

**Signing.** Missing signing material does not fail the build. Open the run summary and look for these warnings.

| Warning starts with | Missing |
| --- | --- |
| `Skipped code signing for Linux AppImage` | `GPG_PRIVATE_KEY` or `GPG_PRIVATE_KEY_ID` |
| `Using ad-hoc code signing for macOS` | `APPLE_CODESIGN_ID` and its certificate |
| `Skipping notarization` | `APPLE_NOTARIZE_PASSWORD` and the other notarization values |
| `Skipped code signing for Windows` | The Azure settings |
| `Sparkle Signature (ed25519): No private key available` | `SPARKLE_ED25519_KEY` |

The full list of secret names is in [configuration.md](configuration.md#ci-secrets-and-variables). API key secrets which are not set produce no warning: the build uses the values committed in `CMakeLists.txt`.

**Files.** The draft must hold 22 files. `X.Y.Z` is the version.

| Platform | Files |
| --- | --- |
| Linux | `PohonMC-Linux-x86_64.AppImage`, `PohonMC-Linux-aarch64.AppImage`, their two `.zsync` files, `PohonMC-Linux-Qt6-Portable-X.Y.Z.tar.gz`, `PohonMC-Linux-aarch64-Qt6-Portable-X.Y.Z.tar.gz` |
| Windows | For each of `MSVC`, `MSVC-arm64`, `MinGW-w64` and `MinGW-arm64`: `PohonMC-Windows-<kind>-X.Y.Z.zip`, `PohonMC-Windows-<kind>-Portable-X.Y.Z.zip`, `PohonMC-Windows-<kind>-Setup-X.Y.Z.exe` |
| macOS | `PohonMC-macOS-X.Y.Z.zip`, `PohonMC-macOS-X.Y.Z.dmg` |
| Other | `PohonMC-X.Y.Z.tar.gz` (source), `SHA256SUMS` |

**Contents.** After `attest_release` has finished, download the files you want to test and verify them.

```sh
gh release download 12.2.0 --repo kodin00/PohonMC --dir release-check
cd release-check
sha256sum -c SHA256SUMS
gh attestation verify PohonMC-Linux-x86_64.AppImage --repo kodin00/PohonMC
```

Install and start the launcher on each operating system you have, and check that it shows the new version.

**Notes.** The workflow creates the release without a description. Write it now: the in-app updater shows it to users.

## 5. Publish

Publish the draft as a normal release, not as a pre-release, and keep it marked as the latest one. Three things depend on that:

- The download page reads GitHub's latest release (`docs/downloads.js`).
- AppImages are built to update from the latest release.
- The in-app updater ignores drafts, and ignores pre-releases unless asked for them.

Then check:

1. The [download page](https://kodin00.github.io/PohonMC/#downloads) shows the new version and its links work.
2. An older installed version offers the update. Test this on Windows or Linux.

On macOS there is no in-app updater in these builds, because `MACOSX_SPARKLE_UPDATE_FEED_URL` and `MACOSX_SPARKLE_UPDATE_PUBLIC_KEY` are empty by default and `build.yml` does not set them. macOS users download the new version themselves.

To announce the release in the launcher's news bar, add an entry to `docs/feed/feed.xml` following the instructions at the top of that file. It is deployed when it reaches `develop` (`.github/workflows/pages.yml`), so merge it only after publishing.

## When a step fails

| Failure | What to do |
| --- | --- |
| `verify_version` fails | Delete the tag (commands below), correct the version or the tag name, and push the tag again. Nothing was built. |
| A build job fails for a temporary reason (download, runner, signing or notarization service) | Use **Re-run failed jobs** on the run page, or `gh run rerun <run-id> --failed`. |
| A build job fails because of the code | Fix it through a pull request into `develop`. No release exists yet, so delete the tag and create it again on the fixed commit. |
| `create_release` fails | Read the log. A missing asset stops the step `Package artifacts properly` (Linux and macOS files) or `Compute checksums` (Windows files). If a draft was left behind, delete it, then re-run the failed job. |
| `attest_release` fails | Re-run the failed job. The draft already exists and does not need to change. Do not publish before the attestation exists. |
| The draft is wrong | Delete the draft and the tag, fix, and tag again. |
| A published release is broken | Mark it as a pre-release (`gh release edit 12.2.0 --prerelease`) so the download page and updaters stop offering it. Then release the next patch version with the fix. |

To delete a tag which has no published release:

```sh
git push origin --delete 12.2.0
git tag --delete 12.2.0
```
