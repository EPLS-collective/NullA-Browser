/*
 * Copyright (c) 2025-2026 EPLS (Electus Progressive Liberation Software)
 * SPDX-License-Identifier: LicenseRef-EPLS-1.1
 * Distributed under the EPLS (Electus Progressive Liberation Software) License.
 * See LICENSE file in the project root for full terms.
 */

#include "../include/Browser.h"
#include "../include/AdBlock.h"
#include "../include/ExtensionManager.h"
#include "../include/CookieManager.h"
#include "../include/Interceptor.h"
#include "../include/Localization.h"
#include "../include/DownloadManager.h"
#include "../include/Render.h"
#include "../include/ExtensionStore.h"
#include "../include/ExtensionBridge.h"
#include "../include/UpdateChecker.h"
#include <QWebEngineFullScreenRequest>
#include <QWebEngineSettings>
#include <QWebEnginePermission>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QWebEngineProfile>
#include <QWebEngineClientHints>
#include <QWebEnginePage>
#include <QWebEngineFindTextResult>
#include <QCheckBox>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QAction>
#include <QDebug>
#include <QApplication>
#include <QStyleFactory>
#include <QToolBar>
#include <QStandardPaths>
#include <QToolButton>
#include <QFontDatabase>
#include <QShortcut>
#include <QJsonArray>
#include <QMediaPlayer>
#include <QAudioOutput>
#include <QDir>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QHostAddress>
#include <QAbstractSocket>
#include <QRegularExpression>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QIcon>
#include <QColor>
#include <QFile>
#include <cmath>
#ifdef Q_OS_WIN
#include <windows.h>
#include <dwmapi.h>
#pragma comment(lib, "dwmapi.lib")
#endif

namespace {
    QRegularExpression matchPatternToRegex(const QString &pattern) {
        QString escaped = QRegularExpression::escape(pattern);
        escaped.replace(QStringLiteral("\\*"), QStringLiteral(".*"));
        return QRegularExpression(QRegularExpression::anchoredPattern(escaped),
                                  QRegularExpression::CaseInsensitiveOption);
    }

    QIcon makeStarIcon(const QColor &color) {
        const double pi = 3.14159265358979323846;
        const int size = 64;
        const double cx = size / 2.0, cy = size / 2.0;
        const double outer = size * 0.3417, inner = size * 0.1437;

        QPainterPath path;
        for (int i = 0; i < 5; ++i) {
            double a = -pi / 2 + i * 2 * pi / 5;
            double b = a + pi / 5;
            QPointF outerPt(cx + outer * std::cos(a), cy + outer * std::sin(a));
            QPointF innerPt(cx + inner * std::cos(b), cy + inner * std::sin(b));
            if (i == 0) path.moveTo(outerPt);
            else path.lineTo(outerPt);
            path.lineTo(innerPt);
        }
        path.closeSubpath();

        QPixmap pm(size, size);
        pm.setDevicePixelRatio(1.0);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPath(path);
        p.end();

        return QIcon(pm);
    }

    enum class FindGlyph { Previous, Next, Close };

    QIcon makeFindIcon(FindGlyph glyph, const QColor &color) {
        const int size = 16;
        const int pad = 4;
        const int mid = size / 2;

        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

        if (glyph == FindGlyph::Close) {
            p.drawLine(pad, pad, size - pad, size - pad);
            p.drawLine(size - pad, pad, pad, size - pad);
        } else {
            const int tipY = (glyph == FindGlyph::Previous) ? (pad + 1) : (size - pad - 1);
            const int baseY = (glyph == FindGlyph::Previous) ? (size - pad - 1) : (pad + 1);
            p.drawLine(pad, baseY, mid, tipY);
            p.drawLine(mid, tipY, size - pad, baseY);
        }

        p.end();
        return QIcon(pm);
    }

    QString formatProgressBar(qint64 received, qint64 total) {
        constexpr int width = 10;
        if (total <= 0) return QStringLiteral("[----------] ---");

        const double progress = qBound(0.0, static_cast<double>(received) / total, 1.0);
        const int filled = static_cast<int>(progress * width);

        QString bar = "[";
        for (int i = 0; i < width; ++i) {
            bar += (i < filled) ? '#' : '-';
        }
        return bar + QString("] %1%").arg(static_cast<int>(progress * 100), 3);
    }
}

