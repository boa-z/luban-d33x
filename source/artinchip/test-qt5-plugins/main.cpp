/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include <QApplication>
#include <QWidget>
#include <QWindow>
#include <QScreen>
#include <QKeyEvent>
#include <QDebug>
#include <QFont>
#include <QGuiApplication>
#include <QImageReader>
#include <QDir>
#include <QTimer>
#include <QFontDatabase>
#include <QStackedWidget>
#include <QCommandLineParser>
#include <QCommandLineOption>
#include <QVBoxLayout>

#include "compositingpage.h"
#include "cubepage.h"
#include "imagecache.h"
#include "testapp.h"
#include "testspage.h"

// Screen of the widget's window. The window handle only exists once the
// widget is shown; fall back to the primary screen before that.
static QScreen *windowScreen(const QWidget *w)
{
    if (w->windowHandle())
        return w->windowHandle()->screen();
    return QGuiApplication::primaryScreen();
}

// The rootfs has no system fonts; load the ttf files shipped with the
// test (installed by CMake next to the images) so text rendering can
// be verified everywhere. Returns the loaded family names.
static QStringList loadBundledFonts()
{
    QStringList families;
    const QStringList files = QDir(QString::fromLatin1(kFontDir))
                              .entryList(QStringList() << "*.ttf", QDir::Files);
    for (const QString &file : files) {
        int id = QFontDatabase::addApplicationFont(
                    QString::fromLatin1(kFontDir) + QLatin1Char('/') + file);
        if (id >= 0)
            families += QFontDatabase::applicationFontFamilies(id);
    }
    return families;
}

// The window shell: it hosts the two pages, switches between them and
// forwards the input they share. Everything a page needs to run lives in
// the page.
class TestWindow : public QWidget
{
    Q_OBJECT
public:
    TestWindow(QWidget *parent = nullptr) : QWidget(parent)
    {
        setWindowTitle("AIC Display Test");
        setFocusPolicy(Qt::StrongFocus);

        // The window paints no background of its own: Qt stops filling it
        // (the attribute also sets WA_NoSystemBackground) and leaves the
        // alpha of each pixel to whoever painted it. Every page therefore
        // fills its own background, except the compositing page, which
        // leaves it transparent on purpose so the layer below shows.
        setAttribute(Qt::WA_TranslucentBackground);

        m_testsPage = new TestsPage(m_imageCache, this);
        m_cubePage = new CubePage(m_imageCache, this);
        m_compositingPage = new CompositingPage(this);

        m_stack = new QStackedWidget(this);
        m_stack->addWidget(m_testsPage);        // page 0
        m_stack->addWidget(m_cubePage);         // page 1
        m_stack->addWidget(m_compositingPage);  // page 2

        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(m_stack);

        connect(m_stack, &QStackedWidget::currentChanged,
                this, &TestWindow::onPageChanged);

        // Default carousel; setPaging() refines it from the command line.
        m_carouselTimer = new QTimer(this);
        connect(m_carouselTimer, &QTimer::timeout, this, &TestWindow::nextPage);
        m_carouselTimer->start(kDefaultCarouselMs);

        // setCurrentIndex() only emits when the index actually changes, so
        // the initial page has to be announced by hand.
        m_stack->setCurrentIndex(0);
        onPageChanged(0);
    }

    // Cache mode and byte limit, shown in the startup banner.
    QString imageCacheInfo() const
    {
        return m_imageCache.isEnabled()
            ? QStringLiteral("enabled, limit %1 MB")
              .arg(m_imageCache.maxBytes() / (1024 * 1024))
            : QStringLiteral("disabled (decode on every switch)");
    }

    static constexpr int kDefaultCarouselMs = 5000;

    int pageCount() const { return m_stack->count(); }
    int currentPage() const { return m_stack->currentIndex(); }
    int carouselInterval() const { return m_carouselMs; }

    QString pageName(int index) const
    {
        if (index == m_stack->indexOf(m_cubePage))
            return QStringLiteral("cube");
        if (index == m_stack->indexOf(m_compositingPage))
            return QStringLiteral("compositing");
        return QStringLiteral("tests");
    }

