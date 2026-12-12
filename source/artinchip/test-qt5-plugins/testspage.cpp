/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "testspage.h"
#include "testlabels.h"
#include "imagecache.h"
#include "testapp.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPaintEvent>
#include <QPixmap>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>

TestsPage::TestsPage(ImageCache &cache, QWidget *parent)
    : QWidget(parent)
    , m_cache(cache)
{
    // The window is translucent, so no one fills this page's background
    // but the page itself; the color bars below do not quite reach the
    // bottom edge, and that gap would show the layer underneath.
    setAutoFillBackground(true);

    QVBoxLayout *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(10, 10, 10, 10);
    mainLayout->setSpacing(8);

    m_infoLabel = new QLabel(this);
    m_infoLabel->setAlignment(Qt::AlignCenter);
    m_infoLabel->setStyleSheet(
        "QLabel { color: white; background-color: #222; padding: 10px; }");
    QFont f = m_infoLabel->font();
    f.setPointSize(14);
    f.setBold(true);
    m_infoLabel->setFont(f);
    mainLayout->addWidget(m_infoLabel);

    // Horizontal layout: ImageLabel (QImage) + QPixmap + rotate
    QHBoxLayout *imageRow = new QHBoxLayout;
    imageRow->setSpacing(8);

    m_imageLabel = new ImageLabel(this);
    m_imageLabel->setAlignment(Qt::AlignCenter);
    m_imageLabel->setMinimumSize(280, 240);
    m_imageLabel->setStyleSheet(
        "QLabel { background-color: #333; border: 4px solid red; }");
    imageRow->addWidget(m_imageLabel, 1);

    m_pixmapLabel = new QLabel(this);
    m_pixmapLabel->setAlignment(Qt::AlignCenter);
    m_pixmapLabel->setMinimumSize(280, 240);
    m_pixmapLabel->setToolTip("QPixmap→drawPixmap→GE2D bitblt");
    m_pixmapLabel->setText("QPixmap test");
    m_pixmapLabel->setStyleSheet(
        "QLabel { background-color: #333; border: 2px solid #666; "
        "color: #aaa; }");
    imageRow->addWidget(m_pixmapLabel, 1);

    m_rotateTopRight = new RotateLabel(this);
    m_rotateTopRight->setAlignment(Qt::AlignCenter);
    m_rotateTopRight->setMinimumSize(280, 240);
    m_rotateTopRight->setToolTip("auto-rotate +0.5 deg every 100ms via GE2D rotate");
    m_rotateTopRight->setText("flower rotate");
    m_rotateTopRight->setStyleSheet(
        "QLabel { background-color: #333; border: 2px solid #666; "
        "color: #aaa; }");
    imageRow->addWidget(m_rotateTopRight, 1);

    mainLayout->addLayout(imageRow, 1);

    // Scale test row: drawImage with different dst/src sizes
    QHBoxLayout *scaleRow = new QHBoxLayout;
    scaleRow->setSpacing(8);

    m_scaleLabel50 = new ScaleLabel(this);
    m_scaleLabel50->setAlignment(Qt::AlignCenter);
    m_scaleLabel50->setMinimumSize(200, 160);
    m_scaleLabel50->setToolTip("50% scale via drawImage(dstRect, srcRect)");
    m_scaleLabel50->setText("50% scale");
    m_scaleLabel50->setStyleSheet(
        "QLabel { background-color: #222; border: 2px solid #888; "
        "color: #aaa; }");
    scaleRow->addWidget(m_scaleLabel50);

    m_rotateBottomRight = new RotateLabel(this);
    m_rotateBottomRight->setAlignment(Qt::AlignCenter);
    m_rotateBottomRight->setMinimumSize(200, 160);
    m_rotateBottomRight->setToolTip("auto-rotate +0.5 deg every 100ms via GE2D rotate");
    m_rotateBottomRight->setText("pattern rotate");
    m_rotateBottomRight->setStyleSheet(
        "QLabel { background-color: #222; border: 2px solid #888; "
        "color: #aaa; }");
    scaleRow->addWidget(m_rotateBottomRight);

    mainLayout->addLayout(scaleRow, 1);

    // Path and gradient test row: bezier path fill + linear gradient fill
    QHBoxLayout *artvgRow = new QHBoxLayout;
    artvgRow->setSpacing(8);

    m_pathLabel = new PathLabel(this);
    m_pathLabel->setAlignment(Qt::AlignCenter);
    m_pathLabel->setMinimumSize(200, 160);
    m_pathLabel->setToolTip("heart path via artvg_draw_path");
    m_pathLabel->setStyleSheet(
        "QLabel { background-color: #222; border: 2px solid #888; }");
    artvgRow->addWidget(m_pathLabel);

    m_gradientLabel = new GradientLabel(this);
    m_gradientLabel->setAlignment(Qt::AlignCenter);
    m_gradientLabel->setMinimumSize(200, 160);
    m_gradientLabel->setToolTip("linear gradient via artvg_fill_gradient");
    m_gradientLabel->setText("gradient");
    m_gradientLabel->setStyleSheet(
        "QLabel { background-color: #222; border: 2px solid #888; "
        "color: #aaa; }");
    artvgRow->addWidget(m_gradientLabel);

    mainLayout->addLayout(artvgRow, 1);

    m_decodeLabel = new QLabel(this);
    m_decodeLabel->setAlignment(Qt::AlignCenter);
    m_decodeLabel->setStyleSheet(
        "QLabel { color: #0f0; background-color: #111; padding: 8px; }");
    f.setPointSize(12);
    f.setBold(false);
    m_decodeLabel->setFont(f);
    mainLayout->addWidget(m_decodeLabel);

    m_colorLabel = new QLabel(this);
    m_colorLabel->setAlignment(Qt::AlignCenter);
    m_colorLabel->setStyleSheet(
        "QLabel { color: white; background-color: #222; padding: 8px; }");
    f.setPointSize(12);
    m_colorLabel->setFont(f);
    m_colorLabel->setFixedHeight(40);
    mainLayout->addWidget(m_colorLabel);

    // Test: rounded-corners label — verifies canFillHardware fallback
    m_roundedLabel = new QLabel("Rounded corners test", this);
    m_roundedLabel->setAlignment(Qt::AlignCenter);
    m_roundedLabel->setMinimumHeight(40);
    m_roundedLabel->setStyleSheet(
        "QLabel { color: white; background-color: #444; "
        "padding: 8px; border-radius: 12px; }");
    f.setPointSize(12);
    m_roundedLabel->setFont(f);
    mainLayout->addWidget(m_roundedLabel);

    // Auto-cycle the slide show once a second.
    m_slideTimer = new QTimer(this);
    m_slideTimer->setInterval(1000);
    connect(m_slideTimer, &QTimer::timeout, this, &TestsPage::nextImage);

    // Auto-rotate: +0.5 degrees every 33 ms.
    m_rotTimer = new QTimer(this);
    m_rotTimer->setInterval(33);
    connect(m_rotTimer, &QTimer::timeout, this, [this]() {
        m_rotateAngle += 0.5;
        if (m_rotateAngle >= 360.0)
            m_rotateAngle -= 360.0;
        m_rotateTopRight->setQImage(m_rotateImgTop, m_rotateAngle);
        m_rotateBottomRight->setQImage(m_rotateImgBottom, m_rotateAngle);
    });
}

