// SPDX-License-Identifier: GPL-3.0-only

#include "SharePackPage.h"

#include <QCheckBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTextDocument>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <utility>

#include "Application.h"
#include "BuildConfig.h"
#include "modplatform/share/SharePack.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/dialogs/ProgressDialog.h"

SharePackPage::SharePackPage(NewInstanceDialog* dialog) : m_dialog(dialog)
{
    auto* layout = new QVBoxLayout(this);
    m_code = new QPlainTextEdit(this);
    m_code->setPlaceholderText(tr("Paste a share code, like PM-XXXX-XXXX-XXXX"));
    m_code->setMaximumHeight(m_code->fontMetrics().lineSpacing() * 5);
    auto* codeLabel = new QLabel(tr("Modpack share &code"), this);
    codeLabel->setBuddy(m_code);
    layout->addWidget(codeLabel);
    layout->addWidget(m_code);

    m_preview = new QPushButton(tr("Preview Modpack"), this);
    m_preview->setAutoDefault(false);
    layout->addWidget(m_preview, 0, Qt::AlignLeft);

    m_summary = new QLabel(this);
    m_summary->setTextFormat(Qt::PlainText);
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);

    m_onlyRequired = new QCheckBox(tr("Show only server-required mods"), this);
    layout->addWidget(m_onlyRequired);

    m_mods = new QTreeWidget(this);
    m_mods->setRootIsDecorated(false);
    m_mods->setUniformRowHeights(true);
    m_mods->setHeaderLabels({ tr("Mod"), tr("Server requirement") });
    m_mods->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    layout->addWidget(m_mods, 1);

    m_installRequired = new QPushButton(tr("Install Server-Required Mods Only"), this);
    m_installRequired->setAutoDefault(false);
    layout->addWidget(m_installRequired, 0, Qt::AlignRight);

    connect(m_code, &QPlainTextEdit::textChanged, this, &SharePackPage::resetPreview);
    connect(m_preview, &QPushButton::clicked, this, &SharePackPage::preview);
    connect(m_onlyRequired, &QCheckBox::toggled, this, &SharePackPage::updateFilter);
    connect(m_installRequired, &QPushButton::clicked, this, [this] {
        if (prepareInstall(true))
            m_dialog->accept();
    });
    resetPreview();
}

void SharePackPage::openedImpl()
{
    prepareInstall(false);
}

void SharePackPage::resetPreview()
{
    m_manifest = {};
    m_mods->clear();
    m_summary->clear();
    m_onlyRequired->setChecked(false);
    m_onlyRequired->setEnabled(false);
    m_installRequired->setEnabled(false);
    m_preview->setEnabled(!m_code->document()->isEmpty());
    if (isOpened)
        prepareInstall(false);
}

void SharePackPage::preview()
{
    const auto text = m_code->toPlainText();
    if (SharePack::isLegacyCode(text)) {
        QString error;
        if (!SharePack::decode(text, &m_manifest, &error)) {
            m_summary->setText(error);
            return;
        }
    } else {
        const auto code = SharePack::normalizeShortCode(text);
        if (code.isEmpty()) {
            m_summary->setText(tr("This is not a share code. Share codes look like PM-XXXX-XXXX-XXXX."));
            return;
        }
        ShareCodeFetchTask task(code, APPLICATION->network(), BuildConfig.SHARE_CODES_BASE_URL);
        ProgressDialog progress(this);
        progress.setSkipButton(true, tr("Cancel"));
        progress.execWithTask(&task);
        if (!task.wasSuccessful()) {
            if (!task.failReason().isEmpty())
                m_summary->setText(task.failReason());
            return;
        }
        m_manifest = task.manifest();
    }

    const auto dependencies = m_manifest.value("dependencies").toObject();
    QStringList versions{ tr("Minecraft %1").arg(dependencies.value("minecraft").toString()) };
    const QList<std::pair<QString, QString>> loaders = {
        { "forge", tr("Forge") },
        { "neoforge", tr("NeoForge") },
        { "fabric-loader", tr("Fabric Loader") },
        { "quilt-loader", tr("Quilt Loader") },
    };
    for (const auto& [id, name] : loaders) {
        if (dependencies.contains(id))
            versions.append(tr("%1 %2").arg(name, dependencies.value(id).toString()));
    }

    m_mods->clear();
    bool hasRequired = false;
    bool hasManualDownloads = false;
    const auto files = m_manifest.value("files").toArray();
    for (const auto& value : files) {
        const auto file = value.toObject();
        const auto path = file.value("path").toString();
        const auto fileName = QFileInfo(path).fileName();
        const auto action = SharePack::launcherAction(file);
        const bool manualDownload = action == SharePack::LauncherAction::UploadYourself;
        auto label = file.value("name").toString(fileName);
        if (manualDownload) {
            label = tr("%1 [missing]").arg(fileName);
            hasManualDownloads = true;
        } else {
            const auto version = file.value("version").toString();
            if (!version.isEmpty())
                label = tr("%1 (%2)").arg(label, version);
            if (path.endsWith(".disabled"))
                label = tr("%1 [disabled]").arg(label);
            if (action == SharePack::LauncherAction::SkipServerOnly)
                label = tr("%1 [server only, not installed]").arg(label);
            if (SharePack::isCurseForgeDownload(file))
                label = tr("%1 [not installed on Pohon Craft server]").arg(label);
        }

        const auto requirement = file.value("pohonServerRequirement").toString();
        const bool required = requirement == "required";
        auto* item = new QTreeWidgetItem(m_mods, {
                                                     label,
                                                     required                    ? tr("Required")
                                                     : requirement == "optional" ? tr("Optional")
                                                                                 : tr("Unspecified"),
                                                 });
        item->setToolTip(0, manualDownload ? tr("%1 is missing. Ask your friend to share the file manually.").arg(fileName) : path);
        item->setData(0, Qt::UserRole, required);
        hasRequired |= required;
    }
    auto summary = versions.join(" · ");
    if (const auto server = m_manifest.value("pohonServer").toObject(); !server.isEmpty())
        summary += "\n" + tr("Server: %1 (%2). It is added to the instance’s Multiplayer server list.")
                              .arg(server.value("name").toString(), server.value("address").toString());
    if (hasManualDownloads)
        summary += "\n" + tr("Ask your friend to share the files marked Missing, then add them to this instance’s Mods folder.");
    summary +=
        "\n" + tr("Sharing to a Pohon Craft server installs Modrinth mods only. CurseForge mods must be uploaded to the server by hand.");
    m_summary->setText(summary);
    m_onlyRequired->setEnabled(!files.isEmpty());
    m_installRequired->setEnabled(hasRequired);
    updateFilter();
    prepareInstall(false);
}

void SharePackPage::updateFilter()
{
    for (int i = 0; i < m_mods->topLevelItemCount(); ++i) {
        auto* item = m_mods->topLevelItem(i);
        item->setHidden(m_onlyRequired->isChecked() && !item->data(0, Qt::UserRole).toBool());
    }
}

bool SharePackPage::prepareInstall(bool requiredOnly)
{
    if (m_manifest.isEmpty()) {
        m_dialog->setSuggestedPack();
        return false;
    }

    auto manifest = m_manifest;
    if (requiredOnly) {
        manifest = SharePack::requiredOnly(manifest);
        QString error;
        if (!SharePack::validate(manifest, &error)) {
            m_summary->setText(error);
            return false;
        }
    }
    m_dialog->setSuggestedPack(manifest.value("name").toString(), new SharePackImportTask(manifest, m_dialog));
    return true;
}