Browser::Browser(const QString &initialUrl) {

    // Main window configuration
    setWindowTitle("NullA Browser");
    setWindowIcon(QIcon(":/icons/nulla_icon.png"));
    resize(854, 480);

    settings = new QSettings("NullA", "Browser", this);

    // Profile and storage isolation
    profile = new QWebEngineProfile("NullA", this);
    profile->setPersistentCookiesPolicy(QWebEngineProfile::NoPersistentCookies);
    // Qt generates matching Sec-CH-UA headers and navigator.userAgentData. The low-entropy
    // hints (brand, mobile, platform) are always sent like in real Chrome, the
    // high-entropy ones (versions, model, arch...) are not sent at all.
    profile->clientHints()->setAllClientHintsEnabled(false);
    profile->clientHints()->setPlatform(QStringLiteral("Linux"));
    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/Data";
    QDir().mkpath(dataPath);
    profile->setPersistentStoragePath(dataPath);
    profile->setCachePath(dataPath + "/Cache");
    profile->setHttpCacheMaximumSize(100 * 1024 * 1024); // Cap cache at 100MB

    QString savedLang = settings->value("language", "en").toString();
    Localization::loadLanguage(savedLang.toStdString());

    cookieManager = new CookieManager(profile, this);

    const QString engineUA = profile->httpUserAgent();

    // Take QtWebEngine's UA verbatim, strip only the QtWebEngine/ token
    QString ua = engineUA;
    ua.remove(QRegularExpression(QStringLiteral("\\s*Qt(?:WebEngine)?/\\S+")));
    // lets pin the platform comment to Linux whatever the host is
    {
        const QRegularExpression osComment(QStringLiteral("\\([^)]*\\)"));
        const QRegularExpressionMatch m = osComment.match(ua);
        if (m.hasMatch()) {
            ua.replace(m.capturedStart(), m.capturedLength(),
                       QStringLiteral("(X11; Linux x86_64)"));
        }
    }

    m_realisticUA = ua;
    profile->setHttpUserAgent(m_realisticUA);

    // Extract Chrome major.minor from the global UA so we never hardcode 140
    int chromeAt = m_realisticUA.indexOf(QStringLiteral("Chrome/"));
    QString chromeVer;
    if (chromeAt >= 0) {
        chromeVer = m_realisticUA.mid(chromeAt + 7).section(QLatin1Char(' '), 0, 0);
    } else {
        chromeAt = engineUA.indexOf(QStringLiteral("Chrome/"));
        chromeVer = (chromeAt >= 0)
            ? engineUA.mid(chromeAt + 7).section(QLatin1Char(' '), 0, 0)
            : QStringLiteral("140.0.0.0");
    }
    // If we only got major, pad
    if (chromeVer.count(QLatin1Char('.')) < 2)
        chromeVer = chromeVer.section(QLatin1Char('.'), 0, 0) + QStringLiteral(".0.0.0");

    // Google header UA: minimal, but use the engine's Chrome version
    const QString googleUA = QStringLiteral("Chrome/") + chromeVer;
    Interceptor::setUserAgentOverride(QStringLiteral("accounts.google.com"), googleUA);

    #ifdef DEBUG_MODE
    qDebug() << "NullA UA:" << m_realisticUA << "| Google UA:" << googleUA;
    #endif

    {
        QFile antiFingerprint(":/scripts/antiFingerprint.js");
        if (antiFingerprint.open(QIODevice::ReadOnly)) {
            QString scriptCode = QString::fromUtf8(antiFingerprint.readAll());

            for (const auto &oldScript : profile->scripts()->find("antiFingerprint"))
                profile->scripts()->remove(oldScript);

            // Injecting anti-fingerprinting script at document creation

            QWebEngineScript antiFP;
            antiFP.setName("antiFingerprint");
            antiFP.setInjectionPoint(QWebEngineScript::DocumentCreation);
            antiFP.setRunsOnSubFrames(true);
            antiFP.setWorldId(QWebEngineScript::MainWorld);
            antiFP.setSourceCode(scriptCode);

            profile->scripts()->insert(antiFP);
        }
    }

    // The aim here is to try and reduce font fingerprinting; I don't think it's working, but let it stay here anyway
    QFontDatabase::removeAllApplicationFonts();

    // Strict WebEngine security hardening
    profile->settings()->setAttribute(QWebEngineSettings::Accelerated2dCanvasEnabled, true); // Draw 2D canvas on the CPU so GPU differences do not show up
    profile->settings()->setAttribute(QWebEngineSettings::WebRTCPublicInterfacesOnly, true); // Prevent local IP leaks
    profile->settings()->setAttribute(QWebEngineSettings::FullScreenSupportEnabled, true);
    profile->settings()->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, false); // Block pop-ups
    profile->settings()->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, true);
    profile->settings()->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
    profile->settings()->setAttribute(QWebEngineSettings::ErrorPageEnabled, true);
    profile->settings()->setAttribute(QWebEngineSettings::PluginsEnabled, false); // Disable PDF/Flash plugins
    profile->settings()->setAttribute(QWebEngineSettings::ScreenCaptureEnabled, true);
    profile->settings()->setAttribute(QWebEngineSettings::AutoLoadImages, true);
    profile->settings()->setAttribute(QWebEngineSettings::HyperlinkAuditingEnabled, false); // Disable <a ping> tracking
    profile->settings()->setAttribute(QWebEngineSettings::ScrollAnimatorEnabled, false);
    profile->settings()->setAttribute(QWebEngineSettings::XSSAuditingEnabled, true);
    profile->settings()->setAttribute(QWebEngineSettings::WebAttribute::LocalContentCanAccessRemoteUrls, false);
    profile->settings()->setAttribute(QWebEngineSettings::FocusOnNavigationEnabled, false);
    profile->settings()->setAttribute(QWebEngineSettings::AllowRunningInsecureContent, false);

    const int cacheMode = settings->value("cacheMode", 1).toInt();
    switch (cacheMode) {
        case 0:
            profile->setHttpCacheType(QWebEngineProfile::NoCache);
            break;
        case 1:
            profile->setHttpCacheType(QWebEngineProfile::DiskHttpCache);
            break;
        case 2:
            profile->setHttpCacheType(QWebEngineProfile::MemoryHttpCache);
            profile->setHttpCacheMaximumSize(100 * 1024 * 1024);
            break;
    }

    profile->settings()->setAttribute(QWebEngineSettings::WebGLEnabled,
                                      settings->value("enableWebGL", true).toBool());
    profile->settings()->setAttribute(QWebEngineSettings::JavascriptEnabled,
                                      settings->value("enableJS", true).toBool());

    m_downloadManager = DownloadManager::instance();

    connect(profile, &QWebEngineProfile::downloadRequested, this, &Browser::handleDownload);

    QNetworkAccessManager* manager = new QNetworkAccessManager(this);

    // Ad-Blocker initialization and filter list fetching
    adBlock = new AdBlock(profile, this);
    adBlock->setEnabled(settings->value("adBlockEnabled", true).toBool());
    adBlock->fetchFilterLists(manager);
    adBlock->fetchPublicSuffixData(manager);

    connect(adBlock, &AdBlock::genericCosmeticChanged, this, [this](const QString &engineSource) {
        // Re-run the profile-wide generic script on already-open tabs; new
        // pages pick it up from the script collection anyway.
        if (!tabWidget) return;
        for (int i = 0; i < tabWidget->count(); ++i) {
            TabPage* p = qobject_cast<TabPage*>(tabWidget->widget(i));
            if (p && p->webView() && p->webView()->page())
                p->webView()->page()->runJavaScript(engineSource);
        }
    });

    // Layout and UI construction
    QWidget* central = new QWidget();
    central->setContentsMargins(0, 0, 0, 0); // Remove margins from window
    QVBoxLayout* mainLayout = new QVBoxLayout(central);
    mainLayout->setContentsMargins(0, 0, 0, 0); // Same here
    mainLayout->setSpacing(0);
    setCentralWidget(central);

    tabWidget = new TabWidget();
    TabBar* bar = qobject_cast<TabBar*>(tabWidget->tabBar());

    createToolbar();
    cookieManager->loadCookies();
    loadBookmarks();

    {
        QFile qwcFile(":/qtwebchannel/qwebchannel.js");
        if (qwcFile.open(QIODevice::ReadOnly)) {
            QWebEngineScript qwcScript;
            qwcScript.setSourceCode(QString::fromUtf8(qwcFile.readAll()));
            qwcScript.setName("nulla_qwebchannel_lib");
            qwcScript.setInjectionPoint(QWebEngineScript::DocumentCreation);
            qwcScript.setWorldId(QWebEngineScript::ApplicationWorld);
            qwcScript.setRunsOnSubFrames(true);
            profile->scripts()->insert(qwcScript);
            qwcFile.close();
        } else {
            #ifdef DEBUG_MODE
            qDebug() << "Could not load qwebchannel.js resource; chrome.* polyfill for extensions will not work.";
            #endif
        }
    }

    ExtensionBridge::instance()->setTabQueryHandler([this](const QString &pattern) {
        return this->queryTabsMatching(pattern);
    });
    ExtensionBridge::instance()->setScriptExecHandler([this](int tabId, const QString &extId, const QString &fileName) {
        return this->executeExtensionScriptInTab(tabId, extId, fileName);
    });

    extensionManager = new ExtensionManager(profile, settings, this);
    extensionManager->loadExtensions();

    m_updateChecker = new UpdateChecker(this);
    connect(m_updateChecker, &UpdateChecker::updateAvailable, this, &Browser::onUpdateAvailable);
    connect(m_updateChecker, &UpdateChecker::checkFailed, this, &Browser::onUpdateCheckFailed);
    connect(m_updateChecker, &UpdateChecker::downloadStarted, this, &Browser::onUpdateDownloadStarted);
    connect(m_updateChecker, &UpdateChecker::downloadProgress, this, &Browser::onUpdateDownloadProgress);
    connect(m_updateChecker, &UpdateChecker::downloadFinished, this, &Browser::onUpdateDownloadFinished);
    connect(m_updateChecker, &UpdateChecker::downloadFailed, this, &Browser::onUpdateDownloadFailed);

    m_updateChecker->checkForUpdates();

    updateCheckTimer = new QTimer(this);
    connect(updateCheckTimer, &QTimer::timeout, m_updateChecker, &UpdateChecker::checkForUpdates);
    updateCheckTimer->start(6 * 60 * 60 * 1000); // 6H

    bookmarkContextMenu = new QMenu(this);
    QAction* deleteAction = bookmarkContextMenu->addAction(Localization::qget("bookmark_del"));
    connect(deleteAction, &QAction::triggered, this, [this]() {
        QListWidgetItem* currentItem = suggestionList->currentItem();
        if (currentItem) {
            QString url = currentItem->data(Qt::UserRole).toString();
            removeBookmark(url);
        }
    });

    mainLayout->addWidget(toolbar);
    mainLayout->addWidget(tabWidget);

    renderController = new RenderController(this);

    connect(renderController, &RenderController::frameReady, this, [this]() {
        if (auto* page = currentTabPage()) {
            page->webView()->update();
        }
    });

    connect(tabWidget, &QTabWidget::currentChanged, this, &Browser::handleTabChange);

    connect(tabWidget, &TabWidget::tabCloseRequested, this, &Browser::closeTab);

    if (bar) {
        if (tabWidget) {
            TabBar* bar = tabWidget->getTabBar();
            if (bar && bar->plusButton) {
                connect(bar->plusButton, &QPushButton::clicked, this, [this](){
                    addNewTab();
                });
            }
        }

        connect(bar, &TabBar::reloadTabRequested, this, [this](int index) {
            if (TabPage* page = qobject_cast<TabPage*>(tabWidget->widget(index))) {
                page->webView()->reload();
            }
        });

        connect(bar, &TabBar::muteTabRequested, this, [this](int index, bool shouldMute) {
            if (TabPage* page = qobject_cast<TabPage*>(tabWidget->widget(index))) {
                page->webView()->page()->setAudioMuted(shouldMute);
            }
        });
    }

    // Search engine and initial state setup
    searchEngines["DuckDuckGo"] = "https://duckduckgo.com/?q=%1";
    QStringList engines = settings->value("customSearchEngines").toStringList();

    for(const QString &engine : engines) {
        QStringList parts = engine.split("|");
        if(parts.size() == 2) {
            QString name = parts[0];
            QString url = parts[1];
            url.replace("%s", "%1");
            searchEngines[name] = url;
        }
    }

    currentSearchEngine = settings->value("searchEngine", "DuckDuckGo").toString();

    if (initialUrl.isEmpty()) {
        addNewTab();
    } else {
        addNewTab();
        if (auto* p = currentTabPage()) {
            p->webView()->load(QUrl::fromUserInput(initialUrl));
            p->setCurrentIndex(1); // Switch to web content from StartPage
            urlBar->setText(initialUrl);
        }
    }

    suggestionList = new QListWidget(this);
    suggestionList->setAttribute(Qt::WA_ShowWithoutActivating);
    suggestionList->setContextMenuPolicy(Qt::CustomContextMenu);
    suggestionList->setFocusPolicy(Qt::NoFocus);
    suggestionList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    suggestionList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    suggestionList->hide();

    connect(suggestionList, &QListWidget::customContextMenuRequested, this, &Browser::showBookmarkContextMenu);;

    connect(urlBar, &QLineEdit::textChanged, this, &Browser::updateSuggestions);

    connect(suggestionList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item){
        QString url = item->data(Qt::UserRole).toString();
        urlBar->setText(url);
        handleUrlBarSubmit();
        suggestionList->hide();
    });

    bool systemIsDark = isSystemDarkTheme();
    int initialTheme = systemIsDark ? 1 : 0;

    if (!settings->contains("theme")) {
        settings->setValue("theme", initialTheme);
    }

    int savedTheme = settings->value("theme", initialTheme).toInt();

    // Overlay for link hover URLs; no layout shift on show/hide
    m_hoverOverlay = new QLabel(this);
    m_hoverOverlay->setFont(QFont("Courier New", 9));
    m_hoverOverlay->setWordWrap(false);
    m_hoverOverlay->setTextInteractionFlags(Qt::NoTextInteraction);
    m_hoverOverlay->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_hoverOverlay->hide();

    findBar = new QWidget(this);
    findBar->setObjectName("findBar");

    QHBoxLayout* findLayout = new QHBoxLayout(findBar);
    findLayout->setContentsMargins(6, 4, 6, 4);
    findLayout->setSpacing(4);

    findEdit = new QLineEdit(findBar);
    findEdit->setObjectName("findEdit");
    findEdit->setPlaceholderText(QString(Localization::qget("search")));
    findEdit->setClearButtonEnabled(true);
    findLayout->addWidget(findEdit, 1);

    findStatus = new QLabel(findBar);
    findStatus->setObjectName("findStatus");
    findStatus->setMinimumWidth(52);
    findStatus->setAlignment(Qt::AlignCenter);
    findStatus->setText("0/0");
    findLayout->addWidget(findStatus);

    findPrevButton = new QToolButton(findBar);
    findPrevButton->setObjectName("findPrev");
    findPrevButton->setToolTip("Previous match");
    findLayout->addWidget(findPrevButton);

    findNextButton = new QToolButton(findBar);
    findNextButton->setObjectName("findNext");
    findNextButton->setToolTip("Next match");
    findLayout->addWidget(findNextButton);

    findCloseButton = new QToolButton(findBar);
    findCloseButton->setObjectName("findClose");
    findCloseButton->setToolTip("Close");
    findLayout->addWidget(findCloseButton);

    connect(findEdit, &QLineEdit::textChanged, this, [this]() { runFind(); });
    connect(findPrevButton, &QToolButton::clicked, this, [this]() { runFind(true); });
    connect(findNextButton, &QToolButton::clicked, this, [this]() { runFind(false); });
    connect(findCloseButton, &QToolButton::clicked, this, [this]() { hideFindBar(); });

    findBar->hide();

    applyTheme(savedTheme);

    // Keyboard shortcuts
    QShortcut* fullscreenKey = new QShortcut(QKeySequence("F11"), this);
    connect(fullscreenKey, &QShortcut::activated, this, [this]() {
        if (this->isFullScreen()) {
            isFullscreen = false;

            toolbar->show();
            tabWidget->tabBar()->show();
            if (TabBar* bar = qobject_cast<TabBar*>(tabWidget->tabBar())) bar->plusButton->show();

            this->showNormal();
        } else {
            isFullscreen = true;

            toolbar->hide();
            tabWidget->tabBar()->hide();
            if (TabBar* bar = qobject_cast<TabBar*>(tabWidget->tabBar())) bar->plusButton->hide();

            this->showFullScreen();
        }
    });

    // Find in page, Enter steps forward and Shift+Enter walks back
    QShortcut* findKey = new QShortcut(QKeySequence("Ctrl+F"), this);
    connect(findKey, &QShortcut::activated, this, [this]() { showFindBar(); });

    // Download cancellation logic
    QShortcut* cancelKey = new QShortcut(QKeySequence("Ctrl+Shift+X"), this);
    connect(cancelKey, &QShortcut::activated, this, [this]() {
        if (m_downloadManager->activeCount() <= 0) return;

        if (m_downloadManager->activeCount() == 1) {
            m_downloadManager->cancelDownload(0);
        } else {
            isWaitingForCancelInput = true;
            statusBar()->showMessage(QString(Localization::qget("stadus_cncl")).arg(m_downloadManager->activeCount()));
        }
    });

    // Number keys for multi-download selection
    for (int i = 1; i <= 9; ++i) {
        QShortcut* numKey = new QShortcut(QKeySequence(QString::number(i)), this);
        connect(numKey, &QShortcut::activated, this, [this, i]() {
            if (isWaitingForCancelInput) {
                int index = i - 1;
                if (index < m_downloadManager->activeCount()) {
                    m_downloadManager->cancelDownload(index);
                }
                isWaitingForCancelInput = false;
                QTimer::singleShot(100, this, [this]() { updateStatusBarContent(); });
            }
        });
    }

    // May Day event
    maydayPlayer = new QMediaPlayer(this);
    maydayAudio = new QAudioOutput(this);

    maydayPlayer->setAudioOutput(maydayAudio);
    maydayAudio->setVolume(0.50);

    QTimer::singleShot(0, this, [this]() {

        QDate now = QDate::currentDate();

        int lastPlayedYear = settings->value("mayday/lastPlayedYear", 0).toInt();

        if (now.month() == 5 && now.day() == 1 && lastPlayedYear != now.year()) {

            settings->setValue("mayday/lastPlayedYear", now.year());
            maydayActive = true;
            // setSource() is deferred to here (instead of at startup) so FFmpeg's
            // format-probe log only fires on the one day a year this actually plays.
            maydayPlayer->setSource(QUrl("qrc:/mayday/a_las_barricadas.ogg"));
            maydayPlayer->play();
            QMessageBox::information(this, Localization::qget("mayday_title"), Localization::qget("mayday_desc"));
        }
    });

    connect(maydayPlayer, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {

        if (status == QMediaPlayer::EndOfMedia) {
            maydayActive = false;
        }
    });

    qApp->installEventFilter(this);

}

