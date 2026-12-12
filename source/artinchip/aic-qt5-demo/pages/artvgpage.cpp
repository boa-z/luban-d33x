/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "artvgpage.h"

#include <QButtonGroup>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMatrix4x4>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QTransform>
#include <QVBoxLayout>
#include <QVector3D>
#include <QtMath>

#include <algorithm>
#include <cmath>

#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/glasspanel.h"

namespace {

constexpr int kFrameMs = 16;
constexpr float kCubeDist = 4.2f;
constexpr float kMinFaceCos = 0.02f;

// The two plate sizes the affine page draws at. The photos are loaded at
// exactly these, so the hardware samples them 1:1 and the animation only
// places them; drawAffine() draws rects of the same size, which is why
// the numbers live in one place.
const QSize kHeroSize(260, 190);
const QSize kThumbSize(154, 112);

// The demo modes, in the order the side panel lists them. The buttons and
// the description label both read from here, so dropping or adding a mode
// is one edit and the two cannot disagree. Each description names the
// ArtVG capabilities that mode's frames actually issue, so the panel says
// what the hardware is doing rather than only what the picture shows.
const char *const kModeLabels[] = { "路径与渐变", "仿射变换", "2.5D 立方体" };
const char *const kModeDescriptions[] = {
    "仿射变换缩放贴图 + Alpha 混合；渐变与发光在启动时烘焙成贴图。",
    "仿射变换（旋转 / 缩放 / 平移）+ 矢量路径填充（轨道环）。",
    "透视投影（投影 LUT）+ 矢量路径填充（渐变阴影）。",
};
constexpr int kModeCount = int(sizeof(kModeLabels) / sizeof(kModeLabels[0]));

struct Face {
    QVector3D v[4];
    QVector3D n;
};

const Face kFaces[6] = {
    { { { -1, -1,  1 }, {  1, -1,  1 }, {  1,  1,  1 }, { -1,  1,  1 } }, {  0,  0,  1 } },
    { { {  1, -1, -1 }, { -1, -1, -1 }, { -1,  1, -1 }, {  1,  1, -1 } }, {  0,  0, -1 } },
    { { {  1, -1,  1 }, {  1, -1, -1 }, {  1,  1, -1 }, {  1,  1,  1 } }, {  1,  0,  0 } },
    { { { -1, -1, -1 }, { -1, -1,  1 }, { -1,  1,  1 }, { -1,  1, -1 } }, { -1,  0,  0 } },
    { { { -1,  1,  1 }, {  1,  1,  1 }, {  1,  1, -1 }, { -1,  1, -1 } }, {  0,  1,  0 } },
    { { { -1, -1, -1 }, {  1, -1, -1 }, {  1, -1,  1 }, { -1, -1,  1 } }, {  0, -1,  0 } },
};

// A rect of |size| centred on the origin: the form drawImage() wants
// once the painter carries the placement transform.
QRectF centredRect(const QSize &size)
{
    return QRectF(-size.width() / 2.0, -size.height() / 2.0,
                  size.width(), size.height());
}

QString mediaDir()
{
    const QByteArray env = qgetenv("AIC_QT5_DEMO_DIR");
    return env.isEmpty()
        ? QStringLiteral("/usr/local/aic-qt5-demo/media")
        : QString::fromLocal8Bit(env) + QStringLiteral("/media");
}

QImage loadCircularPhoto(const QString &path, const QSize &size,
                         QString *decodePath = nullptr,
                         QSize *sourceSize = nullptr)
{
    QImage src(path);
    if (src.isNull())
        return QImage();

    if (sourceSize)
        *sourceSize = src.size();

    if (decodePath) {
        bool hardware = false;
        src.text(QStringLiteral("AicDmaBuf")).toInt(&hardware);
        *decodePath = hardware ? QStringLiteral("MPP HARDWARE")
                               : QStringLiteral("CPU software");
    }

    src = src.scaled(size, Qt::KeepAspectRatioByExpanding,
                     Qt::SmoothTransformation);
    src = src.copy((src.width() - size.width()) / 2,
                   (src.height() - size.height()) / 2,
                   size.width(), size.height());

    // The plate is drawn as a circle, so the opaque part is the largest
    // one that fits: the shorter side sets the diameter and the longer
    // one keeps its margins transparent. The photos are framed with that
    // circle in mind, so nothing of the subject falls outside it.
    QImage out(size, QImage::Format_ARGB32_Premultiplied);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath clip;
    const qreal diameter = qMin(size.width(), size.height());
    clip.addEllipse(QRectF((size.width() - diameter) / 2.0,
                           (size.height() - diameter) / 2.0,
                           diameter, diameter));
    painter.setClipPath(clip);
    painter.drawImage(0, 0, src);
    painter.end();

    return out;
}

/* Draws one cube face: gradient, checker tiles, a label and a baked lit
 * edge (stroked quads would fall back to the CPU rasterizer). */
QImage paintFaceTexture(int hue)
{
    QImage image(256, 256, QImage::Format_RGB32);
    QColor a = QColor::fromHsv(hue % 360, 190, 235);
    QColor b = QColor::fromHsv((hue + 55) % 360, 220, 110);

    QPainter p(&image);
    QLinearGradient gradient(0, 0, 256, 256);
    gradient.setColorAt(0.0, a);
    gradient.setColorAt(1.0, b);
    p.fillRect(image.rect(), gradient);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 38));
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 8; x++) {
            if ((x + y) % 2 == 0)
                p.drawRoundedRect(QRectF(x * 32 + 6, y * 32 + 6, 20, 20), 5, 5);
        }
    }

    QFont f = p.font();
    f.setPixelSize(34);
    f.setBold(true);
    p.setFont(f);
    p.setPen(QColor(255, 255, 255, 190));
    p.drawText(image.rect(), Qt::AlignCenter, QStringLiteral("AIC"));

    QPen edgePen(QColor(255, 255, 255, 84));
    edgePen.setWidthF(2.0);
    p.setPen(edgePen);
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(1, 1, 254, 254));
    p.end();

    return image;
}

