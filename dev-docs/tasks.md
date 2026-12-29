# Tasks

Classification: PUBLIC

After reading this document you can write a `Task`, wrap one task in another, make it abortable, and find out why a progress dialog never closes.

A task is one piece of asynchronous work: a download, an unzip, the creation of an instance, one step of a launch. Almost everything in the launcher which takes longer than a moment is a `Task`. The code is in `launcher/tasks/`.

## The contract

`Task` (`launcher/tasks/Task.h`) is a `QObject` with a state.

```mermaid
stateDiagram-v2
    [*] --> Inactive
    Inactive --> Running: start()
    Running --> Succeeded: emitSucceeded()
    Running --> Failed: emitFailed(reason)
    Running --> AbortedByUser: emitAborted()
    Succeeded --> Running: start()
    Failed --> Running: start()
    AbortedByUser --> Running: start()
```

The caller creates the task, connects to its signals and calls `start()`. `start()` sets the state to `Running`, emits `started` and calls your `executeTask()`.

These rules hold for every task:

| Rule | Reason | What you see when you break it |
| --- | --- | --- |
| End every run with exactly one of `emitSucceeded()`, `emitFailed(reason)`, `emitAborted()`. | Returning from `executeTask()` does not end the task. Only these three functions do. | With none: a progress dialog which never closes, or a launch which stands still. With two: the second call is refused. |
| Never call one of them when the task is not running. | The three functions check the state through `ASSERT_NEVER` (`launcher/AssertHelpers.h`). | A debug build stops at the assertion. A release build logs "failed while not running", "aborted while not running" or "succeeded while not running" and ignores the call. |
| `return` directly after an `emit...` call in `executeTask()`. | The code after it still runs. | A task which fails and then goes on, and then ends a second time. |
| Do not call `start()` on a running task. | It is refused in the same way. | An assertion in debug builds, "while it was already running" in the log of a release build. |
| Do not delete a running task. | Its callers still wait for a signal. | The destructor logs "disposed while running!". |

`finished` is emitted after each of `succeeded`, `failed` and `aborted`. Connect to `finished` for clean-up, and to the other three for the result. All three matter: a caller which forgets `aborted` waits for ever after the user presses "Abort".

`start()` runs the work in the calling thread. A task does not get a thread of its own. Use signals and the event loop for asynchronous work, or `QtConcurrent::run` with a `QFutureWatcher` for work on the CPU or the disk. `launcher/archive/ExtractZipTask.cpp` is a small example of the second kind.

## Ownership

Tasks are held by `shared_qobject_ptr` (`launcher/QObjectPtr.h`), a `QSharedPointer` which calls `deleteLater()` instead of `delete`. `Task::Ptr` is the short name.

```cpp
auto task = makeShared<MyTask>(argument);
```

- Keep the `Ptr` in a member for as long as the task runs. When the last `Ptr` goes away, the task is deleted, running or not.
- Do not also give the task a `QObject` parent. Then both the parent and the pointer delete it.
- `makeShared` takes its arguments by value and copies them. It cannot pass a `std::unique_ptr` or a reference. Use `new` with `shared_qobject_ptr` for such a constructor.
- Do not capture a task's own `Ptr` in a lambda which is connected to that task. The connection then keeps the task alive for ever. Capture `ptr.toWeakRef()` and lock it inside the lambda, or capture the raw pointer. `launcher/modplatform/ResourceAPI.cpp` shows the first form.
- `deleteLater()` needs an event loop. In a test, objects stay alive until the loop runs.

`unique_qobject_ptr` is the counterpart with one owner. The main window uses it for tasks which run in a modal dialog.

## Write a task

```cpp
class CountFilesTask : public Task {
    Q_OBJECT
   public:
    explicit CountFilesTask(QString folder) : m_folder(std::move(folder)) {}

    int count() const { return m_count; }

   protected:
    void executeTask() override
    {
        setStatus(tr("Counting files..."));
        QDir dir(m_folder);
        if (!dir.exists()) {
            emitFailed(tr("The folder %1 does not exist.").arg(m_folder));
            return;
        }
        m_count = dir.entryList(QDir::Files).size();
        emitSucceeded();
    }

   private:
    QString m_folder;
    int m_count = 0;
};
```

- The reason you give to `emitFailed` is shown to the user. Say what failed and which file or address it was. `failReason()` returns it later.
- Report progress with `setStatus`, `setDetails` and `setProgress(current, total)`.
- Report something which is wrong but does not stop the work with `logWarning(text)`. `MainWindow::runModalTask` shows the collected `warnings()` after success.
- A task can be started again after it has ended. Set all result members at the start of `executeTask()` if that can happen. `Net::NetJob` restarts failed requests this way.
- Add the new `.h` and `.cpp` to the matching list in `launcher/CMakeLists.txt`.

