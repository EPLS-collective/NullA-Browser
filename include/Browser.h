/*
 * Copyright (c) 2025-2026 EPLS (Electus Progressive Liberation Software)
 * SPDX-License-Identifier: LicenseRef-EPLS-1.1
 * Distributed under the EPLS (Electus Progressive Liberation Software) License.
 * See LICENSE file in the project root for full terms.
 */

#ifndef BROWSER_H
#define BROWSER_H

#include <QMainWindow>
#include <QIcon>
#include <QColor>
#include <QAction>
#include <QWebEngineProfile>
#include <QWebEngineDownloadRequest>
#include <QSettings>
#include <QMap>
#include <QTimer>
#include <QMenu>
#include <QListWidget>
#include <QStatusBar>
#include <QFileDialog>
#include "TabWidget.h"
#include "TabPage.h"
#include "SettingsDialog.h"
#include "DownloadManager.h"
#include "UpdateChecker.h"
#include "ExtensionStore.h"
#include "Render.h"
#include <QMediaPlayer>
#include <QAudioOutput>
#include <QToolBar>
#include <QHash>
#include <QWebEnginePage>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>

class AdBlock;
class ExtensionManager;
class CookieManager;

class Browser : public QMainWindow {
    Q_OBJECT
public:
    explicit Browser(const QString &initialUrl = QString());
    bool eventFilter(QObject* obj, QEvent* ev) override;
    void addNewTab();
    void openUrlInNewTab(const QString &urlStr);
    TabPage* currentTabPage();
public slots:
    void showSettings();
    void updateSuggestions(const QString& text);

signals:
    void themeChanged(int index);

protected:
    void closeEvent(QCloseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* e) override;
    void showEvent(QShowEvent* e) override;
    void moveEvent(QMoveEvent *event) override;

private slots:
    void handleDownload(QWebEngineDownloadRequest* download);
    void applyTheme(int themeIndex);
    void handleTabChange(int index);
    void handleUrlBarSubmit();
    void closeTab(int index);
    void updateFavoriteButtonVisibility();
    void checkAndUpdateFavoriteButton();
    void onUpdateAvailable(const QString &version, const QString &url, const QString &notes, const QString &downloadUrl);
    void onUpdateCheckFailed(const QString &error);
    void onUpdateDownloadStarted();
    void onUpdateDownloadProgress(qint64 received, qint64 total);
    void onUpdateDownloadFinished(const QString &filePath);
    void onUpdateDownloadFailed(const QString &error);

private:
    bool isFullscreen = false;
    void createToolbar();
    bool isSystemDarkTheme();
    QString getTerminalProgress(qint64 received, qint64 total);
    QIcon themedSvgIcon(const QString &resPath, const QColor &color, int size);
    void applyToolbarIcons(const QColor &color);

    QMap<QWebEngineDownloadRequest*, QString> activeDownloadMessages;
    bool isWaitingForCancelInput = false;
    void updateStatusBarContent();

    DownloadManager* m_downloadManager;

    TabWidget* tabWidget = nullptr;
    QLineEdit* urlBar = nullptr;
    QToolBar* toolbar = nullptr;
    QAction* m_backAction = nullptr;
    QAction* m_forwardAction = nullptr;
    QAction* m_reloadAction = nullptr;
    QAction* m_extensionsAction = nullptr;
    QAction* m_settingsAction = nullptr;
    QWebEngineProfile* profile = nullptr;
    AdBlock* adBlock = nullptr;
    ExtensionManager* extensionManager = nullptr;
    CookieManager* cookieManager = nullptr;
    QSettings* settings = nullptr;
    QListWidget* suggestionList = nullptr;
    void positionSuggestionList();
    QList<QPair<QString, QString>> bookmarks;
    bool maydayActive = false;
    QMediaPlayer* maydayPlayer = nullptr;
    QAudioOutput* maydayAudio = nullptr;

    void saveBookmarks();
    void loadBookmarks();

    QPushButton* favoriteButton = nullptr;
    void updateFavoriteButtonStyle();
    QMenu* bookmarkContextMenu = nullptr;
    void showBookmarkContextMenu(const QPoint& pos);
    void removeBookmark(const QString& url);

    RenderController* renderController = nullptr;

    QLabel* m_hoverOverlay = nullptr;
    void positionHoverOverlay(QWebEngineView* view);

    QWidget* findBar = nullptr;
    QLineEdit* findEdit = nullptr;
    QLabel* findStatus = nullptr;
    QToolButton* findPrevButton = nullptr;
    QToolButton* findNextButton = nullptr;
    QToolButton* findCloseButton = nullptr;
    int findRequestId = 0;
    void showFindBar();
    void hideFindBar();
    void runFind(bool backward = false);
    void positionFindBar();

    UpdateChecker* m_updateChecker = nullptr;
    QTimer* updateCheckTimer = nullptr;
    QToolButton* settingsButton = nullptr;
    QLabel* updateBadge = nullptr;
    void positionUpdateBadge();
    QString m_pendingUpdateDownloadUrl;
    QString m_pendingUpdateVersion;
    bool m_updateDownloadInProgress = false;
    qint64 m_updateDownloadReceived = 0;
    qint64 m_updateDownloadTotal = 0;

    QMap<QString, QString> searchEngines;
    QString currentSearchEngine;

    void setupExtensionsButton();
    QToolButton* extensionsButton = nullptr;

    void onAdBlockToggled(bool enabled);

    QString queryTabsMatching(const QString &urlPattern) const;
    bool executeExtensionScriptInTab(int tabId, const QString &extId, const QString &fileName);

    QString m_realisticUA;
};

#endif // BROWSER_H