/* Saves a generated image once and loads it back through the aicimage
 * plugin. The decoded QImage is DMA-BUF backed, which is what the ArtVG
 * engine needs to map an image on the hardware; a plain QImage would be
 * rasterized on the CPU on every frame. */
QImage hardwareImage(const QImage &plain, const QString &key)
{
    const QString dir = QDir::tempPath() +
                        QStringLiteral("/aic-qt5-demo-cache");
    const QString path = dir + QLatin1Char('/') + key +
                         QStringLiteral(".png");

    if (!QFile::exists(path)) {
        QDir().mkpath(dir);
        plain.save(path, "PNG");
    }

    const QImage cached(path);
    return cached.isNull() ? plain : cached;
}


/* Bakes one planet: true radial shading, atmosphere halo, rim light and a
 * soft specular. Drawn once into an image because an antialiased path fill
 * lands premultiplied in the straight-ARGB window buffer and shows a black
 * rim around the shape. */
QImage paintPlanet(const QColor &color, const QColor &tint, int size)
{
    QImage img(size, size, QImage::Format_ARGB32);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);

    const QPointF center(size * 0.5, size * 0.5);
    const qreal radius = size * 0.40;

    // Barely-there atmosphere.
    {
        QRadialGradient halo(center, radius * 1.06);
        QColor core = color;
        QColor edge = color;
        core.setAlpha(9);
        edge.setAlpha(0);
        halo.setColorAt(0.88, core);
        halo.setColorAt(1.0, edge);
        p.setBrush(halo);
        p.drawEllipse(center, radius * 1.06, radius * 1.06);
    }

    /* A dense HSV ramp: saturation stays high through the mid tones, the
     * hue drifts only in the shadow, and the value falls off smoothly.
     * Many closely spaced stops keep the transition band-free. */
    {
        const QPointF light = center + QPointF(-radius * 0.32, -radius * 0.34);
        QRadialGradient body(light, radius * 1.45);

        int baseH = 200;
        int baseS = 200;
        int baseV = 200;
        int tintH = baseH;
        int tintS = baseS;
        int tintV = baseV;
        color.getHsv(&baseH, &baseS, &baseV);
        tint.getHsv(&tintH, &tintS, &tintV);
        if (baseH < 0)
            baseH = 200;
        if (tintH < 0)
            tintH = baseH;
        const int dh = ((tintH - baseH + 540) % 360) - 180;

        const int steps = 20;
        for (int i = 0; i <= steps; i++) {
            const qreal u = qreal(i) / steps;
            const qreal hueMix =
                qBound<qreal>(0.0, (u - 0.55) / 0.45, 1.0) * 0.30;
            const int h = (baseH + qRound(dh * hueMix) + 360) % 360;
            const int sat = qBound(0, qRound(baseS * (0.82 + 0.18 * (1.0 - u))),
                                   255);
            const int val = qBound(0, qRound(baseV * (0.99 - 0.56 * qPow(u, 1.15))),
                                   255);
            body.setColorAt(u, QColor::fromHsv(h, sat, val));
        }

        p.setBrush(body);
        p.drawEllipse(center, radius, radius);
    }

    // Tiny, soft specular.
    {
        const QPointF spark = center + QPointF(-radius * 0.38, -radius * 0.40);
        QRadialGradient dot(spark, radius * 0.06);
        QColor core(255, 255, 255);
        QColor edge(255, 255, 255);
        core.setAlpha(60);
        edge.setAlpha(0);
        dot.setColorAt(0.0, core);
        dot.setColorAt(0.1, core);
        dot.setColorAt(1.0, edge);
        p.setBrush(dot);
        p.drawEllipse(spark, radius * 0.06, radius * 0.045);
    }

    p.end();

    return img;
}

} // namespace

