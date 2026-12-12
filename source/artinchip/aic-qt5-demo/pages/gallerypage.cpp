/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "gallerypage.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QFont>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QVBoxLayout>
#include <QVariantAnimation>

#include <functional>

#include "theme/thememanager.h"
#include "theme/tokens.h"
#include "widgets/pathicon.h"

namespace {

QString appDir()
{
    const QByteArray env = qgetenv("AIC_QT5_DEMO_DIR");
    if (!env.isEmpty())
        return QString::fromLocal8Bit(env);
    return QStringLiteral("/usr/local/aic-qt5-demo");
}

bool decodeImage(const QString &path, QImage &image, QString &decodePath,
                 qint64 &elapsedMs)
{
    QElapsedTimer timer;
    timer.start();

    QImageReader reader(path);
    image = reader.read();
    elapsedMs = timer.elapsed();
    if (image.isNull()) {
        qWarning() << "gallery: failed to decode" << path
                   << reader.errorString();
        return false;
    }

    bool ok = false;
    image.text(QStringLiteral("AicDmaBuf")).toInt(&ok);
    decodePath = ok ? QStringLiteral("MPP HARDWARE")
                    : QStringLiteral("CPU software");

    return true;
}

/*
 * Self-painted round arrow button. QIcon/QSS rendering of small glyphs
 * is not reliable here, so the circle and the arrow are drawn directly.
 */
class RoundIconButton : public QWidget
{
public:
    enum Glyph {
        Left,
        Right,
        Back,
    };

    explicit RoundIconButton(Glyph glyph, QWidget *parent = nullptr)
        : QWidget(parent)
        , m_glyph(glyph)
    {
        setFixedSize(44, 44);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setAutoFillBackground(false);
    }

    void setHandler(const std::function<void()> &handler)
    {
        m_handler = handler;
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const Aic::Palette &p = ThemeManager::instance().palette();

        if (m_glyph == Back) {
            // Same round overlay key as the media player's back control.
            const QRectF circle(0.5, 0.5, width() - 1.0, height() - 1.0);
            QColor border = p.border;
            border.setAlpha(55);
            QColor fill = p.card;
            fill.setAlpha(100);
            QColor glyph = p.text1;

            if (m_pressed) {
                fill = p.accent;
                fill.setAlpha(120);
                border = p.accent;
                glyph = p.ink;
            } else if (m_hover) {
                fill = p.cardHover;
                fill.setAlpha(120);
                border = p.border;
                border.setAlpha(100);
            }

            painter.setPen(QPen(border, 1.0));
            painter.setBrush(fill);
            painter.drawEllipse(circle);

            const int glyphSize = 20;
            painter.drawPixmap(
                QPointF(width() / 2.0 - glyphSize / 2.0,
                        height() / 2.0 - glyphSize / 2.0),
                PathIcon::pixmap(PathIcon::Back, glyphSize, glyph));
            return;
        }

        const QRectF circle(0.5, 0.5, width() - 1.0, height() - 1.0);
        painter.setPen(QPen(p.border, 1.0));
        QColor disc = m_hover ? p.cardHover : p.card;
        disc.setAlpha(m_hover ? 120 : 95);
        painter.setBrush(disc);
        painter.drawEllipse(circle);

        QPen pen(p.text1);
        pen.setWidthF(2.9);
        pen.setCapStyle(Qt::RoundCap);
        pen.setJoinStyle(Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);

        const qreal c = width() / 2.0;
        QPainterPath path;
        if (m_glyph == Left) {
            path.moveTo(c + 5.0, c - 7.0);
            path.lineTo(c - 5.0, c);
            path.lineTo(c + 5.0, c + 7.0);
        } else if (m_glyph == Right) {
            path.moveTo(c - 5.0, c - 7.0);
            path.lineTo(c + 5.0, c);
            path.lineTo(c - 5.0, c + 7.0);
        } else {
            path.moveTo(c + 4.5, c - 6.0);
            path.lineTo(c - 3.0, c);
            path.lineTo(c + 4.5, c + 6.0);
            path.moveTo(c - 2.0, c);
            path.lineTo(c + 8.0, c);
        }
        painter.drawPath(path);
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) {
            QWidget::mousePressEvent(event);
            return;
        }

