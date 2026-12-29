# Testing

Classification: PUBLIC

After reading this you can run the tests, add one, and tell what CI will check.

The launcher's tests are QtTest programs in `tests/`, one program per `*_test.cpp` file. All but `NetRequest` link the `Launcher_logic` library. The share code service has its own tests in `server/share-codes/test/`.

## Run the tests

```sh
make test
```

This builds everything and runs `ctest`. While working on one test, build and run only that one. The target and test name is the `TEST_NAME` in `tests/CMakeLists.txt`.

```sh
cmake --build build --config Debug --target Task
ctest --test-dir build -C Debug -R '^Task$' --output-on-failure
```

The program is also a normal executable (`build/Debug/Task` with the `Makefile` setup). `-functions` lists its test functions, and passing a function name runs only that function.

Most tests use `QTEST_GUILESS_MAIN` and need no display. `IconList` and `ServersPage` use `QTEST_MAIN`, because one loads icons and the other creates widgets. `ctest` starts both with `QT_QPA_PLATFORM=offscreen`, set in `tests/CMakeLists.txt`. Do the same for a new test with `QTEST_MAIN`. When you start such a test directly on a computer without a display, set the variable yourself:

```sh
QT_QPA_PLATFORM=offscreen build/Debug/IconList
```

## Write a test

1. Create `tests/<Name>_test.cpp`.

   ```cpp
   #include <QTemporaryDir>
   #include <QTest>

   #include <FileSystem.h>

   class ExampleTest : public QObject {
       Q_OBJECT
      private slots:
       void readsBackWhatItWrote()
       {
           QTemporaryDir dir;
           QVERIFY(dir.isValid());
           const auto path = FS::PathCombine(dir.path(), "file.txt");

           FS::write(path, "hello");

           QCOMPARE(FS::read(path), QByteArray("hello"));
       }
   };

   QTEST_GUILESS_MAIN(ExampleTest)

   #include "Example_test.moc"
   ```

2. Register it in `tests/CMakeLists.txt`.

   ```cmake
   ecm_add_test(Example_test.cpp LINK_LIBRARIES Launcher_logic Qt${QT_VERSION_MAJOR}::Test
       TEST_NAME Example)
   ```

   A file which is not registered is never compiled, so nothing tells you that it did not run.