ArtCanvas::ArtCanvas(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_NoSystemBackground, true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAutoFillBackground(false);
    setMinimumSize(420, 320);

    m_texture = makeTexture(190);
    // Distinct hues per face (front/back/right/left/top/bottom) make the
    // cube read as a solid object from any angle.
    static const int kFaceHues[6] = { 265, 210, 195, 245, 42, 320 };
    for (int i = 0; i < 6; i++)
        m_faces.append(makeTexture(kFaceHues[i]));

    // Real photos for the affine demo, pre-scaled to the exact sizes the
    // animation draws and pre-masked so the hardware only samples them:
    // 260x190 for the hero plate and 154x112 for the orbit thumbnails
    // (a 112 px circle, which is what the orbit's clearance allows).
    // Rescaling a larger copy every frame skips source texels and makes
    // the pictures shimmer.
    //
    // Both sizes then go back through the aicimage decoder. The masked
    // copies are premultiplied QImages carrying no DMA-BUF tag, and the
    // paint engine rasterizes those on the CPU -- five times a frame, each
    // one draining the hardware queue before it writes. A decode round
    // trip hands the same pixels back tagged, which is what moves them
    // onto the hardware. The unmasked photos still back the self-test
    // page, which needs the Pixmap form, the decode path and the source
    // dimensions.
    for (int i = 1; i <= 6; i++) {
        const QString source = mediaDir() +
            QStringLiteral("/affine%1.jpg").arg(i);
        QString decodePath;
        QSize sourceSize;
        const QImage photo = loadCircularPhoto(source, kHeroSize,
                                               &decodePath, &sourceSize);
        if (photo.isNull())
            continue;

        // The round trip below caches its PNG on disk, and the cache is
        // keyed by name: without the source's own stamp in it, replacing
        // an image would keep serving the previous one until /tmp is
        // cleared.
        const QFileInfo info(source);
        const QString stamp = QStringLiteral("%1_%2")
            .arg(info.size()).arg(info.lastModified().toTime_t());

        const QImage thumb = photo.scaled(kThumbSize, Qt::IgnoreAspectRatio,
                                          Qt::SmoothTransformation);
        m_photos.append(hardwareImage(photo, QStringLiteral("photo%1_hero_%2")
                                                 .arg(i).arg(stamp)));
        m_thumbs.append(hardwareImage(thumb, QStringLiteral("photo%1_thumb_%2")
                                                 .arg(i).arg(stamp)));
        m_photoDecode.append(decodePath);
        m_photoSizes.append(sourceSize);
    }

    m_timer.setInterval(kFrameMs);
    // A coarse timer rounds its interval up to the system tick and drifts,
    // which shows up as a frame rate that never quite reaches the panel's.
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &ArtCanvas::tick);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged,
            this, [this]() {
                m_background = QImage();
                m_spaceBackground = QImage();
                update();
            });
    m_fpsTimer.start();
    m_timer.start();
}

void ArtCanvas::rebuildBackground()
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    const QSize s = size();
    if (s.isEmpty())
        return;

    m_background = QImage(s, QImage::Format_RGB32);
    QPainter painter(&m_background);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(m_background.rect(), p.bg1);

    const QRectF viewport(QPointF(0.5, 0.5),
                          QSizeF(s.width() - 1.0, s.height() - 1.0));
    QPainterPath clip;
    clip.addRoundedRect(viewport, 14, 14);
    painter.setClipPath(clip);

    QLinearGradient base(QPointF(0, 0), QPointF(s.width(), s.height()));
    base.setColorAt(0.0, p.bg2);
    base.setColorAt(0.55, p.bg1);
    base.setColorAt(1.0, p.bg0);
    painter.fillRect(viewport, base);

    // Soft glows. The backdrop is rebuilt only on resize, so software
    // radial gradients are affordable here while the animation keeps
    // drawing with linear gradients and filled paths only.
    QColor glow = p.accent2;
    glow.setAlpha(74);
    QRadialGradient purple(QPointF(s.width() * 0.76, s.height() * 0.2),
                           qMax(s.width(), s.height()) * 0.62);
    purple.setColorAt(0.0, glow);
    glow.setAlpha(0);
    purple.setColorAt(1.0, glow);
    painter.fillRect(viewport, purple);

    QColor glow2 = p.accent;
    glow2.setAlpha(54);
    QRadialGradient cyan(QPointF(s.width() * 0.12, s.height() * 0.94),
                         qMax(s.width(), s.height()) * 0.55);
    cyan.setColorAt(0.0, glow2);
    glow2.setAlpha(0);
    cyan.setColorAt(1.0, glow2);
    painter.fillRect(viewport, cyan);

    // Diagonal light bands.
    painter.save();
    painter.translate(s.width() * 0.5, s.height() * 0.5);
    painter.rotate(-22.0);
    const qreal span = qMax(s.width(), s.height()) * 1.7;
    for (int i = 0; i < 3; i++) {
        const QRectF band(-span * 0.5, -span * 0.5 + i * span * 0.36,
                          span, 40 + i * 30);
        QLinearGradient lg(band.topLeft(), band.topRight());
        QColor light = i == 1 ? p.accent2 : p.accent;
        light.setAlpha(9 + i * 5);
        QColor none = light;
        none.setAlpha(0);
        lg.setColorAt(0.0, none);
        lg.setColorAt(0.32, light);
        lg.setColorAt(0.68, light);
        lg.setColorAt(1.0, none);
        painter.fillRect(band, lg);
    }
    painter.restore();

    // Deterministic star field.
    quint32 seed = 0x2545F491u;
    painter.setPen(Qt::NoPen);
    for (int i = 0; i < 110; i++) {
        seed = seed * 1664525u + 1013904223u;
        const qreal x = (seed >> 8) % static_cast<quint32>(s.width());
        seed = seed * 1664525u + 1013904223u;
        const qreal y = (seed >> 8) % static_cast<quint32>(s.height());
        seed = seed * 1664525u + 1013904223u;
        QColor star = (seed & 1u) ? p.accent : p.accent2;
        star.setAlpha(24 + static_cast<int>((seed >> 4) % 96));
        painter.setBrush(star);
        const qreal radius = 0.7 + ((seed >> 12) % 100) / 70.0;
        painter.drawEllipse(QPointF(x, y), radius, radius);
    }

    // Frame is static as well: bake it into the backdrop.
    painter.setClipping(false);
    QPen border(p.border);
    border.setWidthF(1.0);
    painter.setPen(border);
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(viewport, 14, 14);
    painter.end();

    /* The backdrop is blitted every frame; keep it on the hardware path
     * like the cube faces. */
    /* The cache key carries the theme, otherwise the first bake would be
     * reused after a theme switch. */
    const int theme = int(ThemeManager::instance().theme());
    m_background = hardwareImage(
        m_background, QStringLiteral("bg_%1x%2_%3")
                          .arg(s.width()).arg(s.height()).arg(theme));
}

