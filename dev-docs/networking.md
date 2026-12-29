# Networking

Classification: PUBLIC

After reading this document you can download a file or call a web API from the launcher, cache the answer, check it, and choose the right behaviour for errors and retries.

The code is in `launcher/net/`. Every request is a `Task`, so read [tasks.md](tasks.md) first.

## The parts

| Part | Job |
| --- | --- |
| `Net::NetRequest` | One HTTP request, as a task. Sets the headers and the timeout, gives the data to the sink. |
| `Net::Download`, `Net::Upload` | The two usual requests, GET and POST. |
| `Net::ApiDownload`, `Net::ApiUpload` | The same, plus the headers which CurseForge and Modrinth want. |
| `Net::Sink` | Receives the data: memory, a file, or the cache. |
| `Net::Validator` | Looks at the data while it arrives and can refuse it. |
| `NetJob` | A group of requests with a limit, retries and a question to the user. |
| `HttpMetaCache` | The index of cached files. |

```mermaid
flowchart LR
    caller[Your code] --> job[NetJob]
    job --> request[NetRequest]
    request --> sink[Sink]
    sink --> validators[Validators]
    sink --> target[Memory, file or cache]
```

## Rules

1. Send every request through `NetRequest` and `NetJob`. A bare `QNetworkAccessManager` does not get the user agent, the timeout setting, the API headers, the retries and the cache. If you also create your own manager, the user's proxy settings are missing, and the request fails on a network which needs the proxy.
2. Use `APPLICATION->network()` as the network manager.
3. Use `Net::ApiDownload` or `Net::ApiUpload` for CurseForge and Modrinth, also for their file servers. Without the headers, a CurseForge request has no API key and a Modrinth request does not carry the user's token. The headers are only added for the known hosts, so using these for another address is harmless.
4. Handle `failed` and `aborted`, not only `succeeded`. See [the task contract](tasks.md#the-contract).
5. Do not send requests which the user did not cause. This fork has removed the requests which the launcher made on its own, see [merging-upstream.md](merging-upstream.md).
6. Call `setAskRetry(false)` on a job for something secondary, such as an icon. Otherwise a dialog about failed downloads interrupts the user for something which does not matter.

## Download into memory

```cpp
auto job = makeShared<NetJob>(tr("Project information"), APPLICATION->network());
auto [request, response] = Net::ApiDownload::makeByteArray(QUrl(address));
job->addNetAction(request);

connect(job.get(), &Task::succeeded, this, [this, response] { useAnswer(*response); });
connect(job.get(), &Task::failed, this, [this](const QString& reason) { showError(reason); });
connect(job.get(), &Task::aborted, this, [this] { stopWaiting(); });

m_job = job;
job->start();
```

`response` is a plain pointer to a `QByteArray` which belongs to the request. It is valid as long as the request exists. Keep the job in a member, and copy the data if you need it after the job is gone. A pointer which is used later reads freed memory.

The answer comes from outside. Parse it with the functions in `launcher/Json.h`, catch the exception, and tell the caller when the data is not what you expected. A callback which returns silently on bad data leaves the user waiting.

## Download into a file

`makeFile(url, path)` writes through a `FileSink`. The data goes to a temporary file next to the target. The target is replaced only after the request and all validators have succeeded, so a broken download does not damage an existing file.

## Download through the cache

```cpp
auto entry = APPLICATION->metacache()->resolveEntry("general", "example/list.json");
job->addNetAction(Net::ApiDownload::makeCached(url, entry));
// after success the file is at entry->getFullPath()
```

The first argument of `resolveEntry` is a base: a name for a folder in the data directory. The bases are registered in the constructor of `Application`. The second argument is the path inside it. A base which is not registered has no folder, and the entry is refused later. Add the new base in `launcher/Application.cpp`.

What happens next depends on the entry:

- The entry is fresh: no request is sent at all.
- The entry is known and still valid, and you called `entry->setStale(true)`: the request asks the server whether the file has changed, with `If-Modified-Since` and `If-None-Match`. The answer 304 keeps the file.
- In all other cases the whole file is downloaded.

`resolveEntry` forgets an entry when the file is missing, when it was changed on the disk, or when its time is over. It then returns a new stale entry which knows nothing about the old file. So an expired file is downloaded again completely, even if it has not changed on the server.

The time comes from `max-age` in the header `Cache-Control`, else from the date in `Expires`. Without both headers it is one week. A `Cache-Control` without `max-age`, or a date which cannot be read, means that the entry has expired at once. The option `MakeEternal` keeps the file for ever. Use it only for addresses whose content cannot change.

Call `entry->setStale(true)` when you need to know the current state of the server, for example for a list which the user refreshes.

The index is the file `metacache` in the data directory. It is written 30 seconds after the last change and when the launcher ends. "Clear Metadata Cache" in the help menu empties the whole cache through `evictAll()`.

## Check what you download

Add validators to the request before the job starts. The request owns them.

```cpp
request->addValidator(new Net::ChecksumValidator(QCryptographicHash::Sha512, expectedHash));
```

`ChecksumValidator` with an empty expected hash accepts everything. If a hash is required, check that it is there before you create the validator.

Write your own class derived from `Net::Validator` when the content itself must be checked before it replaces a cached file. `launcher/meta/BaseEntity.cpp` does this for metadata: a file which cannot be parsed never reaches the cache.

## Errors and retries

There are three layers. Know which one you use.

| Layer | When | What it does |
| --- | --- | --- |
| Request option `AutoRetry` | HTTP 429 | Waits for the time in `Retry-After`, or 10, 20 and 40 seconds, then tries again. Gives up when the wait is over 60 seconds or after 4 repeated tries. |
| `NetJob`, automatic | any failure except HTTP 404 | Tries the failed requests again, three attempts in all. |
| `NetJob`, with the user | the job still has failures, and the computer seems to be online | Opens `NetworkJobFailedDialog`, where the user can try again. Controlled by the setting `NumberOfManualRetries` and by `setAskRetry()`. |

A POST may arrive at the server even if the answer is lost. The job then sends it again. For a POST which creates something, start the request alone, without a `NetJob`. `ShareCodeCreateTask` in `launcher/modplatform/share/SharePack.cpp` does this. A request outside a job needs `setNetwork(APPLICATION->network())` first.

Other options and limits:

- `AcceptLocalFiles` succeeds after an error when there is already a local copy.
- The timeout is the setting `RequestTimeout`, in seconds. It counts the time without any data, not the whole download.
- The number of parallel requests is the setting `NumberOfConcurrentDownloads`, unless you give the constructor of `NetJob` a number.
- Redirects are followed, up to a limit. A redirect from `https` to `http` is refused, and the request fails. The headers `x-api-key` and `Authorization` are not sent on to a different server, that is another scheme, host or port. The body is sent on after a 307 or 308, so a token in a body is not protected. If that server needs a key too, a header proxy must add it for it, see [Add a header](#add-a-header).

After a failure, `getFailedActions()` returns the failed requests. `replyStatusCode()` is the HTTP status. It is 0 when no answer came, and -1 when no request was sent, so test for `<= 0` to detect that the server did not answer. `errorString()` is the text from Qt. Do not show the raw text of a server to the user without a sentence of your own.

## Add a header

Derive from `Net::HeaderProxy`, or use `Net::RawHeaderProxy` for fixed headers, and add it with `addHeaderProxy()`. A header for a new API belongs in `launcher/net/ApiHeaderProxy.h`, with a check of the host, so that a key is never sent to a different server.

A header which carries a key or a token needs two more things:

- A proxy which checks the host itself, as `Net::ApiHeaderProxy` does, must override `checksServer()` and return true. Otherwise its headers are left out when the launcher follows a redirect to a different server, even to a host for which the proxy would add them.
- The launcher follows redirects itself only when the request has the header `x-api-key` or `Authorization`. A request with a key under another name is redirected by Qt, which sends every header to the new server. Add the new name to that check in `NetRequest::executeTask`.

Do not put a key or a token into an address. Addresses are written to the log.

## See what happens

The logging categories are listed in [debugging.md](debugging.md#logging-categories). `launcher.task.net.download` with debug output shows every request with its address and the redirects.

## Test network code

The test programs have no `Application` object, so code which uses `APPLICATION` cannot run in them. A test must also not need the internet. So put the logic where a test can reach it:

- one function which builds the address or the body,
- one function which turns the bytes of an answer into your data or an error,
- a small task around them which only sends the request.

`tests/SharePack_test.cpp` tests the share code client this way, with JSON files as answers.

To test the behaviour of a request itself, serve it with `HttpTestServer` (`tests/HttpTestServer.h`). `NetRequest` asks `Application` for the user agent and the timeout when it is compiled with `LAUNCHER_APPLICATION`, and the library `Launcher_logic` always is. Such a test must therefore compile the network sources itself, without that definition. [testing.md](testing.md) has the details.