        m_pressed = true;
        update();
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) {
            QWidget::mouseReleaseEvent(event);
            return;
        }

        if (m_pressed) {
            m_pressed = false;
            update();
            if (m_handler)
                m_handler();
        }
    }

    void enterEvent(QEvent *event) override
    {
        m_hover = true;
        update();
        QWidget::enterEvent(event);
    }

    void leaveEvent(QEvent *event) override
    {
        m_hover = false;
        m_pressed = false;
        update();
        QWidget::leaveEvent(event);
    }

private:
    Glyph m_glyph;
    bool m_hover = false;
    bool m_pressed = false;
    std::function<void()> m_handler;
};

} // namespace

ImageTile::ImageTile(int index, QWidget *parent)
    : QWidget(parent)
    , m_index(index)
{
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover, true);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setMinimumHeight(170);
}

void ImageTile::setImage(const QImage &image)
{
    m_image = image;
    update();
}

void ImageTile::paintEvent(QPaintEvent *)
{
    const Aic::Palette &p = ThemeManager::instance().palette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.fillRect(rect(), p.bg1);

    const QRectF r = QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75);
    QPainterPath card;
    card.addRoundedRect(r, 16, 16);
    painter.fillPath(card, m_pressed || m_hover ? p.cardHover : p.card);

    if (!m_image.isNull()) {
        painter.save();
        painter.setClipPath(card);

        const QImage scaled = m_image.scaled(r.size().toSize(),
                                             Qt::KeepAspectRatioByExpanding,
                                             Qt::SmoothTransformation);
        const QPointF offset(r.center().x() - scaled.width() / 2.0,
                             r.center().y() - scaled.height() / 2.0);
        painter.drawImage(offset, scaled);
        painter.restore();
    }

    QPen border(m_hover ? p.accent : p.border);
    border.setWidthF(m_hover ? 1.4 : 1.0);
    painter.strokePath(card, border);
}

void ImageTile::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_pressed = true;
        update();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void ImageTile::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const bool inside = rect().contains(event->pos());
        m_pressed = false;
        update();
        if (inside)
            emit clicked(m_index);
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void ImageTile::enterEvent(QEvent *event)
{
    m_hover = true;
    update();
    QWidget::enterEvent(event);
}

void ImageTile::leaveEvent(QEvent *event)
{
    m_hover = false;
    m_pressed = false;
    update();
    QWidget::leaveEvent(event);
}

ImageViewer::ImageViewer(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_NoSystemBackground, true);
    // Without this the viewer is not opaque as far as Qt is concerned
    // (qwidget.cpp, QWidgetPrivate::resolveOpaque: WA_OpaquePaintEvent,
    // an auto-fill background or being a window are the only ways in, and
    // this widget has none of them), so every one of its updates also
    // repaints the page and all six tiles underneath. Each tile rescales
    // its photo, which measured at ~20 ms -- six of those per viewer frame
    // is what made the swipe crawl. paintEvent fills the whole rect with
    // the backdrop colour before drawing the photos, so the claim holds.
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAutoFillBackground(false);
    hide();

    RoundIconButton *backButton = new RoundIconButton(
        RoundIconButton::Back, this);
    m_backButton = backButton;
    backButton->setHandler([this]() {
        hide();
        emit closed();
    });

    RoundIconButton *prevButton = new RoundIconButton(
        RoundIconButton::Left, this);
    m_prevButton = prevButton;
    prevButton->setHandler([this]() { switchPhoto(-1); });

    RoundIconButton *nextButton = new RoundIconButton(
        RoundIconButton::Right, this);
    m_nextButton = nextButton;
    nextButton->setHandler([this]() { switchPhoto(1); });
}

int GalleryPage::imageCount()
{
    return 6;
}

QString GalleryPage::imagePath(int index)
{
    return appDir() + QStringLiteral("/media/gallery%1.jpg").arg(index + 1);
}