void ArtCanvas::rebuildSpaceBackground()
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    const QSize s = size();
    if (s.isEmpty())
        return;

    m_spaceBackground = QImage(s, QImage::Format_RGB32);
    QPainter painter(&m_spaceBackground);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(m_spaceBackground.rect(), p.bg1);

    const QRectF viewport(QPointF(0.5, 0.5),
                          QSizeF(s.width() - 1.0, s.height() - 1.0));
    QPainterPath clip;
    clip.addRoundedRect(viewport, 14, 14);
    painter.setClipPath(clip);

    // Deep-space gradient.
    QLinearGradient sky(0, 0, s.width() * 0.3, s.height());
    sky.setColorAt(0.0, QColor(0x04, 0x06, 0x12));
    sky.setColorAt(0.55, QColor(0x07, 0x0B, 0x1A));
    sky.setColorAt(1.0, QColor(0x0A, 0x10, 0x22));
    painter.fillRect(viewport, sky);

    // Nebulae. This backdrop is rebuilt only on resize/theme changes, so
    // software radial gradients are affordable here.
    struct Nebula {
        QColor color;
        QPointF center;
        qreal radius;
        int alpha;
    };
    const Nebula nebulae[3] = {
        { QColor(0x8B, 0x5C, 0xF6),
          QPointF(s.width() * 0.70, s.height() * 0.22),
          qMax(s.width(), s.height()) * 0.55, 74 },
        { QColor(0x22, 0xD3, 0xEE),
          QPointF(s.width() * 0.22, s.height() * 0.78),
          qMax(s.width(), s.height()) * 0.46, 44 },
        { QColor(0xFB, 0x71, 0x85),
          QPointF(s.width() * 0.60, s.height() * 0.88),
          qMax(s.width(), s.height()) * 0.34, 24 },
    };
    for (const Nebula &n : nebulae) {
        QRadialGradient g(n.center, n.radius);
        QColor core = n.color;
        QColor edge = n.color;
        core.setAlpha(n.alpha);
        edge.setAlpha(0);
        g.setColorAt(0.0, core);
        g.setColorAt(1.0, edge);
        painter.fillRect(viewport, g);
    }

    // Faint galactic band.
    painter.save();
    painter.translate(s.width() * 0.5, s.height() * 0.5);
    painter.rotate(-24.0);
    const qreal span = qMax(s.width(), s.height()) * 1.6;
    QLinearGradient band(0, -span * 0.16, 0, span * 0.16);
    QColor bandEdge(190, 205, 255);
    QColor bandMid(190, 205, 255);
    bandEdge.setAlpha(0);
    bandMid.setAlpha(9);
    band.setColorAt(0.0, bandEdge);
    band.setColorAt(0.5, bandMid);
    band.setColorAt(1.0, bandEdge);
    painter.fillRect(QRectF(-span, -span * 0.22, span * 2.0, span * 0.44),
                     band);
    painter.restore();

    // Star field with a few brighter, tinted stars.
    quint32 seed = 0x2545F491u ^ quint32(s.width() * 131 + s.height() * 17);
    painter.setPen(Qt::NoPen);
    for (int i = 0; i < 230; i++) {
        seed = seed * 1664525u + 1013904223u;
        const qreal x = (seed >> 8) % quint32(s.width());
        seed = seed * 1664525u + 1013904223u;
        const qreal y = (seed >> 8) % quint32(s.height());
        seed = seed * 1664525u + 1013904223u;
        const int pick = (seed >> 4) % 10;
        QColor star = pick == 0 ? QColor(255, 220, 170)
                    : pick < 3 ? QColor(180, 205, 255)
                               : QColor(255, 255, 255);
        star.setAlpha(30 + static_cast<int>((seed >> 10) % 150));
        painter.setBrush(star);
        const qreal radius = 0.5 + ((seed >> 12) % 100) / 90.0;
        painter.drawEllipse(QPointF(x, y), radius, radius);
    }

    for (int i = 0; i < 6; i++) {
        seed = seed * 1664525u + 1013904223u;
        const qreal x = (seed >> 8) % quint32(s.width());
        seed = seed * 1664525u + 1013904223u;
        const qreal y = (seed >> 8) % quint32(s.height());
        QRadialGradient halo(QPointF(x, y), 11);
        QColor core(200, 220, 255);
        QColor edge(200, 220, 255);
        core.setAlpha(46);
        edge.setAlpha(0);
        halo.setColorAt(0.0, core);
        halo.setColorAt(1.0, edge);
        painter.fillRect(QRectF(x - 11, y - 11, 22, 22), halo);
        painter.setBrush(QColor(255, 255, 255, 230));
        painter.drawEllipse(QPointF(x, y), 1.2, 1.2);
    }

    // Same frame as the shared backdrop.
    painter.setClipping(false);
    QPen border(p.border);
    border.setWidthF(1.0);
    painter.setPen(border);
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(viewport, 14, 14);
    painter.end();

    const int theme = int(ThemeManager::instance().theme());
    m_spaceBackground = hardwareImage(
        m_spaceBackground, QStringLiteral("space_%1x%2_%3")
                               .arg(s.width()).arg(s.height()).arg(theme));
}