    void setPage(int index)
    {
        if (index < 0 || index >= m_stack->count())
            return;
        m_stack->setCurrentIndex(index);
    }

    // 0 keeps the current page: used by --page, which pins the page unless
    // --carousel asks for the carousel explicitly.
    void setCarouselInterval(int ms)
    {
        m_carouselMs = ms;
        if (ms > 0)
            m_carouselTimer->start(ms);
        else
            m_carouselTimer->stop();
    }

    void setPaging(int page, int carouselMs)
    {
        setPage(page);
        setCarouselInterval(carouselMs);
    }

    // Cube page update rate, i.e. how often the cube is redrawn. The test
    // page keeps its own fixed 33 ms animation. The page owns the timer;
    // these only keep the knob addressable from main().
    int cubeFps() const { return m_cubePage->fps(); }

    void setCubeFps(int fps) { m_cubePage->setFps(fps); }

    // Compositing page: slide the white band or leave the page still.
    void setBand(bool on) { m_compositingPage->setBandEnabled(on); }

    void initContent()
    {
        m_testsPage->loadImages();
        m_cubePage->loadFaces(QString::fromLatin1(kImageDir));
    }

private slots:
    void nextPage()
    {
        setPage((m_stack->currentIndex() + 1) % m_stack->count());
    }

    void onPageChanged(int index)
    {
        QWidget *page = m_stack->widget(index);
        m_testsPage->setActive(page == m_testsPage);
        m_cubePage->setActive(page == m_cubePage);
        m_compositingPage->setActive(page == m_compositingPage);
    }

protected:
    void keyPressEvent(QKeyEvent *e) override
    {
        switch (e->key()) {
        case Qt::Key_Escape:
        case Qt::Key_Q:
            qApp->quit();
            break;
        case Qt::Key_Right:
            m_testsPage->nextImage();
            break;
        case Qt::Key_Left:
            m_testsPage->prevImage();
            break;
        default:
            break;
        }
    }

    void mousePressEvent(QMouseEvent *) override
    {
        // Click to cycle through images
        m_testsPage->nextImage();
    }

private:
    QStackedWidget *m_stack;
    TestsPage *m_testsPage;
    CubePage *m_cubePage;
    CompositingPage *m_compositingPage;
    QTimer *m_carouselTimer;
    int m_carouselMs = kDefaultCarouselMs;

    // when TEST_QT5_PLUGINS_IMAGE_CACHE=0 decodes on every switch.
    // The six 512x512 cube faces alone decode to 6 MB, so the limit has
    // to leave room for the slide show on top of them. Shared by both
    // pages, which is why the window owns it.
    ImageCache m_imageCache{ 16 * 1024 * 1024,
                             TEST_QT5_PLUGINS_IMAGE_CACHE != 0 };
};