3. Add the license header. Copy it from a neighbouring file, as described in [AGENTS.md](../AGENTS.md#license-headers).

### Fixtures

Put input files in `tests/testdata/<Area>/` and find them with `QFINDTESTDATA("testdata/<Area>")`, which resolves the path relative to the test source. It returns an empty string when nothing is found, so check the result.

| Rule | Reason |
| --- | --- |
| Copy a fixture into a `QTemporaryDir` before changing it. | The fixture is part of the source tree. A test which writes to it changes the result of the next run. |
| Keep new input files inside the directories listed in `nix/unwrapped.nix`, or add them there. | The Nix package builds from that list and runs the tests, so a file outside it is missing in that build. |
| `server/share-codes/fixtures/` is read by both `tests/SharePack_test.cpp` and the service tests. | The C++ and JavaScript validators must accept and reject the same manifests. Pohon Craft (miho) keeps an identical copy. |

### Portability

The tests run on Linux, macOS and Windows, but a pull request only runs them on Linux.

- Avoid POSIX-only calls and paths such as `/dev`, or guard them with `#ifdef`.
- Use `QSKIP` with the reason when a platform cannot do what the test needs. `tests/DataMigration_test.cpp` does this for file permissions.
- Do not depend on timing tighter than several seconds. CI disks and runners can be slow.
- Do not contact remote servers. A test must not fail because a server is slow or down.

## What a test cannot use: the `Application` object

No `Application` is created in tests. The two macros behave differently, and only one of them is safe.

| Macro (`launcher/Application.h`) | In a test |
| --- | --- |
| `APPLICATION_DYN` | `nullptr`, because it uses `dynamic_cast`. |
| `APPLICATION` | **Not null.** It is a `static_cast` of the plain `QCoreApplication` which QtTest creates. Using it is undefined behaviour, usually a crash. A null check does not protect you. |

So code under test must either not use the application, or guard it:

```cpp
if (auto* app = APPLICATION_DYN) {
    // use app
}
```

This rules out testing anything which reads settings or accounts from the application, including most dialogs. Network requests are affected too: inside `Launcher_logic`, `Net::NetRequest` asks the application for the user agent when it starts, because that library is compiled with `LAUNCHER_APPLICATION`. The updater compiles the same network sources without that definition, and a test which needs real requests has to do the same.

`tests/CMakeLists.txt` lists these sources in `NET_TEST_SOURCES` and builds the test `NetRequest` from them, without `Launcher_logic`. When one of them starts to use another file, add that file to the list, or the test does not link. The server for such a test is `tests/HttpTestServer.h`: it answers HTTP requests on `127.0.0.1` with what your function returns, and records every request.

To make logic testable, put it in a function which takes what it needs as arguments. `DataMigration::decideLegacyDataAction` (paths in, decision out) and `SharePack::parseManifest` (bytes in, result out) are examples.

## Share code service

The service needs Node 26 or newer and has no dependencies. With an older Node some tests fail.

```sh
cd server/share-codes
node --test
```

To test the container image as CI does, you also need Docker, `curl` and `jq`.

```sh
docker build --tag share-codes server/share-codes
server/share-codes/test/smoke-image.sh share-codes
```

## Website

`scripts/website.test.mjs` checks the website in `docs/`: the download page, and the links in the news feed which point to a section of the website or of `README.md`. Run it after a change to one of them. It has no dependencies.

```sh
node --test scripts/website.test.mjs
```

## What CI runs, and when

| Workflow | When | What |
| --- | --- | --- |
| `unit-tests.yml` | Every pull request | Builds the test programs and runs them on Linux, `Debug`. Checks the website with `scripts/website.test.mjs`. |
| `clang-format.yml` | Pull requests which touch C++ or Objective-C++ | Formatting of the changed lines. |
| `clang-tidy.yml` | Every pull request and the merge queue | `clang-tidy` on the changed lines, with precompiled headers off. |
| `markdown.yml` | Pull requests which touch Markdown | `markdownlint` on all files. |
| `share-codes.yml` | Pull requests and pushes to `develop` which touch `server/share-codes/` | Service tests and image smoke test. Publishes the image from `develop`. |
| `build.yml` | Pushes to `develop` and `release-*` which touch code or build files, by hand, and for releases | Builds, tests and packages on Linux, Windows and macOS, x86-64 and ARM. |
| `nix.yml` | Pushes to `develop` and `release-*` which touch relevant files, tags, by hand | `nix flake check` (formatting and lint) and the Nix package with its tests. |
| `pages.yml` | Pushes to `develop` which touch `docs/`, by hand | Publishes the website. |
| `release.yml` | Tags | Release, see [releasing.md](releasing.md). |
| `container.yml` | Merge queue, by hand | Development container image. |

The workflows are in `.github/workflows/`.

A green pull request does not prove that every platform builds. `unit-tests.yml` does not compile the launcher executable, the updater, or code which only exists on Windows or macOS. Watch the `Build` run on `develop` after merging.

## Build without precompiled headers

`Launcher_USE_PCH` is `ON` by default, and the precompiled header silently supplies includes. A file which forgot one compiles for you and fails in a build without it, such as the `clang-tidy` workflow. When you add or move includes, check with a separate build directory:

```sh
make build BUILD_DIR=build-nopch CMAKE_ARGS=-DLauncher_USE_PCH=OFF
```

## Compiler cache

CI uses `sccache` for Debug builds, or `ccache` on MinGW, through `CMAKE_C_COMPILER_LAUNCHER` and `CMAKE_CXX_COMPILER_LAUNCHER`. Locally:

```sh
make configure CMAKE_ARGS="-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache"
```

- With precompiled headers on, `ccache` also needs `CCACHE_SLOPPINESS=pch_defines,time_macros`. Turning `Launcher_USE_PCH` off avoids the issue.
- If you build several checkouts of the repository, set `CCACHE_BASEDIR` to the checkout being built and `CCACHE_NOHASHDIR=1`, so that they can share results.