QImage ArtCanvas::makeTexture(int hue) const
{
    return hardwareImage(paintFaceTexture(hue),
                         QStringLiteral("face_%1").arg(hue));
}

void ArtCanvas::setMode(Mode mode)
{
    if (m_mode == mode)
        return;

    m_mode = mode;
    m_phase = 0.0;
    update();
}

void ArtCanvas::setRunning(bool running)
{
    if (running) {
        // Open a fresh window, so the first readout covers frames painted
        // from here rather than the idle time before them.
        m_frames = 0;
        m_timer.start();
    } else {
        m_timer.stop();
    }
}

void ArtCanvas::tick()
{
    // The phase only ever grows. Folding it back at some round number
    // used to look tidy but cost the animations their continuity: a
    // sinusoid whose argument lands on anything but a whole turn at the
    // fold jumps, and one whose argument lands on a half turn keeps its
    // value while its slope flips, so the motion reverses on the spot.
    // A double carries the count for centuries, so there is nothing to
    // fold away.
    m_phase += 1.0;

    // Cube spin: step a couple of degrees each frame around the axis
    // assigned to the current time slice, so the spin keeps changing
    // direction while the pose stays continuous.
    static const QVector3D kAxes[] = {
        QVector3D(0, 1, 0),   // vertical
        QVector3D(1, 0, 0),   // horizontal
        QVector3D(1, 1, 0),   // 45-degree diagonal
        QVector3D(1, -1, 0),  // opposite diagonal
        QVector3D(1, 1, 1),   // space diagonal
        QVector3D(0, 1, 1),   // tilted depth axis
    };
    const int slice = static_cast<int>(m_phase / 90.0) % 6;
    const QQuaternion delta = QQuaternion::fromAxisAndAngle(
        kAxes[slice].normalized(), 1.2f);
    m_cubeRotation = (delta * m_cubeRotation).normalized();

    update();
}

void ArtCanvas::paintEvent(QPaintEvent *)
{
    const bool space = (m_mode == Mode::PathGradient);
    QImage &backdrop = space ? m_spaceBackground : m_background;
    if (backdrop.size() != size()) {
        if (space)
            rebuildSpaceBackground();
        else
            rebuildBackground();
    }

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.drawImage(0, 0, backdrop);

    /* No rounded painter clip here: a QPainterPath clip becomes a
     * multi-rect region, and the ArtVG engine only maps filled paths and
     * transformed images on the hardware with a single-rect clip, so
     * every animation would fall back to the CPU rasterizer. The cached
     * background already carries the rounded corners, and the animated
     * content stays inside the rounded area. */
    switch (m_mode) {
    case PathGradient: drawPathGradient(painter); break;
    case Affine:       drawAffine(painter); break;
    case Cube:         drawCube(painter); break;
    }

    // Count paints, not timer ticks: the two drift apart exactly when the
    // frame is too slow to make it to the screen, which is the case the
    // readout exists to expose.
    if (m_timer.isActive()) {
        // The timer doubles as the window's start: restarting it on the
        // first frame of a window leaves its elapsed time as the span the
        // frames counted below cover, so one member says both.
        if (m_frames == 0)
            m_fpsTimer.restart();
        m_frames++;

        // Rate the frames over the span they cover, from the first of the
        // window to this one -- that is what makes the count and the
        // divisor describe the same stretch. Dividing by the time until
        // the check happens to run instead charges the frames for part of
        // a frame they did not fill, and a 60 Hz panel then reads 58 or 62
        // depending on where inside the frame that moment landed.
        const qint64 span = m_fpsTimer.nsecsElapsed();
        if (m_frames > 2 && span >= 500000000LL) {
            const int fps = static_cast<int>(
                ((m_frames - 1) * 1000000000LL + span / 2) / span);
            m_frames = 0;
            emit fpsUpdated(fps);
        }
    }
}

