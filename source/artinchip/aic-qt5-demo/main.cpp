/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDebug>
#include <QDir>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QScreen>
#include <QTimer>

#include "app/mainwindow.h"
#include "services/videoservice.h"
#include "services/wifiservice.h"
#include "app/pagetypes.h"
#include "theme/thememanager.h"

namespace {

QString appDir()
{
    const QByteArray env = qgetenv("AIC_QT5_DEMO_DIR");
    if (!env.isEmpty())
        return QString::fromLocal8Bit(env);
    return QStringLiteral("/usr/local/aic-qt5-demo");
}

QStringList loadFonts(QApplication &app)
{
    const QString dir = appDir() + QStringLiteral("/fonts");
    const QStringList files = QDir(dir).entryList(QStringList() << "*.ttf",
                                                  QDir::Files);
    QStringList families;
    QString preferred;

    for (const QString &file : files) {
        const int id = QFontDatabase::addApplicationFont(
            dir + QLatin1Char('/') + file);
        if (id < 0)
            continue;

        const QStringList loaded = QFontDatabase::applicationFontFamilies(id);
        families += loaded;
        for (const QString &family : loaded) {
            if (family.contains(QStringLiteral("Lato")))
                preferred = family;
        }
    }

    if (preferred.isEmpty() && !families.isEmpty())
        preferred = families.first();

    if (!preferred.isEmpty()) {
        QFont font(preferred);
        font.setPixelSize(14);
        app.setFont(font);
    }

    return families;
}

} // namespace

int main(int argc, char *argv[])
{
    if (qgetenv("QT_QPA_PLATFORM").isEmpty())
        qputenv("QT_QPA_PLATFORM", "aicdisplay");

    QApplication app(argc, argv);

    // Timestamped diagnostics: the video pipeline issues are timing
    // sensitive, so every message carries millisecond wall time.
    qSetMessagePattern(QStringLiteral("%{time yyyy-MM-dd hh:mm:ss.zzz} %{message}"));

    // One-shot storyboard generation: AIC_QT5_DEMO_GEN_THUMBS=1 writes
    // media/thumbs/thumb_XX.jpg and exits.
    if (qEnvironmentVariableIsSet("AIC_QT5_DEMO_GEN_THUMBS")) {
        const QString mediaDir = appDir() + QStringLiteral("/media");
        VideoService service;
        const int count = service.generateThumbnails(
            mediaDir + QStringLiteral("/demo.mp4"),
            mediaDir + QStringLiteral("/thumbs"), 2000);
        qInfo() << "generated thumbnails:" << count;
        return count > 0 ? 0 : 1;
    }

    const QStringList families = loadFonts(app);

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("ArtInChip AIC1611 Qt5 showcase demo"));
    parser.addHelpOption();
    QCommandLineOption pageOption(
        QStringList() << QStringLiteral("p") << QStringLiteral("page"),
        QStringLiteral("Start on page <n> (0..%1).").arg(PageCount - 1),
        QStringLiteral("n"));
    parser.addOption(pageOption);
    parser.process(app);

    int page = PageHome;
    if (parser.isSet(pageOption)) {
        bool ok = false;
        const int requested = parser.value(pageOption).toInt(&ok);
        if (ok && requested >= 0 && requested < PageCount)
            page = requested;
    }

    ThemeManager::instance();

    MainWindow window;
    window.showPage(page);
    window.show();

    // Kicked off after a short delay, on its own thread (WifiService::start()).
    WifiService::instance().start();

    // Optional debug capture: AIC_QT5_DEMO_SHOT=<png> saves the window
    // once and exits, which keeps visual checks off the live framebuffer.
    const QString shotPath = QString::fromLocal8Bit(
        qgetenv("AIC_QT5_DEMO_SHOT"));
    if (!shotPath.isEmpty()) {
        const int delay = qEnvironmentVariableIntValue(
            "AIC_QT5_DEMO_SHOT_DELAY");
        QTimer::singleShot(delay > 0 ? delay : 5000, &app,
                           [&window, shotPath]() {
            QImage image(window.size(), QImage::Format_RGB32);
            window.render(&image);
            const bool saved = image.save(shotPath);
            qDebug() << "capture" << image.size() << "saved" << saved
                     << shotPath;
            QCoreApplication::quit();
        });
    }

    QScreen *screen = QGuiApplication::primaryScreen();
    qDebug() << "==========================================";
    qDebug() << "aic-qt5-demo";
    qDebug() << "Qt runtime:" << qVersion()
             << "platform:" << QGuiApplication::platformName();
    qDebug() << "Screen:" << (screen ? screen->geometry() : QRect());
    qDebug() << "App dir:" << appDir();
    qDebug() << "Image formats:" << QImageReader::supportedImageFormats();
    qDebug() << "Fonts:" << families;
    qDebug() << "Theme:"
             << ThemeManager::themeName(ThemeManager::instance().theme());
    qDebug() << "==========================================";

    return app.exec();
}
