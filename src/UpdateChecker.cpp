/*
 * Copyright (c) 2025-2026 EPLS (Electus Progressive Liberation Software)
 * SPDX-License-Identifier: LicenseRef-EPLS-1.1
 * Distributed under the EPLS (Electus Progressive Liberation Software) License.
 * See LICENSE file in the project root for full terms.
 */

#include "../include/UpdateChecker.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVersionNumber>
#include <QUrl>
#include <QJsonArray>
#include <QFile>
#include <QDir>
#include <QStandardPaths>
#include <QCoreApplication>
#include <QTextStream>
#include <QProcess>
#include <QFileInfo>

#ifndef APP_VERSION
#define APP_VERSION "0.0.0-dev"
#endif

namespace {
    constexpr const char* kReleasesUrl =
    "https://api.github.com/repos/EPLS-collective/NullA-Browser/releases?per_page=100";

    QString privateUpdateDir() {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                            + QStringLiteral("/update");
        QDir().mkpath(dir);
        QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        return dir;
    }
}

UpdateChecker::UpdateChecker(QObject* parent)
: QObject(parent), m_manager(new QNetworkAccessManager(this)) {
    connect(m_manager, &QNetworkAccessManager::finished, this, &UpdateChecker::onReplyFinished);
}

QString UpdateChecker::currentVersion() const {
    return QString::fromUtf8(APP_VERSION);
}

QString UpdateChecker::normalizeVersion(QString v) {
    if (v.startsWith('v', Qt::CaseInsensitive)) v.remove(0, 1);
    return v.trimmed();
}

int UpdateChecker::compareVersions(const QString &a, const QString &b) {
    const QVersionNumber va = QVersionNumber::fromString(normalizeVersion(a));
    const QVersionNumber vb = QVersionNumber::fromString(normalizeVersion(b));
    return QVersionNumber::compare(va, vb);
}

void UpdateChecker::checkForUpdates() {
    QNetworkRequest request((QUrl(QString::fromUtf8(kReleasesUrl))));
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QString("NullA-Browser/%1").arg(currentVersion()));
    request.setRawHeader("Accept", "application/vnd.github+json");
    m_manager->get(request);
}

void UpdateChecker::onReplyFinished(QNetworkReply* reply) {
    if (reply == m_downloadReply) return;

    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        emit checkFailed(reply->errorString());
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
    if (!doc.isArray()) {
        emit checkFailed(QStringLiteral("Invalid response from update server"));
        return;
    }

    QJsonObject release;
    QString releaseTag;
    for (const QJsonValue &value : doc.array()) {
        const QJsonObject candidate = value.toObject();
        if (candidate.value("draft").toBool() || candidate.value("prerelease").toBool()) continue;
        if (candidate.value("target_commitish").toString().compare("main", Qt::CaseInsensitive) != 0) continue;

        const QString tag = candidate.value("tag_name").toString();
        if (tag.isEmpty()) continue;

        if (releaseTag.isEmpty() || compareVersions(tag, releaseTag) > 0) {
            release = candidate;
            releaseTag = tag;
        }
    }

    if (releaseTag.isEmpty()) {
        emit checkFailed(QStringLiteral("No release information found for the main branch"));
        return;
    }

    const QString releaseUrl = release.value("html_url").toString();
    const QString notes = release.value("body").toString();

    QString downloadUrl;
    const QJsonArray assets = release.value("assets").toArray();
    for (const QJsonValue &v : assets) {
        const QString name = v.toObject().value("name").toString();
        #if defined(Q_OS_WIN)
        if (name.endsWith(".zip", Qt::CaseInsensitive)) {
        #else
        if (name.endsWith(".tar.gz", Qt::CaseInsensitive)) {
        #endif
            downloadUrl = v.toObject().value("browser_download_url").toString();
            break;
        }
    }
    if (compareVersions(releaseTag, currentVersion()) > 0) {
        emit updateAvailable(normalizeVersion(releaseTag), releaseUrl, notes, downloadUrl);
    } else {
        emit upToDate();
    }
}

void UpdateChecker::downloadUpdate(const QString &downloadUrl) {
    if (downloadUrl.isEmpty()) {
        emit downloadFailed(QStringLiteral("No downloadable installation file was found."));
        return;
    }
    if (m_downloadReply) return;

    QNetworkRequest request((QUrl(downloadUrl)));
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QString("NullA-Browser/%1").arg(currentVersion()));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);

    m_downloadReply = m_manager->get(request);
    emit downloadStarted();
    connect(m_downloadReply, &QNetworkReply::downloadProgress,
            this, &UpdateChecker::downloadProgress);

    connect(m_downloadReply, &QNetworkReply::finished, this, [this, downloadUrl]() {
        QNetworkReply* reply = m_downloadReply;
        m_downloadReply = nullptr;

        if (reply->error() != QNetworkReply::NoError) {
            emit downloadFailed(reply->errorString());
            reply->deleteLater();
            return;
        }

        const QString fileName = QFileInfo(QUrl(downloadUrl).fileName()).fileName();
        const QString dirPath = privateUpdateDir();
        const QString filePath = QDir(dirPath).filePath(fileName);

        QFile file(filePath);
        if (!file.open(QIODevice::WriteOnly)) {
            emit downloadFailed(QStringLiteral("The update file could not be saved."));
            reply->deleteLater();
            return;
        }
        file.write(reply->readAll());
        file.close();
        reply->deleteLater();
        emit downloadFinished(filePath);
    });
}

