#include "InstanceCreationTask.h"

#include <QDebug>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMultiHash>
#include <QSet>
#include <algorithm>
#include <filesystem>
#include <utility>

#include "FileSystem.h"
#include "InstanceTask.h"
#include "StringUtils.h"
#include "minecraft/MinecraftLoadAndCheck.h"
#include "tasks/SequentialTask.h"

namespace {

// Equal for all spellings of a path which any file system could take for the same file
QString foldedPath(const QString& path)
{
    return path.normalized(QString::NormalizationForm_C).toCaseFolded();
}

// Asks the file system, because only it knows whether it sees a difference between two spellings
bool isSameFile(const QString& existing, const QString& other)
{
    if (existing == other) {
        return true;
    }
    if (!QFile::exists(other)) {
        return false;
    }
    std::error_code err;
    const bool same = std::filesystem::equivalent(StringUtils::toStdString(existing), StringUtils::toStdString(other), err);
    // Rather keep an old file than remove a new one
    return same || err;
}

// The commit writes into files which exist already. That fails for a read-only file, and it would also change the file of
// another instance which is linked to this one.
void makeOverwritable(const QString& path)
{
    if (QFileInfo(path).isSymbolicLink() || FS::hardLinkCount(path) > 1) {
        const auto copy = path + ".unlinked";
        QFile::remove(copy);
        std::error_code err;
        if (QFile::copy(path, copy)) {
            std::filesystem::rename(StringUtils::toStdString(copy), StringUtils::toStdString(path), err);
        }
        if (QFile::exists(copy)) {
            qWarning() << "Could not separate" << path << "from the file it is linked to";
            QFile::remove(copy);
        }
    }

    const auto permissions = QFile::permissions(path);
    if (!permissions.testFlag(QFile::WriteOwner)) {
        QFile::setPermissions(path, permissions | QFile::WriteOwner | QFile::WriteUser);
    }
}

}  // namespace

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
    if (shouldOverride()) {
        // The user must not abort between the commit and the removal of the old files, since it'd put the instance in an invalid state.
        setAbortable(false);
        prepareUpdate();
    }

    emitSucceeded();
}

void InstanceCreationTask::prepareUpdate()
{
    // The installed instance has its own settings, and updateInstalledInstance() changes those which belong to the pack.
    // A commit which fails halfway must not leave the settings of the new version behind.
    QFile::remove(FS::PathCombine(m_stagingPath, "instance.cfg"));

    // Files which both versions have are replaced by the commit, so they must not be removed after it.
    QMultiHash<QString, QString> newFiles;
    QSet<QString> newFolders;
    const QDir stagingDir(m_stagingPath);
    // The commit follows links to folders too
    QDirIterator iter(m_stagingPath, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                      QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
    while (iter.hasNext()) {
        const QFileInfo info(iter.next());
        const auto relative = stagingDir.relativeFilePath(info.filePath());
        if (info.isDir()) {
            newFolders.insert(foldedPath(relative));
        } else {
            newFiles.insert(foldedPath(relative), m_installedRoot.absoluteFilePath(relative));
        }
    }

    QStringList onlyOldFiles;
    for (const auto& file : std::as_const(m_filesToRemove)) {
        const auto path = QDir::cleanPath(file);
        if (!QFile::exists(path)) {
            continue;
        }

        const auto key = foldedPath(m_installedRoot.relativeFilePath(path));
        if (newFolders.contains(key) && !QFileInfo(path).isDir()) {
            // The commit can't create the folder as long as this file is in its place
            qDebug() << "Removing" << path << "to make room for a folder";
            if (!QFile::remove(path)) {
                qCritical() << "Could not remove" << path;
            }
            continue;
        }

        const auto replacements = newFiles.values(key);
        if (std::any_of(replacements.begin(), replacements.end(), [&path](const QString& newFile) { return isSameFile(path, newFile); })) {
            makeOverwritable(path);
        } else {
            onlyOldFiles.append(path);
        }
    }
    m_filesToRemove = onlyOldFiles;
}

void InstanceCreationTask::committed()
{
    if (!shouldOverride() || !m_instance) {
        return;
    }

    setStatus(tr("Removing old conflicting files..."));
    qDebug() << "Removing old files";

    // The new files are installed by now, so a file that can't be removed is only a warning.
    QStringList notRemoved;
    for (const QString& path : std::as_const(m_filesToRemove)) {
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
    // dir is the game folder, which is directly in the instance folder
    m_installedRoot.setPath(QFileInfo(dir.absolutePath()).absolutePath());
    m_filesToRemove.append(dir.absoluteFilePath(path));
    if (checkDisabled) {
        if (path.endsWith(".disabled")) {  // remove it if it was enabled/disabled by user
            m_filesToRemove.append(dir.absoluteFilePath(path.chopped(9)));
        } else {
            m_filesToRemove.append(dir.absoluteFilePath(path + ".disabled"));
        }
    }
}