void ImageViewer::showImage(int index)
{
    const int count = GalleryPage::imageCount();
    m_index = index;
    m_offset = 0.0;
    m_dragging = false;
    m_animating = false;
    m_slideDirection = 0;

    // Decode every photo once up front so switching never stalls on a
    // decode: six page-sized images cost about 12 MB.
    m_photos.clear();
    m_photos.reserve(count);
    for (int i = 0; i < count; i++)
        m_photos.append(loadPhoto(i));

    show();
    raise();
    m_backButton->raise();
    m_prevButton->raise();
    m_nextButton->raise();
    update();
}

QImage ImageViewer::loadPhoto(int index)
{
    QImageReader reader(GalleryPage::imagePath(index));
    const QImage image = reader.read();
    if (image.isNull())
        return QImage();

    // Normalise the format once so every frame is a plain 32-bit blit
    // instead of paying a conversion inside the paint path.
    return image.scaled(size(), Qt::KeepAspectRatio,
                        Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_RGB32);
}

void ImageViewer::switchPhoto(int direction)
{
    // Button-driven switches slide left to right for the next photo
    // (and right to left for the previous one), as requested.
    startSlide(direction, 0.0, false);
}

void ImageViewer::startSlide(int direction, qreal from, bool fromDrag)
{
    if (m_animating)
        return;

    m_animating = true;
    m_slideDirection = direction;

    qreal end = 0.0;
    if (fromDrag)
        end = (from < 0.0 ? -1.0 : 1.0) * width();
    else
        end = (direction > 0 ? 1.0 : -1.0) * width();

    QVariantAnimation *anim = new QVariantAnimation(this);
    anim->setStartValue(from);
    anim->setEndValue(end);
    // 60 ms only buys two or three frames at panel refresh rate, which
    // reads as a stutter; 120 ms lands fast and still looks continuous.
    anim->setDuration(fromDrag ? 120 : 300);
    anim->setEasingCurve(QEasingCurve::OutCubic);

    connect(anim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_offset = value.toReal();
                update();
            });
    connect(anim, &QVariantAnimation::finished, this,
            [this]() { finishSlide(); });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ImageViewer::finishSlide()
{
    m_animating = false;
    const int count = GalleryPage::imageCount();
    m_index = (m_index + (m_slideDirection > 0 ? 1 : count - 1)) % count;
    m_offset = 0.0;
    m_slideDirection = 0;
    update();
}

void ImageViewer::startBounceBack()
{
    if (m_animating)
        return;

    m_animating = true;

    QVariantAnimation *anim = new QVariantAnimation(this);
    anim->setStartValue(m_offset);
    anim->setEndValue(0.0);
    anim->setDuration(90);
    anim->setEasingCurve(QEasingCurve::OutCubic);

    connect(anim, &QVariantAnimation::valueChanged, this,
            [this](const QVariant &value) {
                m_offset = value.toReal();
                update();
            });
    connect(anim, &QVariantAnimation::finished, this, [this]() {
        m_animating = false;
        m_offset = 0.0;
        update();
    });
    anim->start(QAbstractAnimation::DeleteWhenStopped);
}

void ImageViewer::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    m_backButton->move(20, 20);
    m_prevButton->move(16, (height() - m_prevButton->height()) / 2);
    m_nextButton->move(width() - m_nextButton->width() - 16,
                       (height() - m_nextButton->height()) / 2);
}

void ImageViewer::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    // No smooth-pixmap hint anywhere here: on this hardware it falls back
    // to a software scaler and the settle animation drops frames. The
    // 0.92~1.0 zoom is subtle enough without it.
    painter.fillRect(rect(), ThemeManager::instance().palette().bg2);

    // Pure horizontal tracking: no zoom, so no background gap can open
    // between the two photos during the transition.
    auto drawPhoto = [&](const QImage &photo, qreal dx) {
        if (photo.isNull())
            return;

        const QRectF target((width() - photo.width()) / 2.0 + dx,
                            (height() - photo.height()) / 2.0,
                            photo.width(), photo.height());
        painter.drawImage(target, photo);
    };

    if (m_photos.isEmpty())
        return;

    const int count = m_photos.size();
    drawPhoto(m_photos.at(m_index % count), m_offset);

    // While animating, the incoming photo is the slide target; during a
    // drag it is whichever neighbour the offset points at.
    int neighborIndex = -1;
    qreal neighborDx = 0.0;
    if (m_animating) {
        neighborIndex = (m_index + (m_slideDirection > 0 ? 1 : count - 1))
                        % count;
        neighborDx = m_offset > 0.0 ? m_offset - width()
                                    : m_offset + width();
    } else if (m_offset > 0.0) {
        neighborIndex = (m_index + count - 1) % count;
        neighborDx = m_offset - width();
    } else if (m_offset < 0.0) {
        neighborIndex = (m_index + 1) % count;
        neighborDx = m_offset + width();
    }

    if (neighborIndex >= 0)
        drawPhoto(m_photos.at(neighborIndex), neighborDx);
}

