#pragma once

#include "BaseVersion.h"
#include "InstanceTask.h"
#include "minecraft/MinecraftInstance.h"

class InstanceCreationTask : public InstanceTask {
    Q_OBJECT
   public:
    InstanceCreationTask() = default;
    virtual ~InstanceCreationTask() = default;

    bool abort() override;

    /** Finishes an update: removes the old files which the new version does not have, then calls updateInstalledInstance(). */
    void committed() override;

   protected:
    void executeTask() final override;

    /**
     * Tries to update an already existing instance.
     *
     * This can be implemented by subclasses to provide a way of updating an already existing
     * instance, according to that implementation's concept of 'identity' (i.e. instances that
     * are updates / downgrades of one another).
     *
     * If this returns true, createInstance() will not run, so you should do all update steps in here.
     * Otherwise, createInstance() is run as normal.
     */
    virtual bool updateInstance() { return false; };

    /**
     * Creates a new instance.
     *
     * Returns the instance if it was created or nullptr otherwise.
     */
    virtual std::unique_ptr<MinecraftInstance> createInstance() { return nullptr; }

    /**
     * Applies the changes an update makes to the installed instance itself, for example its new version.
     *
     * This runs when the new files are in the instance folder. Everything before it, the commit included, can still fail or
     * be aborted, and must leave the installed instance alone.
     */
    virtual void updateInstalledInstance(MinecraftInstance& /*newInstance*/) {}

    QString getError() const { return m_error_message; }

   protected:
    void setError(const QString& message) { m_error_message = message; };
    void scheduleToDelete(QWidget* parent, const QDir& dir, const QString& path, bool checkDisabled = false);

   protected:
    bool m_abort = false;

    QStringList m_filesToRemove;
    ShouldDeleteSaves m_shouldDeleteSaves = ShouldDeleteSaves::NotAsked;

   private:
    void finishCreation();
    void prepareUpdate();

   private:
    QString m_error_message;
    //! The folder of the installed instance, which the files of the staging folder will be copied to
    QDir m_installedRoot;
    std::unique_ptr<MinecraftInstance> m_instance;
    Task::Ptr m_gameFilesTask;
};