void ArtCanvas::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_background = QImage();
    m_spaceBackground = QImage();
    update();
}

void ArtCanvas::drawPathGradient(QPainter &p)
{
    const Aic::Palette &palette = ThemeManager::instance().palette();
    const QRectF r = rect();
    const QPointF center = r.center();
    const qreal phase = qDegreesToRadians(m_phase * 1.2);
    const qreal minSide = qMin(r.width(), r.height());

    struct Orb {
        QColor color;
        QColor tint;
        qreal radius;
        qreal xAmp;
        qreal yAmp;
        qreal speed;
        qreal offset;
    };
    const Orb orbs[4] = {
        { palette.accent,  palette.accent2, 0.120, 0.30, 0.22, 0.8, 0.0 },
        { palette.accent2, palette.danger,  0.088, 0.26, 0.18, 1.1, 1.7 },
        { palette.danger,  palette.warning, 0.062, 0.33, 0.26, 0.7, 3.1 },
        { palette.warning, palette.danger,  0.050, 0.22, 0.30, 1.4, 4.4 },
    };

    if (m_planets.size() != 4) {
        m_planets.clear();
        for (int i = 0; i < 4; i++) {
            const QString key = QStringLiteral("planet10_%1_%2")
                                    .arg(orbs[i].color.name(),
                                         orbs[i].tint.name());
            m_planets.append(hardwareImage(
                paintPlanet(orbs[i].color, orbs[i].tint, 256), key));
        }
    }

    p.setPen(Qt::NoPen);
    for (int i = 0; i < 4; i++) {
        const Orb &o = orbs[i];
        const qreal rad = minSide * o.radius;
        const qreal t = phase * o.speed + o.offset;
        const qreal cx = center.x() + qCos(t) * r.width() * o.xAmp;
        const qreal cy = center.y() + qSin(t * 1.3) * r.height() * o.yAmp;

        p.drawImage(QRectF(cx - rad, cy - rad, rad * 2.0, rad * 2.0),
                    m_planets.at(i));
    }

    QFont f = font();
    f.setPixelSize(15);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(palette.text1);
    p.drawText(QRectF(18, 14, r.width() - 36, 22),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("Vector Paths + Linear Gradients"));
}

void ArtCanvas::drawAffine(QPainter &p)
{
    const Aic::Palette &palette = ThemeManager::instance().palette();
    const QRectF r = rect();
    const QPointF center = r.center();

    if (!m_photos.isEmpty()) {
        const int count = m_photos.size();

        // Thumbnail orbit. The path is an ellipse rather than a circle so
        // the vertical radius can stay short: the title owns the top of
        // the canvas and the hero takes the middle, which leaves the
        // thumbs 112 px of diameter and no more.
        p.setPen(Qt::NoPen);
        QColor ringColor = palette.accent;
        ringColor.setAlpha(22);
        QPainterPath ring;
        ring.setFillRule(Qt::OddEvenFill);
        ring.addEllipse(center, 243, 151);
        ring.addEllipse(center, 240, 148);
        p.setBrush(ringColor);
        p.drawPath(ring);

        // Each plate keeps its own photo. Rotating the set through the
        // frames read as the pictures flickering rather than as motion,
        // and the affine components are what this page is here to show.
        for (int i = 0; i < 4; i++) {
            const qreal t = qDegreesToRadians(m_phase * 0.55 + i * 90.0);
            const qreal x = center.x() + qCos(t) * 240;
            const qreal y = center.y() + qSin(t) * 148;
            p.save();
            p.translate(x, y);
            p.rotate(m_phase * 0.8 + i * 60.0);
            p.drawImage(centredRect(kThumbSize), m_thumbs.at((i + 1) % count));
            p.restore();
        }

        // Hero photo: all three affine components are clearly visible:
        // scale breathes between 0.62 and 1.00, translation sways ±34 px
        // horizontally, and rotation rocks ±6°.
        const qreal pulse = 0.62 +
            0.38 * (0.5 + 0.5 * qSin(qDegreesToRadians(m_phase * 1.2)));
        const qreal sway = 34.0 * qSin(qDegreesToRadians(m_phase * 0.5));
        p.save();
        p.translate(center.x() + sway, center.y());
        p.rotate(6.0 * qSin(qDegreesToRadians(m_phase * 0.35)));
        p.scale(pulse, pulse);
        p.drawImage(centredRect(kHeroSize), m_photos.first());
        p.restore();
    } else {
        // Fallback when the media folder is not installed.
        p.setPen(Qt::NoPen);
        QColor ringColor = palette.accent;
        ringColor.setAlpha(34);
        QPainterPath ring;
        ring.setFillRule(Qt::OddEvenFill);
        ring.addEllipse(center, 132, 132);
        ring.addEllipse(center, 129, 129);
        p.setBrush(ringColor);
        p.drawPath(ring);

        QLinearGradient core(QPointF(center.x() - 22, center.y() - 22),
                             QPointF(center.x() + 22, center.y() + 22));
        core.setColorAt(0.0, palette.accent);
        core.setColorAt(1.0, palette.accent2);
        p.setBrush(core);
        p.drawEllipse(center, 15, 15);

        for (int i = 0; i < 5; i++) {
            for (int k = 2; k >= 0; k--) {
                p.save();
                p.translate(center);
                p.rotate(m_phase * 0.7 + i * 72.0 - k * 7.0);
                p.translate(0, -118);
                p.rotate(-m_phase * 1.4);
                const qreal scale = 0.55 +
                    0.18 * qSin(qDegreesToRadians(m_phase * 2 + i * 60));
                p.scale(scale, scale);
                p.setOpacity(k == 0 ? 0.88 : 0.2 - k * 0.06);
                p.drawImage(QRectF(-64, -64, 128, 128), m_texture);
                p.restore();
            }
        }
    }

    QFont f = font();
    f.setPixelSize(15);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(palette.text1);
    p.drawText(QRectF(18, 14, r.width() - 36, 22),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("Affine / Rotate / Scale / Translate"));
}

