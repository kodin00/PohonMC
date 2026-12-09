// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QHash>
#include <QJsonObject>

class MinecraftInstance;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

class SharePackDialog : public QDialog {
    Q_OBJECT

   public:
    static void showForInstance(MinecraftInstance* instance, QWidget* parent);

   private:
    SharePackDialog(const QJsonObject& manifest, const QDir& modsDir, const QHash<QString, QString>& providerDeclarations, QWidget* parent);

    void updateFilter();
    void shareCode();
    void showCode();

    QJsonObject m_manifest;
    QDir m_modsDir;
    QTreeWidget* m_mods;
    QCheckBox* m_onlyRequired;
    QLineEdit* m_code;
    QPushButton* m_share;
    QLabel* m_status;
    // The manifest the current code was made from, so an unchanged pack reuses its code.
    QJsonObject m_sharedManifest;
    QString m_sharedCode;
    QDateTime m_expiresAt;
};