## Wrap a task

A task which needs another task starts it as a child and passes the result on. Connect all three results first and start the child last, because a child may finish inside `start()`.

```cpp
void OuterTask::executeTask()
{
    m_child = makeShared<InnerTask>();
    connect(m_child.get(), &Task::succeeded, this, &OuterTask::useResult);
    connect(m_child.get(), &Task::failed, this, &OuterTask::emitFailed);
    connect(m_child.get(), &Task::aborted, this, &OuterTask::emitAborted);
    propagateFromOther(m_child.get());
    m_child->start();
}
```

`propagateFromOther()` forwards status, details, progress and step progress. It does not forward the result, the warnings, or whether the child can be aborted. You connect or override those yourself.

`launcher/minecraft/MinecraftLoadAndCheck.cpp` is a complete wrapper which is short enough to copy from. `launcher/ResourceDownloadTask.cpp` shows a task which is built from other tasks.

## Groups of tasks

| Class | Runs | Succeeds | Fails |
| --- | --- | --- | --- |
| `ConcurrentTask` | up to `max_concurrent` tasks at once, 6 by default | when all have succeeded | after all have ended, if at least one failed |
| `SequentialTask` | one after another | when all have succeeded | at the first failure; the rest does not start |
| `MultipleOptionsTask` | one after another | at the first success; the rest does not start | when all have failed |
| `Net::NetJob` | network requests, see [networking.md](networking.md) | when all have succeeded | after its own retries |

Add children with `addTask()` before `start()`. A child which is aborted from outside counts as failed. The groups start their children, so do not start a child yourself. They do it through the event loop, so there is a moment between the choice of the next child and its start. When the group is aborted in this moment, the chosen child does not start any more. Calling `abort()` on the child itself before it has started does not keep it from starting. Call `clear()` to use a `ConcurrentTask` a second time, and only when it is not running.

## Abort

A task cannot be aborted unless you say so. There are two parts.

1. Say that it is possible. Call `setAbortable(true)`, or override `canAbort()` when the answer depends on a child. `setAbortable` also enables the button in `ProgressDialog`, `setAbortButtonText` changes its label.
2. Stop the work. The default `abort()` only calls `emitAborted()`. It knows nothing about your child tasks, processes and threads, and they go on running. If the task owns such work, override `abort()`.

```cpp
bool OuterTask::abort()
{
    if (m_child && m_child->isRunning()) {
        return m_child->abort();  // emitAborted() follows through the connection
    }
    return Task::abort();
}
```

- `abort()` returns whether the abort was accepted.
- End the run only once. If the child's `aborted` signal is connected to `emitAborted`, do not call `emitAborted()` in `abort()` as well.
- Callers use `abort()`. Only the task itself calls `emitAborted()`.
- Turn the abort off with `setAbortable(false)` before a part which must not stop half way, for example before files of an instance are replaced.

## Show a task to the user

`ProgressDialog::execWithTask(task)` (`launcher/ui/dialogs/ProgressDialog.h`) starts the task from inside its event loop and blocks until the task ends. Call `setSkipButton(true, tr("Abort"))` first to get an abort button. The dialog does not show an error message. Connect `failed` yourself, or use `MainWindow::runModalTask`, which shows errors, warnings and the abort.

`ProgressWidget` (`launcher/ui/widgets/ProgressWidget.h`) shows a task inside a page.

## Common mistakes

| Symptom | Usual cause |
| --- | --- |
| The progress dialog never closes. | A path through `executeTask()` or a callback ends without `emit...`, or the child's `aborted` signal is not connected. |
| The dialog closes with an error although the work was fine. | `emitFailed()` without `return`, or two children which both end the parent. |
| A debug build stops in `Task.cpp`. | The task has ended before. Look for a second `emit...` in the call stack. |
| "disposed while running!" in the log. | The only `Ptr` was a local variable, or the owner was closed. |
| The user presses "Abort", the dialog closes and the download goes on. | `abort()` is not overridden and the child was not told. |
| The memory of a finished task is never released. | A lambda holds the task's own `Ptr`. |
| Nothing happens after `start()` in a test. | Children of a group start through the event loop. Use `QTRY_VERIFY` or a `QSignalSpy` with `wait()`. |

Tests for the task classes are in `tests/Task_test.cpp`.