void Browser::handleDownload(QWebEngineDownloadRequest* download) {
    QString path = QFileDialog::getSaveFileName(this, "Save File", download->downloadFileName());
    if (path.isEmpty()) {
        download->cancel();
        return;
    }

    download->setDownloadDirectory(QFileInfo(path).path());
    download->setDownloadFileName(QFileInfo(path).fileName());
    download->accept();

    Download* d = new Download(download, this);
    m_downloadManager->addDownload(d);

    statusBar()->setFont(QFont("Courier New", 9));
    statusBar()->show();

    connect(d, &Download::progressChanged, this, [this]() {
        if (!isWaitingForCancelInput) {
            updateStatusBarContent();
        }
    });

    connect(d, &Download::stateChanged, this, [this]() {
        updateStatusBarContent();
    });

    connect(d, &Download::finished, this, [this]() {
        QTimer::singleShot(3000, this, [this]() {
            if (m_downloadManager->activeCount() <= 0) {
                statusBar()->hide();
            }
        });
        updateStatusBarContent();
    });

    updateStatusBarContent();
}

void Browser::applyTheme(int themeIndex) {
    bool isDark = (themeIndex == 1);
    settings->setValue("theme", themeIndex);
    emit themeChanged(themeIndex);

    QPalette palette;
    if (isDark) {
        // Dark mode palette
        palette.setColor(QPalette::Window, QColor(28, 28, 28));
        palette.setColor(QPalette::WindowText, QColor(230, 230, 230));
        palette.setColor(QPalette::Base, QColor(38, 38, 38));
        palette.setColor(QPalette::AlternateBase, QColor(50, 50, 50));
        palette.setColor(QPalette::ToolTipBase, QColor(230, 230, 230));
        palette.setColor(QPalette::ToolTipText, QColor(230, 230, 230));
        palette.setColor(QPalette::Text, QColor(230, 230, 230));
        palette.setColor(QPalette::Button, QColor(38, 38, 38));
        palette.setColor(QPalette::ButtonText, QColor(230, 230, 230));
        palette.setColor(QPalette::BrightText, Qt::red);
        palette.setColor(QPalette::Link, QColor(65, 160, 240));
        palette.setColor(QPalette::Highlight, QColor(0, 120, 215));
        palette.setColor(QPalette::HighlightedText, QColor(230, 230, 230));
    } else {
        // Light mode palette
        palette.setColor(QPalette::Window, QColor(245, 245, 245));
        palette.setColor(QPalette::WindowText, QColor(50, 50, 50));
        palette.setColor(QPalette::Base, QColor(235, 235, 235));
        palette.setColor(QPalette::AlternateBase, QColor(225, 225, 225));
        palette.setColor(QPalette::ToolTipBase, QColor(50, 50, 50));
        palette.setColor(QPalette::ToolTipText, QColor(50, 50, 50));
        palette.setColor(QPalette::Text, QColor(50, 50, 50));
        palette.setColor(QPalette::Button, QColor(235, 235, 235));
        palette.setColor(QPalette::ButtonText, QColor(50, 50, 50));
        palette.setColor(QPalette::BrightText, Qt::red);
        palette.setColor(QPalette::Link, QColor(65, 130, 240));
        palette.setColor(QPalette::Highlight, QColor(0, 120, 215));
        palette.setColor(QPalette::HighlightedText, QColor(245, 245, 245));
    }

    qApp->setPalette(palette);

    // Hover URL overlay follows the active theme
    if (m_hoverOverlay) {
        m_hoverOverlay->setStyleSheet(isDark
            ? "background-color: #1c1c1c; color: #e6e6e6; padding: 2px 6px;"
            : "background-color: #f5f5f5; color: #323232; padding: 2px 6px;");
    }

    // Toolbar
    const QString themeIconColor = isDark ? QStringLiteral("#e6e6e6") : QStringLiteral("#333333");
    toolbar->setStyleSheet(QString(R"(
        QToolBar {
            background-color: %1;
            border: none;
            padding: 0px;
        }
        QToolBar QToolButton {
            background-color: transparent;
            color: %2;
            border: none;
            font-size: 14px;
            min-width: 28px;
        }
        QToolBar QToolButton:hover {
            background-color: %3;
        }
        QToolBar QToolButton:pressed {
            background-color: %4;
        }
    )")
    .arg(isDark ? "#2c2c2c" : "#ececec")
    .arg(themeIconColor)
    .arg(isDark ? "#3a3a3a" : "#dcdcdc")
    .arg(isDark ? "#4a4a4a" : "#c8c8c8")
    );

    applyToolbarIcons(QColor(themeIconColor));

    // URL Bar
    urlBar->setStyleSheet(QString(R"(
        QLineEdit {
            background-color: %1;
            color: %2;
            border: 2px solid %3;
            border-radius: 5px;
            padding: 4px 8px;
            font-size: 12px;
            min-height: 20px;
            selection-background-color: #0078d4;
        }
        QLineEdit:focus {
            border: 2px solid #0078d4;
        }
    )")
    .arg(isDark ? "#3a3a3a" : "#ffffff")
    .arg(isDark ? "#e6e6e6" : "#333333")
    .arg(isDark ? "#555555" : "#cccccc")
    );

    // TabWidget
    tabWidget->setStyleSheet(QString(R"(
        QTabWidget::pane {
            border: none;
            background-color: %1;
        }
        QTabBar {
            border: none;
            qproperty-drawBase: 0;
            padding-right: 30px;
        }
        QTabBar::tab {
            background-color: %2;
            color: %3;
            border: none;
            border-right: 1px solid %4;
            padding: 4px 24px 4px 8px;
            height: 24px;
            font-size: 11px;
        }
        QTabBar::scroller {
            width: 0px;
        }
        QTabBar QToolButton {
            width: 0px;
            height: 0px;
            padding: 0px;
            margin: 0px;
        }
        QTabBar::tab:selected {
            background-color: %5;
            color: %6;
        }
        QTabBar::tab:hover:!selected {
            background-color: %7;
        }
    )")
    .arg(isDark ? "#1c1c1c" : "#eaeaea")
    .arg(isDark ? "#222222" : "#dcdcdc")
    .arg(isDark ? "#cccccc" : "#555555")
    .arg(isDark ? "#3a3a3a" : "#d0d0d0")
    .arg(isDark ? "#2c2c2c" : "#ececec")
    .arg(isDark ? "#e6e6e6" : "#333333")
    .arg(isDark ? "#262626" : "#e6e6e6")
    );

    if (suggestionList) {
        suggestionList->setStyleSheet(QString(R"(
            QListWidget {
                background-color: %1;
                border: 1px solid %2;
                border-radius: 5px;
                outline: none;
                font-size: 12px;
                padding: 2px;
            }
            QListWidget::item {
                padding: 6px 8px;
                color: %3;
                border: none;
            }
            QListWidget::item:hover {
                background-color: %4;
            }
            QListWidget::item:selected {
                background-color: %5;
                color: %6;
            }
        )")
        .arg(isDark ? "#3a3a3a" : "#ffffff")
        .arg(isDark ? "#555555" : "#cccccc")
        .arg(isDark ? "#e6e6e6" : "#333333")
        .arg(isDark ? "#4a4a4a" : "#e8e8e8")
        .arg(isDark ? "#0078d4" : "#0078d4")
        .arg(isDark ? "#ffffff" : "#ffffff"));
    }

    if (findBar) {
        // drawn here so the find buttons match the hand-painted tab close X
        const QColor findIconColor(themeIconColor);
        findPrevButton->setIcon(makeFindIcon(FindGlyph::Previous, findIconColor));
        findNextButton->setIcon(makeFindIcon(FindGlyph::Next, findIconColor));
        findCloseButton->setIcon(makeFindIcon(FindGlyph::Close, findIconColor));
        findPrevButton->setIconSize(QSize(16, 16));
        findNextButton->setIconSize(QSize(16, 16));
        findCloseButton->setIconSize(QSize(16, 16));

        findBar->setStyleSheet(QString(R"(
            QWidget#findBar {
                background-color: %1;
                border-top: 1px solid %2;
            }
            QLineEdit#findEdit {
                background-color: %6;
                color: %3;
                border: 2px solid %7;
                border-radius: 5px;
                font-size: 12px;
                padding: 2px 6px;
                selection-background-color: #0078d4;
            }
            QLineEdit#findEdit:focus {
                border: 2px solid #0078d4;
            }
            QLabel#findStatus {
                color: %4;
                font-size: 11px;
            }
            QToolButton {
                background: transparent;
                color: %3;
                border: none;
                padding: 2px 5px;
                font-size: 12px;
            }
            QToolButton:hover {
                background-color: %5;
                border-radius: 3px;
            }
        )")
        .arg(isDark ? "#2c2c2c" : "#ececec")
        .arg(isDark ? "#555555" : "#cccccc")
        .arg(isDark ? "#e6e6e6" : "#333333")
        .arg(isDark ? "#aaaaaa" : "#666666")
        .arg(isDark ? "#3a3a3a" : "#dcdcdc")
        .arg(isDark ? "#3a3a3a" : "#ffffff")
        .arg(isDark ? "#555555" : "#cccccc"));
    }

    // Plus (New Tab) Button
    if (TabBar* bar = qobject_cast<TabBar*>(tabWidget->tabBar())) {
        if (bar->plusButton) {
            bar->plusButton->setIcon(themedSvgIcon(":/UI/plus.svg", QColor(themeIconColor), 18));
            bar->plusButton->setIconSize(QSize(18, 18));
            bar->plusButton->setText(QString());
            bar->plusButton->setStyleSheet(QString(R"(
                QPushButton {
                    background-color: %1;
                    color: %2;
                    border: none;
                    font-size: 14px;
                    font-weight: bold;
                }
                QPushButton:hover {
                    background-color: %3;
                }
                QPushButton:pressed {
                    background-color: %4;
                }
            )")
            .arg(isDark ? "#222222" : "#dcdcdc")
            .arg(themeIconColor)
            .arg(isDark ? "#3a3a3a" : "#e0e0e0")
            .arg(isDark ? "#4a4a4a" : "#c8c8c8")
            );
        }
    }

    auto getScrollbarCSS = [](bool isDark) -> QString {
        if (isDark) {
            return R"(
            ::-webkit-scrollbar { width:8px; height:8px; }
            ::-webkit-scrollbar-track { background: #1c1c1c; }
            ::-webkit-scrollbar-thumb { background: #555; border-radius: 0; }
            ::-webkit-scrollbar-thumb:hover { background: #777; }
        )";
        } else {
            return R"(
            ::-webkit-scrollbar { width:8px; height:8px; }
            ::-webkit-scrollbar-track { background: #f0f0f0; }
            ::-webkit-scrollbar-thumb { background: #bbb; border-radius: 0; }
            ::-webkit-scrollbar-thumb:hover { background: #999; }
        )";
        }
    };

    // scrollbar theme script injection
    for (int i = 0; i < tabWidget->count(); ++i) {
        TabPage* page = qobject_cast<TabPage*>(tabWidget->widget(i));
        if (page) {
            page->applyTheme(isDark);

            // Remove any scrollbar scripts if they exist
            auto scripts = profile->scripts()->toList();
            for (const QWebEngineScript &s : scripts) {
                if (s.name() == "scrollbarTheme") {
                    profile->scripts()->remove(s);
                    break;
                }
            }

            QWebEngineScript script;
            script.setName("scrollbarTheme");
            script.setInjectionPoint(QWebEngineScript::DocumentReady);
            script.setRunsOnSubFrames(true);
            script.setSourceCode(QString(R"(
            var oldStyle = document.getElementById("scrollbarTheme");
            if(oldStyle) oldStyle.remove();

            var style = document.createElement('style');
            style.id = "scrollbarTheme";
            style.textContent = `%1`;
            document.documentElement.appendChild(style);
            )").arg(getScrollbarCSS(isDark)));

            profile->scripts()->insert(script);

            // Apply this within the page as well for open tabs.
            page->webView()->page()->runJavaScript(QString(R"(
            var oldStyle = document.getElementById("scrollbarTheme");
            if(oldStyle) oldStyle.remove();

            var style = document.createElement('style');
            style.id = "scrollbarTheme";
            style.textContent = `%1`;
            document.documentElement.appendChild(style);
            )").arg(getScrollbarCSS(isDark)));
        }
    }

    if (favoriteButton) {
        updateFavoriteButtonStyle();
    }
}

QIcon Browser::themedSvgIcon(const QString &resPath, const QColor &color, int size) {
    QFile f(resPath);
    if (!f.open(QIODevice::ReadOnly)) return QIcon();
    QString svg = QString::fromUtf8(f.readAll());
    svg.replace(QStringLiteral("currentColor"), color.name());
    svg.replace(QRegularExpression(QStringLiteral("width=\"\\d+\""), QRegularExpression::CaseInsensitiveOption),
                QStringLiteral("width=\"%1\"").arg(size));
    svg.replace(QRegularExpression(QStringLiteral("height=\"\\d+\""), QRegularExpression::CaseInsensitiveOption),
                QStringLiteral("height=\"%1\"").arg(size));

    const QString tmpPath = QDir::temp().filePath(QStringLiteral("NullA_") + QFileInfo(resPath).baseName() + QStringLiteral(".svg"));
    QFile tmp(tmpPath);
    if (!tmp.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QIcon();
    tmp.write(svg.toUtf8());
    tmp.close();

    return QIcon(tmpPath);
}

void Browser::applyToolbarIcons(const QColor &color) {
    if (m_backAction) m_backAction->setIcon(themedSvgIcon(":/UI/move-left.svg", color, 18));
    if (m_forwardAction) m_forwardAction->setIcon(themedSvgIcon(":/UI/move-right.svg", color, 18));
    if (m_reloadAction) m_reloadAction->setIcon(themedSvgIcon(":/UI/rotate.svg", color, 18));
    if (m_extensionsAction) m_extensionsAction->setIcon(themedSvgIcon(":/UI/puzzle.svg", color, 18));
    if (m_settingsAction) m_settingsAction->setIcon(themedSvgIcon(":/UI/menu.svg", color, 18));
}

void Browser::createToolbar() {
    toolbar = new QToolBar();
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setContextMenuPolicy(Qt::PreventContextMenu);

    if (toolbar->layout()) {
        toolbar->layout()->setSpacing(0);
        toolbar->layout()->setContentsMargins(0, 0, 0, 0);
    }

    auto addIconAction = [this]() {
        QAction* action = new QAction(this);
        toolbar->addAction(action);
        return action;
    };

    m_backAction = addIconAction();
    m_forwardAction = addIconAction();
    m_reloadAction = addIconAction();

    urlBar = new QLineEdit(this);
    urlBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    QHBoxLayout* urlLayout = new QHBoxLayout(urlBar);
    urlLayout->setContentsMargins(5, 0, 5, 0);
    urlLayout->setSpacing(5);

    urlLayout->addStretch();

    favoriteButton = new QPushButton();
    favoriteButton->setObjectName("favoriteStar");
    favoriteButton->setFixedSize(24, 24);
    favoriteButton->setCursor(Qt::PointingHandCursor);
    favoriteButton->setStyleSheet(R"(
    QPushButton {
        background-color: transparent;
        border: none;
        font-size: 16px;
        color: #888;
    }
    QPushButton:hover {
        background-color: transparent;
        color: #888;
    }
    QPushButton:pressed {
        background-color: transparent;
        color: #888;
    }
    )");
    favoriteButton->setIconSize(QSize(22, 22));
    favoriteButton->setIcon(makeStarIcon(QColor("#888")));

    urlLayout->addWidget(favoriteButton);
    urlBar->setLayout(urlLayout);

    toolbar->addWidget(urlBar);

    m_extensionsAction = addIconAction();
    extensionsButton = qobject_cast<QToolButton*>(toolbar->widgetForAction(m_extensionsAction));

    if (extensionsButton) {
        extensionsButton->setCursor(Qt::PointingHandCursor);
        connect(extensionsButton, &QToolButton::clicked, this, &Browser::setupExtensionsButton);
    }

    m_settingsAction = addIconAction();

    int buttonHeight = 44;
    toolbar->setIconSize(QSize(18, 18));

    for (QAction* action : toolbar->actions()) {
        if (QToolButton* btn = qobject_cast<QToolButton*>(toolbar->widgetForAction(action))) {
            btn->setFixedHeight(buttonHeight);
        }
    }

    urlBar->setFixedHeight(buttonHeight - 12);

    for (QAction* action : toolbar->actions()) {
        if (QToolButton* btn = qobject_cast<QToolButton*>(toolbar->widgetForAction(action))) {
            btn->installEventFilter(this);
        }
    }

    settingsButton = qobject_cast<QToolButton*>(toolbar->widgetForAction(m_settingsAction));
    if (settingsButton) {
        updateBadge = new QLabel(settingsButton);
        updateBadge->setFixedSize(8, 8);
        updateBadge->setStyleSheet(R"(
            background-color: #2ecc71;
            border-radius: 4px;
        )");
        updateBadge->setAttribute(Qt::WA_TransparentForMouseEvents);
        updateBadge->setVisible(false);
        positionUpdateBadge();
    }

    connect(favoriteButton, &QPushButton::clicked, this, [this]() {
        if (TabPage* page = currentTabPage()) {
            QString url = page->webView()->url().toString();
            QString title = page->webView()->title();

            // Do not take action if the URL is empty or the start page
            if (!url.isEmpty() && !url.contains("about:blank") && page->currentIndex() == 1) {
                // Check if the same URL is already in your bookmarks
                bool exists = false;
                int bookmarkIndex = -1;
                for (int i = 0; i < bookmarks.size(); ++i) {
                    if (bookmarks[i].second == url) {
                        exists = true;
                        bookmarkIndex = i;
                        break;
                    }
                }

                if (exists) {
                    bookmarks.removeAt(bookmarkIndex);
                    saveBookmarks();
                    updateFavoriteButtonStyle();

                    favoriteButton->setStyleSheet(R"(
                    QPushButton {
                        background-color: transparent;
                        border: none;
                        font-size: 16px;
                        color: #888;
                    }
                    QPushButton:hover {
                        background-color: transparent;
                        color: #888;
                    }
                    QPushButton:pressed {
                        background-color: transparent;
                        color: #888;
                    }
                    )");
                    favoriteButton->setIcon(makeStarIcon(QColor("#888")));
                } else {
                    bookmarks.append({title, url});
                    saveBookmarks();
                    updateFavoriteButtonStyle();

                    favoriteButton->setStyleSheet(R"(
                    QPushButton {
                        background-color: transparent;
                        border: none;
                        font-size: 16px;
                        color: #ffaa00;
                    }
                    QPushButton:hover {
                        background-color: transparent;
                        color: #ffaa00;
                    }
                    QPushButton:pressed {
                        background-color: transparent;
                        color: #ffaa00;
                    }
                    )");
                    favoriteButton->setIcon(makeStarIcon(QColor("#ffaa00")));
                }

                QTimer::singleShot(2000, this, [this]() {
                    if (favoriteButton) {
                        updateFavoriteButtonStyle();
                    }
                });
            }
        }
    });

    connect(m_backAction, &QAction::triggered, this, [this]() {
        if (auto* p = currentTabPage()) p->goBack();
    });

        connect(m_forwardAction, &QAction::triggered, this, [this]() {
            if (auto* p = currentTabPage()) p->goForward();
        });

            connect(m_reloadAction, &QAction::triggered, this, [this]() {
                if (auto* p = currentTabPage()) p->webView()->reload();
            });

                connect(urlBar, &QLineEdit::returnPressed, this, &Browser::handleUrlBarSubmit);

                connect(m_settingsAction, &QAction::triggered, this, [this]() {
                    if (updateBadge) updateBadge->setVisible(false);

                    SettingsDialog* dlg = new SettingsDialog(profile, m_updateChecker, this);
                    dlg->setAttribute(Qt::WA_DeleteOnClose);
                    dlg->setUpdateDownloadUrl(m_pendingUpdateDownloadUrl, m_pendingUpdateVersion);

                    connect(dlg, &SettingsDialog::cookieDeleted, cookieManager, &CookieManager::deleteCookie);
                    connect(dlg, &SettingsDialog::themeChanged, this, &Browser::applyTheme);
                    connect(this, &Browser::themeChanged, dlg, [dlg](int index) {
                        dlg->updateTheme(index);
                    });

                    connect(dlg, &SettingsDialog::searchEngineChanged, this, [this](const QString &engine){
                        currentSearchEngine = engine;
                        settings->setValue("searchEngine", engine);
                        searchEngines.clear();
                        searchEngines["DuckDuckGo"] = "https://duckduckgo.com/?q=%1";

                        QStringList engines = settings->value("customSearchEngines").toStringList();
                        for(const QString &engineEntry : engines) {
                            QStringList parts = engineEntry.split("|");
                            if(parts.size() == 2) {
                                QString name = parts[0];
                                QString url = parts[1];
                                url.replace("%s", "%1");
                                searchEngines[name] = url;
                            }
                        }

                        QString templateUrl = searchEngines.value(engine, "https://duckduckgo.com/?q=%1");
                        for(int i = 0; i < tabWidget->count(); i++) {
                            TabPage* page = qobject_cast<TabPage*>(tabWidget->widget(i));
                            if(page) {
                                page->getStartPage()->setSearchTemplate(templateUrl);
                            }
                        }
                    });

                    connect(dlg, &SettingsDialog::adBlockToggled, this, &Browser::onAdBlockToggled);

                    dlg->open();
                });
}

void Browser::positionUpdateBadge() {
    if (!settingsButton || !updateBadge) return;

    int x = settingsButton->width() - updateBadge->width() - 6;
    int y = settingsButton->height() - updateBadge->height() - 10;
    updateBadge->move(x, y);
    updateBadge->raise();
}

void Browser::handleTabChange(int index) {
    if (!renderController) return;
    if (index == -1) return;
    hideFindBar();

    TabPage* page = qobject_cast<TabPage*>(tabWidget->widget(index));
    if (page) {
        urlBar->setText(page->currentUrl().toString());
        urlBar->setCursorPosition(0);

        checkAndUpdateFavoriteButton();

        if (renderController) {
            renderController->enable(true);
            renderController->request();
        }
    }
}

void Browser::updateFavoriteButtonVisibility() {
    if (!favoriteButton) return;

    TabPage* page = currentTabPage();
    if (page) {
        if (page->currentIndex() == 0) {
            favoriteButton->hide();
        } else {
            favoriteButton->show();
            updateFavoriteButtonStyle();
        }
    }
}

void Browser::checkAndUpdateFavoriteButton() {
    if (!favoriteButton) return;

    TabPage* page = currentTabPage();
    if (page) {
        if (page->currentIndex() == 0) {
            favoriteButton->hide();
        } else {
            favoriteButton->show();
            updateFavoriteButtonStyle();
        }
    }
}

void Browser::updateFavoriteButtonStyle() {
    if (!favoriteButton) return;

    TabPage* page = currentTabPage();
    if (page && page->currentIndex() == 1) {
        QString currentUrl = page->webView()->url().toString();

        bool isBookmarked = false;
        for (const auto& bookmark : bookmarks) {
            if (bookmark.second == currentUrl) {
                isBookmarked = true;
                break;
            }
        }

        if (isBookmarked) {
            favoriteButton->setStyleSheet(R"(
                QPushButton {
                    background-color: transparent;
                    border: none;
                    font-size: 16px;
                    color: #ffaa00;
                }
                QPushButton:hover {
                    background-color: transparent;
                    color: #ffaa00;
                }
                QPushButton:pressed {
                    background-color: transparent;
                    color: #ffaa00;
                }
            )");
            favoriteButton->setIcon(makeStarIcon(QColor("#ffaa00")));
        } else {
            favoriteButton->setStyleSheet(R"(
                QPushButton {
                    background-color: transparent;
                    border: none;
                    font-size: 16px;
                    color: #888;
                }
                QPushButton:hover {
                    background-color: transparent;
                    color: #888;
                }
                QPushButton:pressed {
                    background-color: transparent;
                    color: #888;
                }
            )");
            favoriteButton->setIcon(makeStarIcon(QColor("#888")));
        }
    }
}

void Browser::addNewTab() {
    TabPage* page = new TabPage(profile);
    page->webView()->page()->setBackgroundColor(Qt::transparent);
    page->webView()->setAttribute(Qt::WA_TranslucentBackground);

    page->webView()->installEventFilter(this);
    if (page->webView()->focusProxy()) {
        page->webView()->focusProxy()->installEventFilter(this);
    }

    page->getStartPage()->setSearchTemplate(
        searchEngines.value(currentSearchEngine, "https://duckduckgo.com/?q=%1")
    );

    int currentTheme = settings->value("theme", 0).toInt();
    bool isDark = (currentTheme == 1);
    page->applyTheme(isDark);

    int index = tabWidget->addTab(page, QIcon(":/icons/nulla_icon.png"), Localization::qget("new_tab"));

    TabBar* bar = qobject_cast<TabBar*>(tabWidget->tabBar());
    if (bar) {
        bar->setElideMode(Qt::ElideRight);
    }

    connect(page->webView()->page(), &QWebEnginePage::permissionRequested, this, [this](QWebEnginePermission permission) {

        QString origin = permission.origin().host();
        auto type = permission.permissionType();

        QString key = QString("permissions/%1/%2")
        .arg(origin)
        .arg((int)type);

        if (settings->contains(key)) {
            bool allowed = settings->value(key).toBool();
            if (allowed) permission.grant();
            else permission.deny();
            return;
        }

        QString featureName;

        switch (type) {
            case QWebEnginePermission::PermissionType::MediaAudioCapture:
                featureName = Localization::qget("mic");
                break;
            case QWebEnginePermission::PermissionType::MediaVideoCapture:
                featureName = Localization::qget("cam");
                break;
            case QWebEnginePermission::PermissionType::MediaAudioVideoCapture:
                featureName = Localization::qget("cam_mic");
                break;
            case QWebEnginePermission::PermissionType::DesktopVideoCapture:
                featureName = Localization::qget("screen");
                break;
            case QWebEnginePermission::PermissionType::DesktopAudioVideoCapture:
                featureName = Localization::qget("screen_audio");
                break;
            default:
                featureName = Localization::qget("unknown_feat");
                break;
        }

        QMessageBox msgBox(this);
        msgBox.setWindowTitle(Localization::qget("perm_title"));
        msgBox.setText(QString(Localization::qget("perm_desc")).arg(origin).arg(featureName));

        QCheckBox* rememberBox = new QCheckBox(Localization::qget("remember_perm"));
        rememberBox->setChecked(false);
        msgBox.setCheckBox(rememberBox);

        QPushButton* allowBtn = msgBox.addButton(Localization::qget("allow"), QMessageBox::AcceptRole);
        msgBox.addButton(Localization::qget("deny"), QMessageBox::RejectRole);

        msgBox.exec();

        bool allowed = (msgBox.clickedButton() == allowBtn);

        if (allowed) permission.grant();
        else permission.deny();

        if (rememberBox->isChecked()) {
            settings->setValue(key, allowed);
        }
    });

    connect(page->webView()->page(), &QWebEnginePage::fullScreenRequested, this, [this](QWebEngineFullScreenRequest request) {
        request.accept();

        if (request.toggleOn()) {
            toolbar->hide();
            tabWidget->tabBar()->hide();
            if (TabBar* bar = qobject_cast<TabBar*>(tabWidget->tabBar())) bar->plusButton->hide();
            showFullScreen();
        } else {
            toolbar->show();
            tabWidget->tabBar()->show();
            if (TabBar* bar = qobject_cast<TabBar*>(tabWidget->tabBar())) bar->plusButton->show();
            showNormal();
        }
    });

    connect(page->webView()->page(), &QWebEnginePage::linkHovered, this, [this, page](const QString &url) {
        if (url.isEmpty()) {
            m_hoverOverlay->hide();
        } else {
            if (!isWaitingForCancelInput) {
                positionHoverOverlay(page->webView());
                m_hoverOverlay->setText(url);
                m_hoverOverlay->raise();
                m_hoverOverlay->show();
            }
        }
    });

    connect(page, &TabPage::titleChanged, this, [this, page](const QString& t) {
        int i = tabWidget->indexOf(page);
        if (i != -1) {
            QString title = t.isEmpty() ? Localization::qget("new_tab") : t;
            tabWidget->setTabText(i, title);
        }
    });

    connect(page, &TabPage::urlChanged, this, [this, page](const QUrl& u) {
        if (tabWidget->currentWidget() == page) {
            urlBar->setText(u.toString());
            urlBar->setCursorPosition(0);
            checkAndUpdateFavoriteButton();
        }
        if (renderController) {
            renderController->enable(true);
            renderController->request();
        }

        adBlock->applyDomainCosmeticScript(page->webView()->page(), u.host());
    });

    connect(page->getStartPage(), &StartPage::focusUrlBarAndType, this, [this](const QString& text) {
        if (isFullscreen) {
            toolbar->show();
        }
        urlBar->setFocus();
        urlBar->insert(text);
        urlBar->end(false);
    });

    connect(page->getStartPage(), &StartPage::forwardKeyToUrlBar, this, [this](int key) {
        if (urlBar->hasFocus()) {
            return;
        }
        urlBar->setFocus();

        QKeyEvent* event = new QKeyEvent(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::postEvent(urlBar, event);
    });

    connect(page, &TabPage::iconChanged, this, [this, page](const QIcon &icon) {
        int i = tabWidget->indexOf(page);
        if (i != -1) {
            if (!icon.isNull()) {
                tabWidget->setTabIcon(i, icon);
            } else {
                tabWidget->setTabIcon(i, QIcon(":/icons/nulla_icon.png"));
            }
        }
    });

    connect(page, &TabPage::currentChanged, this, [this](int index) {
        Q_UNUSED(index);
        checkAndUpdateFavoriteButton();
    });

    QTimer::singleShot(0, this, [this]() {
        checkAndUpdateFavoriteButton();
    });

    tabWidget->setCurrentIndex(index);
    urlBar->clear();
}

void Browser::handleUrlBarSubmit() {
    QString text = urlBar->text().trimmed();
    if (text.isEmpty()) return;

    QUrl url;

    if (text.startsWith("http://") || text.startsWith("https://") ||
        QHostAddress(text).protocol() != QAbstractSocket::UnknownNetworkLayerProtocol ||
        text == "localhost") {
        url = QUrl::fromUserInput(text);
        } else {
            if (text.contains(".") && !text.contains(" ")) {
                url = QUrl::fromUserInput(text);
            } else {
                QString templateUrl = searchEngines.value(
                    currentSearchEngine,
                    "https://duckduckgo.com/?q=%1"
                );
                url = QUrl(templateUrl.arg(QString(QUrl::toPercentEncoding(text))));
            }
        }

        if (url.isValid() && url.scheme().startsWith("http") && url.path().isEmpty()) {
            url.setPath("/");
        }

        if (auto* p = currentTabPage()) {
            p->webView()->load(url);
            p->setCurrentIndex(1);

            urlBar->setText(url.toDisplayString(QUrl::PreferLocalFile | QUrl::RemoveUserInfo));
            urlBar->setCursorPosition(0);

            // setText re-runs updateSuggestions, close it and drop focus for good
            if (suggestionList) {
                suggestionList->hide();
                suggestionList->setCurrentRow(-1);
            }
            urlBar->clearFocus();
        }
}

void Browser::closeTab(int index) {

    if (index == 0 && maydayActive) {
        maydayPlayer->stop();
        maydayActive = false;
    }

    if (tabWidget->count() > 1) {
        QWidget* w = tabWidget->widget(index);
        tabWidget->removeTab(index);
        w->deleteLater();
    } else {
        close();
    }
}

TabPage* Browser::currentTabPage() {
    return qobject_cast<TabPage*>(tabWidget->currentWidget());
}

bool Browser::isSystemDarkTheme() {
    // Cross-platform check for system-wide dark mode.
    // On Windows, it queries the registry; on other platforms, it analyzes the application palette's lightness.

    #ifdef Q_OS_WIN
    QSettings registry("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                       QSettings::NativeFormat);
    int value = registry.value("AppsUseLightTheme", 1).toInt();
    return (value == 0);
    #else
    QPalette palette = qApp->palette();
    return palette.window().color().lightness() < 128;
    #endif
}

void Browser::updateStatusBarContent() {
    if (isWaitingForCancelInput) return;

    QString currentMsg = statusBar()->currentMessage();
    bool isShowingUrl = !currentMsg.isEmpty() &&
    (currentMsg.contains("://") ||
    currentMsg.startsWith("javascript:") ||
    currentMsg.contains("www.") ||
    currentMsg.startsWith("mailto:"));

    if (isShowingUrl) return;

    QStringList display;
    const QString downloadStatus = m_downloadManager->statusText();
    if (!downloadStatus.isEmpty()) display << downloadStatus;

    if (m_updateDownloadInProgress) {
        const QString label = m_pendingUpdateVersion.isEmpty()
            ? QStringLiteral("NullA update")
            : QStringLiteral("NullA v%1").arg(m_pendingUpdateVersion);
        display << QString("%1: %2").arg(label, formatProgressBar(m_updateDownloadReceived, m_updateDownloadTotal));
    }

    if (display.isEmpty()) {
        statusBar()->clearMessage();
        statusBar()->hide();
    } else {
        statusBar()->show();
        statusBar()->showMessage(display.join(" | "));
    }
}

void Browser::closeEvent(QCloseEvent* event) {
    if(profile) {
        profile->clearAllVisitedLinks();
    }
    // Flush pending debounced cookie save before shutting down
    cookieManager->flush();
    QMainWindow::closeEvent(event);
}

void Browser::mousePressEvent(QMouseEvent* event) {
    if (isFullscreen) {
        QWidget* clickedWidget = QApplication::widgetAt(event->globalPosition().toPoint());
        if (clickedWidget != urlBar && !urlBar->isAncestorOf(clickedWidget)) {
            toolbar->hide();
        }
    }

    QWidget* focusedWidget = QApplication::focusWidget();
    if (focusedWidget && qobject_cast<QLineEdit*>(focusedWidget)) {
        focusedWidget->clearFocus();
    }
    QMainWindow::mousePressEvent(event);
}

void Browser::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);

    positionUpdateBadge();

    if (suggestionList && suggestionList->isVisible() && urlBar) {
        suggestionList->setFixedWidth(urlBar->width());
        positionSuggestionList();
    }

    if (m_hoverOverlay && m_hoverOverlay->isVisible()) {
        if (auto* p = currentTabPage()) {
            positionHoverOverlay(p->webView());
        }
    }

    if (findBar && findBar->isVisible()) positionFindBar();
}

void Browser::moveEvent(QMoveEvent *event) {
    QMainWindow::moveEvent(event);

    if (suggestionList && suggestionList->isVisible()) {
        positionSuggestionList();
    }
}

void Browser::positionSuggestionList()
{
    if (!suggestionList || !urlBar) return;

    suggestionList->move(urlBar->mapTo(this, QPoint(0, urlBar->height())));
    suggestionList->raise();
}

void Browser::positionHoverOverlay(QWebEngineView* view) {
    if (!m_hoverOverlay || !view) return;
    int h = m_hoverOverlay->sizeHint().height();
    // stay above the find bar when it is docked
    int findH = (findBar && findBar->isVisible()) ? findBar->sizeHint().height() : 0;
    QPoint topLeft = view->mapTo(this, QPoint(0, view->height() - h - findH));
    m_hoverOverlay->setGeometry(topLeft.x(), topLeft.y(), view->width(), h);
}

void Browser::showFindBar() {
    if (!findBar || !findEdit) return;

    TabPage* page = currentTabPage();
    if (!page || page->currentIndex() == 0) return;

    findBar->show();
    positionFindBar();
    if (m_hoverOverlay && m_hoverOverlay->isVisible()) positionHoverOverlay(page->webView());
    findEdit->setFocus();
    findEdit->selectAll();

    if (!findEdit->text().isEmpty()) runFind();
}

void Browser::hideFindBar() {
    if (!findBar) return;

    ++findRequestId;
    findBar->hide();
    findStatus->setText("0/0");

    if (TabPage* page = currentTabPage()) {
        if (QWebEnginePage* webPage = page->webView()->page()) {
            webPage->findText(QString());
        }
        if (m_hoverOverlay && m_hoverOverlay->isVisible()) positionHoverOverlay(page->webView());
    }
}

void Browser::runFind(bool backward) {
    if (!findEdit || !findStatus) return;

    TabPage* page = currentTabPage();
    if (!page || page->currentIndex() == 0) return;

    QWebEnginePage* webPage = page->webView()->page();
    if (!webPage) return;

    const QString term = findEdit->text();
    const int request = ++findRequestId;
    if (term.isEmpty()) {
        findStatus->setText("0/0");
        webPage->findText(QString());
        return;
    }

    QWebEnginePage::FindFlags flags;
    if (backward) flags |= QWebEnginePage::FindBackward;

    // findText() is async, the little counter just follows its callback
    webPage->findText(term, flags, [this, request](const QWebEngineFindTextResult& result) {
        if (!findStatus || request != findRequestId) return;

        const int total = result.numberOfMatches();
        if (total <= 0) {
            findStatus->setText("0/0");
            return;
        }

        findStatus->setText(QString("%1/%2")
            .arg(qMax(0, result.activeMatch()) + 1)
            .arg(total));
    });
}

void Browser::positionFindBar() {
    if (!findBar) return;

    TabPage* page = currentTabPage();
    if (!page) return;

    QWebEngineView* view = page->webView();
    const int h = findBar->sizeHint().height();
    QPoint bottomLeft = view->mapTo(this, QPoint(0, view->height() - h));
    findBar->setGeometry(bottomLeft.x(), bottomLeft.y(), view->width(), h);
    findBar->raise();
}

void Browser::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);

}

bool Browser::eventFilter(QObject* obj, QEvent* ev) {
    if (ev->type() == QEvent::ToolTip)
        return true;

    // Dismiss suggestion list on outside click
    if (ev->type() == QEvent::MouseButtonPress && suggestionList && suggestionList->isVisible()) {
        QMouseEvent* me = static_cast<QMouseEvent*>(ev);
        QPoint globalPos = me->globalPosition().toPoint();
        QWidget* clicked = QApplication::widgetAt(globalPos);

        bool clickedInsideSuggestion =
        clicked == suggestionList ||
        suggestionList->isAncestorOf(clicked);

        bool clickedUrlBar =
        clicked == urlBar || urlBar->isAncestorOf(clicked);

        if (!clickedInsideSuggestion && !clickedUrlBar) {
            suggestionList->hide();
        }
    }

    if (obj == findEdit && ev->type() == QEvent::KeyPress) {
        QKeyEvent* ke = static_cast<QKeyEvent*>(ev);

        if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
            runFind((ke->modifiers() & Qt::ShiftModifier) != 0);
            return true;
        }

        if (ke->key() == Qt::Key_Escape) {
            hideFindBar();
            return true;
        }
    }

    if (obj != urlBar)
        return QMainWindow::eventFilter(obj, ev);

    if (ev->type() == QEvent::FocusIn) {
        if (!urlBar->text().isEmpty()) {
            updateSuggestions(urlBar->text());
        }
    }

    if (ev->type() == QEvent::KeyPress) {
        QKeyEvent* ke = static_cast<QKeyEvent*>(ev);

        if (suggestionList && suggestionList->isVisible() && suggestionList->count() > 0) {
            int currentRow = suggestionList->currentRow();

            if (ke->key() == Qt::Key_Down) {
                int nextRow = (currentRow + 1) % suggestionList->count();
                suggestionList->setCurrentRow(nextRow);
                return true;
            }

            if (ke->key() == Qt::Key_Up) {
                int prevRow = (currentRow <= 0) ? suggestionList->count() - 1 : currentRow - 1;
                suggestionList->setCurrentRow(prevRow);
                return true;
            }

            if (ke->key() == Qt::Key_Return || ke->key() == Qt::Key_Enter) {
                QListWidgetItem* item = suggestionList->currentItem();
                if (item) {
                    QString url = item->data(Qt::UserRole).toString();
                    urlBar->setText(url);
                    handleUrlBarSubmit();
                    suggestionList->hide();
                    suggestionList->setCurrentRow(-1);
                    return true;
                }
            }

            if (ke->key() == Qt::Key_Escape) {
                suggestionList->hide();
                suggestionList->setCurrentRow(-1);
                return true;
            }
        }
    }

    return QMainWindow::eventFilter(obj, ev);
}

void Browser::openUrlInNewTab(const QString &urlStr) {
    if (urlStr.isEmpty()) {
        addNewTab();
    } else {
        addNewTab();

        if (auto* p = currentTabPage()) {
            p->webView()->load(QUrl::fromUserInput(urlStr));
            p->setCurrentIndex(1);
            urlBar->setText(urlStr);
        }
    }
}

void Browser::onAdBlockToggled(bool enabled) {
    adBlock->setEnabled(enabled);

    // Refresh the styling of already-open tabs; new pages pick it up on load.
    if (!tabWidget) return;
    for (int i = 0; i < tabWidget->count(); ++i) {
        TabPage* p = qobject_cast<TabPage*>(tabWidget->widget(i));
        if (!p || !p->webView() || !p->webView()->page()) continue;
        QWebEnginePage* webPage = p->webView()->page();
        if (enabled) adBlock->applyDomainCosmeticScript(webPage, p->currentUrl().host());
        else adBlock->removeDomainCosmeticScript(webPage);
    }
}

void Browser::showSettings() {
    SettingsDialog *dialog = new SettingsDialog(profile, m_updateChecker, this);

    connect(dialog, &SettingsDialog::cookieDeleted, cookieManager, &CookieManager::deleteCookie);
    connect(dialog, &SettingsDialog::adBlockToggled, this, &Browser::onAdBlockToggled);

    dialog->setUpdateDownloadUrl(m_pendingUpdateDownloadUrl, m_pendingUpdateVersion);

    dialog->show();
}

void Browser::onUpdateAvailable(const QString &version, const QString &url, const QString &notes, const QString &downloadUrl) {
    Q_UNUSED(notes);
    Q_UNUSED(url);

    m_pendingUpdateDownloadUrl = downloadUrl;
    m_pendingUpdateVersion = version;

    QString lastNotified = settings->value("lastNotifiedUpdateVersion").toString();
    bool alreadySeen = (lastNotified == version);

    if (updateBadge && settingsButton) {
        updateBadge->setVisible(!alreadySeen);
        positionUpdateBadge();
        settingsButton->setToolTip(Localization::qget("update_available_tooltip").arg(version));
    }

    if (!alreadySeen) {
        settings->setValue("lastNotifiedUpdateVersion", version);

        if (QApplication::activeModalWidget() != nullptr) {
            return;
        }

        QMessageBox::information(this,
            Localization::qget("update_notify_title"),
            Localization::qget("update_notify_text").arg(version));
    }
}

void Browser::onUpdateCheckFailed(const QString &error) {
    qWarning() << "Update check failed:" << error;
}

void Browser::onUpdateDownloadStarted() {
    m_updateDownloadInProgress = true;
    m_updateDownloadReceived = 0;
    m_updateDownloadTotal = 0;
    statusBar()->setFont(QFont("Courier New", 9));
    updateStatusBarContent();
}

void Browser::onUpdateDownloadProgress(qint64 received, qint64 total) {
    m_updateDownloadInProgress = true;
    m_updateDownloadReceived = received;
    m_updateDownloadTotal = total;
    updateStatusBarContent();
}

void Browser::onUpdateDownloadFinished(const QString &filePath) {
    m_updateDownloadInProgress = false;
    updateStatusBarContent();
    m_updateChecker->installUpdate(filePath);
}

void Browser::onUpdateDownloadFailed(const QString &error) {
    m_updateDownloadInProgress = false;
    updateStatusBarContent();
    statusBar()->showMessage(Localization::qget("update_status_failed"), 5000);
    qWarning() << "Update download failed:" << error;
}

void Browser::updateSuggestions(const QString &text)
{
    if (!suggestionList) return;

    suggestionList->clear();

    if (!urlBar->hasFocus() || text.isEmpty()) {
        suggestionList->hide();
        return;
    }

    for (const auto &pair : bookmarks) {
        const QString &title = pair.first;
        const QString &url = pair.second;

        if (url == text || title == text) {
            continue;
        }

        if (title.contains(text, Qt::CaseInsensitive) ||
            url.contains(text, Qt::CaseInsensitive)) {

            QString displayText = "★ " + title + " - " + url;
        QListWidgetItem* item = new QListWidgetItem(displayText);
        item->setData(Qt::UserRole, url);
        suggestionList->addItem(item);
            }
    }

    if (suggestionList->count() > 0) {
        suggestionList->setFixedWidth(urlBar->width());

        const int rows = qMin(suggestionList->count(), 8);
        int listHeight = suggestionList->sizeHintForRow(0) * rows
                        + suggestionList->frameWidth() * 2 + 1;

        listHeight = qMin(listHeight, 300);
        suggestionList->setFixedHeight(listHeight);

        positionSuggestionList();
        suggestionList->show();
        suggestionList->raise();
    } else {
        suggestionList->hide();
    }
}

void Browser::saveBookmarks() {
    QJsonArray arr;
    for(const auto& bm : bookmarks) {
        QJsonObject obj;
        obj["title"] = bm.first;
        obj["url"] = bm.second;
        arr.append(obj);
    }

    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataPath);

    QString path = dataPath + "/bookmarks.json";
    QFile f(path);
    if(f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(arr).toJson());
        f.close();
    }
}

void Browser::loadBookmarks() {
    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataPath);

    QString path = dataPath + "/bookmarks.json";
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly)) return;

    QJsonArray arr = QJsonDocument::fromJson(f.readAll()).array();

    for(const auto& v : arr) {
        QJsonObject obj = v.toObject();
        bookmarks.append({obj["title"].toString(), obj["url"].toString()});
    }
}