void UpdateChecker::installUpdate(const QString &archivePath) {
    const QString rawAppExe = QCoreApplication::applicationFilePath();
    const QString canonicalAppExe = QFileInfo(rawAppExe).canonicalFilePath();
    const QString appExe = canonicalAppExe.isEmpty() ? rawAppExe : canonicalAppExe;
    const QString appDir = QFileInfo(appExe).absolutePath();
    const QString appExeName = QFileInfo(appExe).fileName();
    const QString tempBase = privateUpdateDir();
    const QString extractDir = QDir(tempBase).filePath("nulla_update_extracted");

    QDir(extractDir).removeRecursively();

    #if defined(Q_OS_WIN)
    const QString scriptPath = QDir(tempBase).filePath("nulla_update.bat");
    QFile script(scriptPath);
    if (!script.open(QIODevice::WriteOnly | QIODevice::Text)) {
        emit downloadFailed(QStringLiteral("Update script could not be created."));
        return;
    }
    QTextStream out(&script);
    out << "@echo off\r\n";
    out << "setlocal EnableDelayedExpansion\r\n";
    out << "net session >nul 2>&1\r\n";
    out << "if not \"!errorlevel!\"==\"0\" (\r\n";
    out << "    if /I not \"%~1\"==\"-elevated\" (\r\n";
    out << "        powershell -NoProfile -WindowStyle Hidden -Command \"Start-Process -FilePath '%~f0' -Verb RunAs -ArgumentList '-elevated'\"\r\n";
    out << "        if not errorlevel 1 exit /b 0\r\n";
    out << "    )\r\n";
    out << "    start \"\" \"" << QDir::toNativeSeparators(appExe) << "\"\r\n";
    out << "    del \"%~f0\"\r\n";
    out << "    exit /b 1\r\n";
    out << ")\r\n";
    out << "set /a _tries=0\r\n";
    out << ":waitloop\r\n";
    out << "tasklist /FI \"IMAGENAME eq " << appExeName << "\" 2>nul | find /I \"" << appExeName << "\" >nul\r\n";
    out << "if not errorlevel 1 (\r\n";
    out << "    set /a _tries+=1\r\n";
    out << "    if !_tries! GEQ 20 goto afterwait\r\n";
    out << "    timeout /t 1 /nobreak >nul\r\n";
    out << "    goto waitloop\r\n";
    out << ")\r\n";
    out << ":afterwait\r\n";
    out << "mkdir \"" << QDir::toNativeSeparators(extractDir) << "\" 2>nul\r\n";
    out << "tar -xf \"" << QDir::toNativeSeparators(archivePath) << "\" -C \"" << QDir::toNativeSeparators(extractDir) << "\"\r\n";
    out << "robocopy \"" << QDir::toNativeSeparators(extractDir) << "\\NullA\" \"" << QDir::toNativeSeparators(appDir) << "\" /E /IS /IT /R:5 /W:1 >nul\r\n";
    out << "if errorlevel 8 (\r\n";
    out << "    explorer.exe \"" << QDir::toNativeSeparators(appExe) << "\"\r\n";
    out << "    del \"%~f0\"\r\n";
    out << "    exit /b 1\r\n";
    out << ")\r\n";
    out << "explorer.exe \"" << QDir::toNativeSeparators(appExe) << "\"\r\n";
    out << "rmdir /s /q \"" << QDir::toNativeSeparators(extractDir) << "\"\r\n";
    out << "del \"%~f0\"\r\n";
    script.close();

    QProcess::startDetached("cmd.exe", {"/c", scriptPath});
    #else
    const QString scriptPath = QDir(tempBase).filePath("nulla_update.sh");
    const QString logPath = QDir(tempBase).filePath("nulla_update.log");
    QFile script(scriptPath);
    if (!script.open(QIODevice::WriteOnly | QIODevice::Text)) {
        emit downloadFailed(QStringLiteral("Update script could not be created."));
        return;
    }
    QTextStream out(&script);
    out << "#!/bin/sh\n";
    out << "exec >\"" << logPath << "\" 2>&1\n";
    out << "set -x\n";
    out << "i=0; while kill -0 " << QCoreApplication::applicationPid()
        << " 2>/dev/null && [ $i -lt 40 ]; do sleep 0.5; i=$((i+1)); done\n";
    out << "rm -rf \"" << extractDir << "\"; mkdir -p \"" << extractDir << "\"\n";
    out << "start_app() { setsid \"" << appExe << "\" >/dev/null 2>&1 & }\n";
    out << "tar -xzf \"" << archivePath << "\" -C \"" << extractDir << "\" || { echo TAR_FAILED; start_app; exit 1; }\n";
    out << "[ -x \"" << extractDir << "/NullA/NullA\" ] || { echo NO_BINARY_IN_ARCHIVE; start_app; exit 1; }\n";
    out << "cp -rf --remove-destination \"" << extractDir << "/NullA/.\" \"" << appDir << "/\" || { echo CP_FAILED; start_app; exit 1; }\n";
    out << "chmod +x \"" << appExe << "\"\n";
    out << "rm -rf \"" << extractDir << "\" \"" << archivePath << "\"\n";
    out << "start_app\n";
    out << "rm -- \"$0\"\n";
    script.close();
    script.setPermissions(script.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);

    QProcess::startDetached("setsid", {"/bin/sh", scriptPath});
    #endif

    QCoreApplication::quit();
}