void ArtCanvas::drawCube(QPainter &p)
{
    const Aic::Palette &palette = ThemeManager::instance().palette();
    const QRectF r = rect();
    const QPointF center = r.center();
    const float focal = qMin(r.width(), r.height()) * 0.82f;

    // Pose accumulated frame by frame in tick(), so switching spin axes
    // never makes the cube jump.
    QMatrix4x4 rotation;
    rotation.rotate(m_cubeRotation);
    const QVector3D light = QVector3D(-0.4f, 0.5f, 0.77f).normalized();

    auto rotate = [&](const QVector3D &v) { return rotation * v; };

    struct Draw {
        qreal depth;
        int face;
        QVector3D normal;
        QPointF pt[4];
    };

    QVector<Draw> draws;
    for (int f = 0; f < 6; f++) {
        const QVector3D n = rotate(kFaces[f].n);
        const QVector3D v0 = rotate(kFaces[f].v[0]);
        const QVector3D toEye = QVector3D(0, 0, kCubeDist) - v0;
        if (QVector3D::dotProduct(n, toEye) <= 0)
            continue;
        if (QVector3D::dotProduct(n, toEye.normalized()) < kMinFaceCos)
            continue;

        Draw d;
        d.face = f;
        d.normal = n;
        d.depth = 0;
        bool ok = true;
        for (int i = 0; i < 4; i++) {
            const QVector3D v = rotate(kFaces[f].v[i]);
            const qreal w = kCubeDist - v.z();
            if (w < 0.2) {
                ok = false;
                break;
            }
            d.pt[i] = QPointF(center.x() + focal * v.x() / w,
                              center.y() - focal * v.y() / w);
            d.depth += w;
        }
        if (ok)
            draws.append(d);
    }

    std::sort(draws.begin(), draws.end(),
              [](const Draw &a, const Draw &b) {
                  return a.depth > b.depth;
              });

    // Soft ground shadow under the cube.
    const qreal minSide = qMin(r.width(), r.height());
    const QRectF shadow(center.x() - minSide * 0.42,
                        center.y() + minSide * 0.26,
                        minSide * 0.84, minSide * 0.18);
    QLinearGradient shadowGradient(shadow.topLeft(), shadow.bottomLeft());
    QColor shadowColor(0, 0, 0);
    shadowColor.setAlpha(0);
    shadowGradient.setColorAt(0.0, shadowColor);
    shadowColor.setAlpha(96);
    shadowGradient.setColorAt(0.35, shadowColor);
    shadowColor.setAlpha(0);
    shadowGradient.setColorAt(1.0, shadowColor);
    /* drawEllipse always falls back to the CPU rasterizer; a filled path
     * goes through the hardware like any other gradient fill. */
    QPainterPath shadowPath;
    shadowPath.addEllipse(shadow);
    p.setPen(Qt::NoPen);
    p.setBrush(shadowGradient);
    p.drawPath(shadowPath);

    for (const Draw &d : draws) {
        const QImage &tex = m_faces.at(d.face);
        const QRectF src(0, 0, tex.width(), tex.height());
        QPolygonF srcQuad;
        srcQuad << src.topLeft() << src.topRight()
                << src.bottomRight() << src.bottomLeft();
        // Face vertices wind counter-clockwise seen from outside, which
        // flips vertically on screen: walk them backwards so the texture
        // stays upright.
        QPolygonF dstQuad;
        for (int i = 3; i >= 0; i--)
            dstQuad << d.pt[i];

        QTransform quad;
        if (!QTransform::quadToQuad(srcQuad, dstQuad, quad))
            continue;

        const float lambert = qMax(0.0f, QVector3D::dotProduct(d.normal, light));
        p.setOpacity(0.55 + 0.45 * lambert);
        p.setTransform(quad);
        p.drawImage(QRectF(0, 0, tex.width(), tex.height()), tex);
        p.setOpacity(1.0);
        p.resetTransform();
    }

    QFont f = font();
    f.setPixelSize(15);
    f.setWeight(QFont::DemiBold);
    p.setFont(f);
    p.setPen(palette.text1);
    p.drawText(QRectF(18, 14, r.width() - 36, 22),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("Projective 2.5D Cube (no GPU)"));
}