void Browser::showBookmarkContextMenu(const QPoint& pos) {
    QListWidgetItem* item = suggestionList->itemAt(pos);
    if (item) {
        suggestionList->setCurrentItem(item);
        bookmarkContextMenu->exec(suggestionList->mapToGlobal(pos));
    }
}

void Browser::removeBookmark(const QString& url) {
    for (int i = 0; i < bookmarks.size(); ++i) {
        if (bookmarks[i].second == url) {
            bookmarks.removeAt(i);
            break;
        }
    }

    saveBookmarks();

    if (suggestionList->isVisible()) {
        updateSuggestions(urlBar->text());
    }

    updateFavoriteButtonStyle();
}

QString Browser::queryTabsMatching(const QString &urlPattern) const {
    QJsonArray result;
    QRegularExpression re = matchPatternToRegex(urlPattern);

    for (int i = 0; i < tabWidget->count(); ++i) {
        TabPage *page = qobject_cast<TabPage*>(tabWidget->widget(i));
        if (!page) continue;

        QUrl url = page->currentUrl();
        if (url.isEmpty()) continue;

        if (urlPattern == QStringLiteral("<all_urls>") || re.match(url.toString()).hasMatch()) {
            QJsonObject tab;
            tab["id"] = i;
            tab["url"] = url.toString();
            result.append(tab);
        }
    }

    return QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact));
}