void TestsPage::loadImages()
{
    updateInfo();
    scanImages();

    if (m_imagePaths.isEmpty()) {
        m_decodeLabel->setText(QString("No images found in %1").arg(kImageDir));
    } else {
        m_currentIndex = 0;
        displayCurrentImage();
        m_slideTimer->start();
    }

    // Fixed images for the rotation test, shared with the slide show
    // cache (same files, decoded once).
    m_rotateImgTop = m_cache.load(kImageDir + QStringLiteral("flower.png"));
    m_rotateImgBottom = m_cache.load(kImageDir + QStringLiteral("test_pattern.png"));
    m_rotateTopRight->setQImage(m_rotateImgTop, 0);
    m_rotateBottomRight->setQImage(m_rotateImgBottom, 0);
    m_rotTimer->start();
}

void TestsPage::setActive(bool active)
{
    if (active) {
        if (!m_imagePaths.isEmpty())
            m_slideTimer->start();
        m_rotTimer->start();
    } else {
        m_slideTimer->stop();
        m_rotTimer->stop();
    }
}

void TestsPage::nextImage()
{
    if (m_imagePaths.isEmpty())
        return;
    m_currentIndex = (m_currentIndex + 1) % m_imagePaths.size();
    displayCurrentImage();
}

void TestsPage::prevImage()
{
    if (m_imagePaths.isEmpty())
        return;
    m_currentIndex = (m_currentIndex - 1 + m_imagePaths.size())
                     % m_imagePaths.size();
    displayCurrentImage();
}

void TestsPage::updateInfo()
{
    QString platform = QGuiApplication::platformName();
    QScreen *screen = QGuiApplication::primaryScreen();
    QSize sz = screen ? screen->size() : QSize(0, 0);
    int dpiX = screen ? screen->logicalDotsPerInchX() : 0;
    int dpiY = screen ? screen->logicalDotsPerInchY() : 0;

    m_infoLabel->setText(QString(
        "AIC Display QPA  |  Platform: %1  |  %2x%3  |  DPI: %4x%5"
    ).arg(platform).arg(sz.width()).arg(sz.height())
     .arg(dpiX).arg(dpiY));

    m_colorLabel->setText("Click: cycle color  |  Esc/Q: quit  |  "
                          "Left/Right: switch image");
}

