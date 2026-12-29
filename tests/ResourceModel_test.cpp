// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PohonMC Launcher - Minecraft Launcher
 *  Copyright (C) 2026 PohonMC contributors
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <QJsonArray>
#include <QTest>

#include <modplatform/ResourceAPI.h>
#include <ui/pages/modplatform/ResourceModel.h>

namespace {

/** Stands in for a network request: it runs until the test ends it or the model aborts it. */
class PendingTask : public Task {
   public:
    PendingTask() : Task(false) {}
    bool canAbort() const override { return true; }
    bool abort() override
    {
        emitAborted();
        return true;
    }
    void fail() { emitFailed("not found"); }

   protected:
    void executeTask() override {}
};

struct Requests {
    QStringList searches;
    QStringList lookups;
    shared_qobject_ptr<PendingTask> current;
};

class FakeAPI : public ResourceAPI {
   public:
    explicit FakeAPI(Requests& requests) : m_requests(requests) {}

    Task::Ptr searchProjects(SearchArgs&& args, Callback<QList<ModPlatform::IndexedPack::Ptr>>&& callbacks) const override
    {
        m_requests.searches << args.search.value_or("");
        return start(callbacks);
    }
    Task::Ptr getProjectInfo(ProjectInfoArgs&& args, Callback<ModPlatform::IndexedPack::Ptr>&& callbacks, bool /*askRetry*/) const override
    {
        m_requests.lookups << args.pack->addonId.toString();
        return start(callbacks);
    }

    QList<SortingMethod> getSortingMethods() const override { return {}; }
    std::pair<Task::Ptr, QByteArray*> getProjects(QStringList /*addonIds*/) const override { return { nullptr, nullptr }; }
    std::optional<QString> getSearchURL(const SearchArgs& /*args*/) const override { return {}; }
    std::optional<QString> getInfoURL(const QString& /*id*/) const override { return {}; }
    std::optional<QString> getVersionsURL(const VersionSearchArgs& /*args*/) const override { return {}; }
    std::optional<QString> getDependencyURL(const DependencySearchArgs& /*args*/) const override { return {}; }
    void loadIndexedPack(ModPlatform::IndexedPack& /*pack*/, QJsonObject& /*obj*/) const override {}
    ModPlatform::IndexedVersion loadIndexedPackVersion(QJsonObject& /*obj*/, ModPlatform::ResourceType /*type*/) const override
    {
        return {};
    }
    QJsonArray documentToArray(QJsonDocument& /*doc*/) const override { return {}; }
    void loadExtraPackInfo(ModPlatform::IndexedPack& /*pack*/, QJsonObject& /*obj*/) const override {}

   private:
    template <typename T>
    Task::Ptr start(const Callback<T>& callbacks) const
    {
        auto task = makeShared<PendingTask>();
        QObject::connect(task.get(), &Task::failed, [callbacks](const QString& reason) { callbacks.on_fail(reason, 404); });
        QObject::connect(task.get(), &Task::aborted, [callbacks] { callbacks.on_abort(); });
        m_requests.current = task;
        return task;
    }

    Requests& m_requests;
};

class FakeModel : public ResourceDownload::ResourceModel {
   public:
    explicit FakeModel(Requests& requests) : ResourceModel(new FakeAPI(requests)) {}

    QString metaEntryBase() const override { return "FakeModel"; }
    ResourceAPI::SearchArgs createSearchArguments() override
    {
        ResourceAPI::SearchArgs args{};
        args.search = m_search_term;
        return args;
    }
    ResourceAPI::VersionSearchArgs createVersionsArguments(const QModelIndex& /*index*/) override { return {}; }
    ResourceAPI::ProjectInfoArgs createInfoArguments(const QModelIndex& /*index*/) override { return {}; }
};

}  // namespace

class ResourceModelTest : public QObject {
    Q_OBJECT

   private slots:
    void newSearchReplacesTheRunningOne()
    {
        Requests requests;
        FakeModel model(requests);
        model.search();
        model.setSearchTerm("sodium");
        model.refresh();

        QCOMPARE(requests.searches, QStringList({ "", "sodium" }));
        QVERIFY(requests.lookups.isEmpty());
        QVERIFY(model.hasActiveSearchJob());
    }

    void projectIdIsLookedUpWhileAnotherSearchRuns()
    {
        Requests requests;
        FakeModel model(requests);
        model.search();
        model.setSearchTerm("#AANobbMI");
        model.refresh();

        QCOMPARE(requests.lookups, QStringList({ "AANobbMI" }));
        QCOMPARE(requests.searches, QStringList({ "" }));
        QVERIFY(model.hasActiveSearchJob());
    }

    void unknownProjectIdFallsBackToTextSearch()
    {
        Requests requests;
        FakeModel model(requests);
        model.setSearchTerm("#unknown");
        model.refresh();
        QCOMPARE(requests.lookups, QStringList({ "unknown" }));
        QVERIFY(requests.searches.isEmpty());

        const auto lookup = requests.current;
        lookup->fail();
        QCOMPARE(requests.lookups, QStringList({ "unknown" }));
        QCOMPARE(requests.searches, QStringList({ "#unknown" }));
    }
};

QTEST_GUILESS_MAIN(ResourceModelTest)

#include "ResourceModel_test.moc"