int main(int argc, char *argv[])
{
    if (qgetenv("QT_QPA_PLATFORM").isEmpty())
        qputenv("QT_QPA_PLATFORM", "aicdisplay");

    QApplication app(argc, argv);

    // --page pins a page; --carousel sets (or re-enables) the interval.
    // Giving --page alone stops the automatic switching, which is what
    // looking at one page for a while needs.
    QCommandLineParser parser;
    parser.setApplicationDescription(
        "AIC Display QPA plugin test: page 0 is the original test layout, "
        "page 1 the projective cube on its own, page 2 the window's alpha "
        "over whatever is below it.");
    parser.addHelpOption();
    QCommandLineOption pageOpt(
        QStringList{QStringLiteral("p"), QStringLiteral("page")},
        QStringLiteral("Start on page <n> (0 = tests, 1 = cube, "
                       "2 = compositing). Disables the carousel unless "
                       "--carousel is given."),
        QStringLiteral("n"));
    QCommandLineOption carouselOpt(
        QStringList{QStringLiteral("c"), QStringLiteral("carousel")},
        QStringLiteral("Switch page every <sec> seconds, 0 to stay put "
                       "(default %1).")
            .arg(TestWindow::kDefaultCarouselMs / 1000),
        QStringLiteral("sec"));
    QCommandLineOption fpsOpt(
        QStringList{QStringLiteral("f"), QStringLiteral("fps")},
        QStringLiteral("Cube page update rate in frames per second, 1..%1 "
                       "(default %2). The rotation speed is unchanged.")
            .arg(CubePage::kMaxFps)
            .arg(CubePage::kDefaultFps),
        QStringLiteral("n"));
    QCommandLineOption bandOpt(
        QStringList{QStringLiteral("b"), QStringLiteral("band")},
        QStringLiteral("Compositing page: slide the white band (1, default) "
                       "or leave the page still (0)."),
        QStringLiteral("0|1"));
    parser.addOption(pageOpt);
    parser.addOption(carouselOpt);
    parser.addOption(fpsOpt);
    parser.addOption(bandOpt);
    parser.process(app);

    // Load the bundled fonts before any widget creates its font, and
    // use the first family as the application default.
    const QStringList families = loadBundledFonts();
    if (!families.isEmpty())
        app.setFont(QFont(families.first()));

    TestWindow w;
    w.resize(1024, 600);

    qDebug() << "==========================================";
    qDebug() << "AIC Display QPA Plugin Test";
    qDebug() << "Qt runtime version:    " << qVersion();
    qDebug() << "Qt compile-time version:" << QT_VERSION_STR;
    qDebug() << "Platform:" << QGuiApplication::platformName();
    qDebug() << "Image formats:" << QImageReader::supportedImageFormats();
    qDebug() << "Image dir:" << kImageDir;
    qDebug() << "Fonts:" << (families.isEmpty()
                             ? QStringLiteral("(none loaded)")
                             : families.join(", "));
    qDebug() << "Image cache:" << w.imageCacheInfo();
    qDebug() << "==========================================";

    w.initContent();   // Load images before first paint to avoid flash

    // Applied after initContent(): the page animations are started or
    // stopped again according to which page ends up current.
    {
        int page = 0;
        if (parser.isSet(pageOpt)) {
            bool ok = false;
            page = parser.value(pageOpt).toInt(&ok);
            if (!ok || page < 0 || page >= w.pageCount()) {
                qWarning() << "ignoring --page:" << parser.value(pageOpt)
                           << "(valid: 0.." << w.pageCount() - 1 << ")";
                page = 0;
            }
        }
        int carouselMs = w.carouselInterval();
        if (parser.isSet(carouselOpt)) {
            bool ok = false;
            const int sec = parser.value(carouselOpt).toInt(&ok);
            if (!ok || sec < 0) {
                qWarning() << "ignoring --carousel:" << parser.value(carouselOpt);
            } else {
                carouselMs = sec * 1000;
            }
        } else if (parser.isSet(pageOpt)) {
            carouselMs = 0;   // --page alone pins that page
        }
        if (parser.isSet(fpsOpt)) {
            bool ok = false;
            const int fps = parser.value(fpsOpt).toInt(&ok);
            if (!ok || fps < 1 || fps > CubePage::kMaxFps) {
                qWarning() << "ignoring --fps:" << parser.value(fpsOpt)
                           << "(valid: 1.." << CubePage::kMaxFps << ")";
            } else {
                w.setCubeFps(fps);
            }
        }
        bool band = true;
        if (parser.isSet(bandOpt)) {
            const QString v = parser.value(bandOpt);
            if (v != QLatin1String("0") && v != QLatin1String("1"))
                qWarning() << "ignoring --band:" << v << "(valid: 0 or 1)";
            else
                band = (v == QLatin1String("1"));
        }
        w.setBand(band);

        qDebug() << "Paging: page" << page << "(" << w.pageName(page) << ")"
                 << "carousel" << (carouselMs > 0
                                       ? QString("%1s").arg(carouselMs / 1000)
                                       : QString("off"))
                 << "cube fps" << w.cubeFps()
                 << "band" << (band ? "on" : "off");
        w.setPaging(page, carouselMs);
    }

    w.show();

    // Debug: verify the window actually covers the full screen. On the
    // QPA plugin the window position/size decide how much of the
    // framebuffer gets painted; anything smaller than the screen shows
    // as black around the window.
    QScreen *winScreen = windowScreen(&w);
    qDebug() << "window geometry:" << w.geometry()
             << "screen geometry:"
             << (winScreen ? winScreen->geometry() : QRect());

    return app.exec();
}

#include "main.moc"