void TestsPage::scanImages()
{
    QDir dir(kImageDir);
    if (!dir.exists()) {
        qWarning() << "Image directory not found:" << kImageDir;
        return;
    }

    QStringList filters;
    filters << "*.png" << "*.jpg" << "*.jpeg";
    QFileInfoList files = dir.entryInfoList(filters, QDir::Files,
                                             QDir::Name);
    for (const QFileInfo &fi : files) {
        // The six cube textures sit in the same directory but belong
        // to the cube page, which loads them by name. Keep them out
        // of the slide show.
        if (fi.fileName().startsWith(QLatin1String(kCubeFacePrefix)))
            continue;
        m_imagePaths.append(fi.absoluteFilePath());
    }

    qDebug() << "Found" << m_imagePaths.size() << "images in" << kImageDir;
}

void TestsPage::displayCurrentImage()
{
    if (m_currentIndex < 0 || m_currentIndex >= m_imagePaths.size())
        return;

    const QString &path = m_imagePaths[m_currentIndex];
    QFileInfo fi(path);
    qint64 fileSize = fi.size();
    if (verbose_debug())
        qDebug() << "Display image:" << path << "size:" << fileSize;

    QImage decoded = m_cache.load(path);
    if (decoded.isNull()) {
        m_decodeLabel->setText(QString("FAILED: %1").arg(fi.fileName()));
        return;
    }

    // Detect decode path (aicimage vs CPU)
    bool ok = false;
    int fd = decoded.text(QStringLiteral("AicDmaBuf")).toInt(&ok);
    QString decodePath = ok ? "MPP HARDWARE" : "CPU software";

    if (verbose_debug())
        qDebug() << "Image:" << decoded.width() << "x" << decoded.height()
                 << "fd:" << fd << "decode:" << decodePath;

    // Test 1: QImage direct path (ImageLabel → drawImage)
    m_imageLabel->setQImage(decoded);

    // Test 2: QPixmap path (QPixmap::fromImage → drawPixmap)
    m_pixmapLabel->setPixmap(QPixmap::fromImage(decoded));

    // Test 3: Scale test — drawImage with different dst/src rect
    m_scaleLabel50->setQImage(decoded, 0.5);

    m_decodeLabel->setText(QString(
        " [%1/%2] %3  |  %4x%5  |  %6 KB  |  Decode: %7"
    ).arg(m_currentIndex + 1).arg(m_imagePaths.size())
     .arg(fi.fileName()).arg(decoded.width())
     .arg(decoded.height())
     .arg(fileSize / 1024).arg(decodePath));
}

void TestsPage::paintEvent(QPaintEvent *ev)
{
    // Debug repaint granularity: full-window repaints vs partial.
    // The repaint strategy differs between the raster path and the
    // hardware engine, which decides whether overlapped sibling
    // widgets get repainted together.
    static int paintCount = 0;
    ++paintCount;
    if (verbose_debug()
        && (paintCount <= 5 || ev->rect() != rect())) {
        qDebug() << "paint rect:" << ev->rect()
                 << "full:" << (ev->rect() == rect());
    }
    // Layout is active on the first paint, geometries are final.
    // One qDebug() per widget: a single call would put every
    // geometry on one long line (qDebug() appends '\n' per call).
    if (paintCount == 1) {
        qDebug() << "geoms:";
        qDebug() << "  infoLabel" << m_infoLabel->geometry();
        qDebug() << "  imageLabel" << m_imageLabel->geometry();
        qDebug() << "  pixmapLabel" << m_pixmapLabel->geometry();
        qDebug() << "  rotateTopRight" << m_rotateTopRight->geometry();
        qDebug() << "  scaleLabel50" << m_scaleLabel50->geometry();
        qDebug() << "  rotateBottomRight" << m_rotateBottomRight->geometry();
        qDebug() << "  pathLabel" << m_pathLabel->geometry();
        qDebug() << "  gradientLabel" << m_gradientLabel->geometry();
    }

    QPainter p(this);
    int w = width(), h = height();
    QColor colors[] = {
        QColor(220, 0, 0), QColor(0, 180, 0),
        QColor(0, 0, 220), QColor(220, 220, 0),
    };
    int n = sizeof(colors) / sizeof(colors[0]);
    int barH = h / n;
    for (int i = 0; i < n; ++i)
        p.fillRect(0, i * barH, w, barH + 1, colors[i]);
}