bool Browser::executeExtensionScriptInTab(int tabId, const QString &extId, const QString &fileName) {
    if (tabId < 0 || tabId >= tabWidget->count()) return false;

    TabPage *page = qobject_cast<TabPage*>(tabWidget->widget(tabId));
    if (!page || !page->webView() || !page->webView()->page()) return false;

    static const QRegularExpression idRe(QStringLiteral("^[A-Za-z0-9_.\\-]+$"));
    if (!idRe.match(extId).hasMatch() || extId.contains(QStringLiteral(".."))) return false;

    const QString extRoot = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                 + "/extensions").canonicalPath();
    const QString extDir  = QDir(extRoot + "/" + extId).canonicalPath();
    if (extRoot.isEmpty() || extDir.isEmpty() || !extDir.startsWith(extRoot + "/")) return false;

    const QString filePath = QFileInfo(extDir + "/" + fileName).canonicalFilePath();
    if (filePath.isEmpty()
        || !filePath.startsWith(extDir + "/")
        || !filePath.endsWith(QStringLiteral(".js"), Qt::CaseInsensitive)) return false;

    QFile jsFile(filePath);
    if (!jsFile.open(QIODevice::ReadOnly)) return false;

    QString jsCode = QString::fromUtf8(jsFile.readAll());
    jsFile.close();

    QString combined = ExtensionManager::chromePolyfillFor(extId, /*isBackground=*/false) + "\n;\n" + jsCode;

    page->webView()->page()->runJavaScript(combined, QWebEngineScript::ApplicationWorld);
    return true;
}

void Browser::setupExtensionsButton() {
    ExtensionStore *store = new ExtensionStore(this);
    store->setAttribute(Qt::WA_DeleteOnClose);

    connect(store, &ExtensionStore::extensionInstallRequested, this,
            [this](const QString &zipPath, const QString &extId,
                   const QString &name, const QString &description,
                   const QString &version, const QString &author) {
                extensionManager->installExtension(zipPath, extId, name, description, version, author);

                auto *box = new QMessageBox(QMessageBox::Information, "NullA Browser",
                                            Localization::qget("extension_install_success"), QMessageBox::Ok, this);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->show();
                   });

    connect(store, &ExtensionStore::extensionUninstallRequested, this,
            [this](const QString &extId) {
                extensionManager->uninstallExtension(extId);

                auto *box = new QMessageBox(QMessageBox::Information, "NullA Browser",
                                            Localization::qget("extension_removed"), QMessageBox::Ok, this);
                box->setAttribute(Qt::WA_DeleteOnClose);
                box->show();
            });

    connect(store, &ExtensionStore::extensionToggleRequested, this,
            [this](const QString &extId, bool enabled) {
                extensionManager->setExtensionEnabled(extId, enabled);
            });

    store->exec();
}
