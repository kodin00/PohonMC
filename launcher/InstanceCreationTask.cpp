#include "InstanceCreationTask.h"

#include <QDebug>
#include <QFile>

#include "InstanceTask.h"
#include "minecraft/MinecraftLoadAndCheck.h"
#include "tasks/SequentialTask.h"

bool InstanceCreationTask::abort()
{
    if (!canAbort()) {
        return false;
    }

    m_abort = true;
    if (m_gameFilesTask) {
        return m_gameFilesTask->abort();
    }

    return InstanceTask::abort();
}

void InstanceCreationTask::executeTask()
{
    setAbortable(true);

    if (updateInstance()) {
        emitSucceeded();
        return;
    }

    // When the user aborted in the update stage.
    if (m_abort) {
        // abort() has already reported it, but the dialogs of the update stage only set the flag
        if (isRunning()) {
            emitAborted();
        }
        return;
    }

    m_instance = createInstance();

    // The task was aborted, or it already reported a failure, while creating the instance. The staging folder is gone by now,
    // so nothing may be removed from the instance that was going to be updated.
    if (!isRunning()) {
        return;
    }

    if (!m_instance) {
        qWarning() << "Instance creation failed!";
        if (!m_error_message.isEmpty()) {
            qWarning() << "Reason:" << m_error_message;
            emitFailed(tr("Error while creating new instance:\n%1").arg(m_error_message));
        } else {
            emitFailed(tr("Error while creating new instance."));
        }

        return;
    }

    if (!m_abort) {
        if (!m_globalSettings->get("DownloadGameFilesDuringInstanceCreation").toBool()) {
            finishCreation();
            return;
        }
        setAbortable(true);
        setAbortButtonText(tr("Skip"));
        qDebug() << "Downloading game files";

        auto updateTasks = m_instance->createUpdateTask();
        if (updateTasks.isEmpty()) {
            finishCreation();
            return;
        }
        auto task = makeShared<SequentialTask>();
        task->addTask(makeShared<MinecraftLoadAndCheck>(m_instance.get(), Net::Mode::Online));
        for (const auto& t : updateTasks) {
            task->addTask(t);
        }
        connect(task.get(), &Task::finished, this, [this, task] {
            if (task->wasSuccessful() || m_abort) {
                finishCreation();
            } else {
                emitFailed(tr("Could not download game files: %1").arg(task->failReason()));
            }
        });
        propagateFromOther(task.get());
        setDetails(tr("Downloading game files"));

        m_gameFilesTask = task;
        m_gameFilesTask->start();
    }
}

void InstanceCreationTask::finishCreation()
{
    // If this is set, it means we're updating an instance. So, we now need to remove the
    // files scheduled to, and we'd better not let the user abort in the middle of it, since it'd
    // put the instance in an invalid state.
    // The new files are lost if the task fails after this, so a file that can't be removed is only a warning.
    if (shouldOverride()) {
        setAbortable(false);
        setStatus(tr("Removing old conflicting files..."));
        qDebug() << "Removing old files";

        QStringList notRemoved;
        for (const QString& path : m_filesToRemove) {
            if (!QFile::exists(path)) {
                continue;
            }

            qDebug() << "Removing" << path;

            if (!QFile::remove(path)) {
                qCritical() << "Could not remove" << path;
                notRemoved.append(path);
            }
        }

        if (!notRemoved.isEmpty()) {
            logWarning(tr("Some files of the old version could not be removed. Please remove them manually if the new version does not "
                          "need them:\n%1")
                           .arg(notRemoved.join('\n')));
        }

        updateInstalledInstance(*m_instance);
    }

    emitSucceeded();
}

void InstanceCreationTask::scheduleToDelete(QWidget* parent, const QDir& dir, const QString& path, bool checkDisabled)
{
    if (path.isEmpty()) {
        return;
    }
    if (path.startsWith("saves/")) {
        if (m_shouldDeleteSaves == ShouldDeleteSaves::NotAsked) {
            m_shouldDeleteSaves = askIfShouldDeleteSaves(parent);
        }
        if (m_shouldDeleteSaves == ShouldDeleteSaves::No) {
            return;
        }
    }
    qDebug() << "Scheduling" << path << "for removal";
    m_filesToRemove.append(dir.absoluteFilePath(path));
    if (checkDisabled) {
        if (path.endsWith(".disabled")) {  // remove it if it was enabled/disabled by user
            m_filesToRemove.append(dir.absoluteFilePath(path.chopped(9)));
        } else {
            m_filesToRemove.append(dir.absoluteFilePath(path + ".disabled"));
        }
    }
}