void ImageViewer::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || m_animating) {
        QWidget::mousePressEvent(event);
        return;
    }

    m_dragging = true;
    m_pressX = event->pos().x();
    m_offset = 0.0;
}

void ImageViewer::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_dragging) {
        QWidget::mouseMoveEvent(event);
        return;
    }

    const qreal value = qBound(-qreal(width()),
                               qreal(event->pos().x() - m_pressX),
                               qreal(width()));
    if (qAbs(value - m_offset) < 1.0)
        return;

    m_offset = value;
    update();
}

void ImageViewer::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    if (!m_dragging) {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    m_dragging = false;
    const qreal threshold = qMax(60, width() / 6);

    if (m_offset <= -threshold)
        startSlide(1, m_offset, true);
    else if (m_offset >= threshold)
        startSlide(-1, m_offset, true);
    else
        startBounceBack();
}

GalleryPage::GalleryPage(QWidget *parent)
    : PageBase(parent)
{
    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(Aic::Metrics::PageMargin, Aic::Metrics::PageMargin,
                             Aic::Metrics::PageMargin, Aic::Metrics::PageMargin);
    root->setSpacing(12);

    QHBoxLayout *header = new QHBoxLayout;
    QLabel *title = new QLabel(QStringLiteral("硬件图库"), this);
    QFont titleFont = title->font();
    titleFont.setPixelSize(17);
    titleFont.setWeight(QFont::DemiBold);
    title->setFont(titleFont);

    QLabel *hint = new QLabel(QStringLiteral("点击查看大图"), this);
    QFont hintFont = hint->font();
    hintFont.setPixelSize(12);
    hint->setFont(hintFont);

    header->addWidget(title);
    header->addStretch();
    header->addWidget(hint);
    root->addLayout(header);

    QGridLayout *grid = new QGridLayout;
    grid->setSpacing(Aic::Metrics::Gap);
    for (int i = 0; i < imageCount(); i++) {
        ImageTile *tile = new ImageTile(i, this);
        connect(tile, &ImageTile::clicked, this, &GalleryPage::openViewer);
        grid->addWidget(tile, i / 3, i % 3);
        m_tiles.append(tile);
    }
    for (int i = 0; i < 3; i++)
        grid->setColumnStretch(i, 1);
    root->addLayout(grid, 1);

    m_viewer = new ImageViewer(this);
    connect(m_viewer, &ImageViewer::closed, this, [this]() {
        setFocus();
    });
}

QString GalleryPage::title() const
{
    return QStringLiteral("硬件图库");
}

void GalleryPage::onEnter()
{
    if (!m_loaded)
        loadImages();
}

void GalleryPage::onLeave()
{
    /* Hiding the page keeps a shown child widget shown, so an open photo
     * would still be sitting on top of the grid on the way back. */
    if (m_viewer)
        m_viewer->hide();
}

void GalleryPage::loadImages()
{
    m_loaded = true;

    for (int i = 0; i < m_tiles.size(); i++) {
        const QString path = imagePath(i);
        QImage image;
        QString decodePath;
        qint64 elapsed = 0;

        if (!decodeImage(path, image, decodePath, elapsed))
            continue;

        const QImage thumb = image.scaled(QRect(0, 0, 560, 340).size(),
                                          Qt::KeepAspectRatioByExpanding,
                                          Qt::SmoothTransformation);
        m_tiles[i]->setImage(thumb);
    }

    update();
}

void GalleryPage::openViewer(int index)
{
    m_viewer->setGeometry(rect());
    m_viewer->showImage(index);
    m_viewer->raise();
}