ArtVgPage::ArtVgPage(QWidget *parent)
    : PageBase(parent)
{
    const Aic::Palette &p = ThemeManager::instance().palette();

    QHBoxLayout *root = new QHBoxLayout(this);
    root->setContentsMargins(Aic::Metrics::PageMargin, Aic::Metrics::PageMargin,
                             Aic::Metrics::PageMargin, Aic::Metrics::PageMargin);
    root->setSpacing(Aic::Metrics::Gap);

    m_canvas = new ArtCanvas(this);
    root->addWidget(m_canvas, 1);

    GlassPanel *side = new GlassPanel(QStringLiteral("演示模式"), this);
    side->setFixedWidth(200);
    QVBoxLayout *sv = side->contentLayout();

    m_fps = new QLabel(QStringLiteral("-- FPS"), side);
    QFont fpsFont = m_fps->font();
    fpsFont.setPixelSize(30);
    fpsFont.setWeight(QFont::Bold);
    m_fps->setFont(fpsFont);
    m_fps->setStyleSheet(QStringLiteral("color:%1;").arg(p.accent.name()));
    sv->addWidget(m_fps);

    QButtonGroup *group = new QButtonGroup(this);
    group->setExclusive(true);

    m_description = new QLabel(QString::fromUtf8(kModeDescriptions[0]), side);
    m_description->setWordWrap(true);
    QFont descFont = m_description->font();
    descFont.setPixelSize(13);
    m_description->setFont(descFont);

    for (int i = 0; i < kModeCount; i++) {
        QPushButton *button = new QPushButton(QString::fromUtf8(kModeLabels[i]),
                                              side);
        button->setCheckable(true);
        button->setMinimumHeight(44);
        group->addButton(button, i);
        sv->addWidget(button);
        m_buttons.append(button);
    }
    m_buttons.first()->setChecked(true);

    /* Debug hook: AIC_QT5_DEMO_ARTVG_MODE=1..2 opens a mode directly. */
    const int initialMode = qEnvironmentVariableIntValue(
        "AIC_QT5_DEMO_ARTVG_MODE");
    if (initialMode > 0 && initialMode < m_buttons.size()) {
        m_buttons[initialMode]->setChecked(true);
        setMode(initialMode);
    }

    sv->addSpacing(6);
    sv->addWidget(m_description);

    // The part of every frame that no mode changes, so it is said once
    // rather than repeated in all three descriptions.
    QLabel *common = new QLabel(
        QStringLiteral("三种模式共有：背景按 1:1 位块拷贝下发；"
                       "标题文字 ArtVG 无硬件支持，走 CPU 回退。"), side);
    common->setWordWrap(true);
    QFont commonFont = common->font();
    commonFont.setPixelSize(12);
    common->setFont(commonFont);
    common->setStyleSheet(QStringLiteral("color:%1;").arg(p.text3.name()));
    sv->addSpacing(10);
    sv->addWidget(common);

    sv->addStretch();

    connect(group, QOverload<int>::of(&QButtonGroup::buttonClicked),
            this, &ArtVgPage::setMode);
    // The label repaints itself on a new text; repainting the page here
    // would redraw every widget on it twice a second for nothing.
    connect(m_canvas, &ArtCanvas::fpsUpdated, this, [this](int fps) {
        m_fps->setText(QStringLiteral("%1 FPS").arg(fps));
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged,
            this, [this, side, common]() {
                const Aic::Palette &pal = ThemeManager::instance().palette();
                m_fps->setStyleSheet(QStringLiteral("color:%1;")
                                         .arg(pal.accent.name()));
                common->setStyleSheet(QStringLiteral("color:%1;")
                                          .arg(pal.text3.name()));
                side->update();
            });
    connect(&ThemeManager::instance(), &ThemeManager::animationsChanged,
            m_canvas, &ArtCanvas::setRunning);

    root->addWidget(side);
}

QString ArtVgPage::title() const
{
    return QStringLiteral("ArtVG 图形实验室");
}

void ArtVgPage::onEnter()
{
    m_canvas->setRunning(ThemeManager::instance().animationsEnabled());
}

void ArtVgPage::onLeave()
{
    m_canvas->setRunning(false);
}

void ArtVgPage::setMode(int mode)
{
    m_canvas->setMode(static_cast<ArtCanvas::Mode>(mode));

    m_description->setText(QString::fromUtf8(kModeDescriptions[mode]));
    update();
}
