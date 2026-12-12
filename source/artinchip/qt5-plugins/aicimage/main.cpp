/*
 * Copyright (C) 2024-2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#include "aicimagehandler.h"

#include <QImageIOPlugin>

/* Set to 1 to enable verbose debug output */
#define AICIMAGE_DEBUG_ENABLE 0
#if AICIMAGE_DEBUG_ENABLE
#define aicimage_debug qDebug
#else
#define aicimage_debug(fmt, ...) ((void)0)
#endif


class AicImagePlugin : public QImageIOPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QImageIOHandlerFactoryInterface" FILE "aicimage.json")

public:
    Capabilities capabilities(QIODevice *device,
                              const QByteArray &format) const override
    {
        aicimage_debug("AicImagePlugin: capabilities() format= %s",
                       format.constData());
        if (format == "jpg" || format == "jpeg" || format == "png") {
            aicimage_debug("AicImagePlugin: -> CanRead (format match)");
            return Capabilities(CanRead);
        }
        if (!format.isEmpty()) {
            aicimage_debug("AicImagePlugin: -> none (format not empty, no match)");
            return {};
        }
        if (!device || !device->isOpen()) {
            aicimage_debug("AicImagePlugin: -> none (no device)");
            return {};
        }
        bool ok = device->isReadable() && AicImageHandler::canRead(device);
        aicimage_debug("AicImagePlugin: -> %s", ok ? "CanRead" : "none");
        if (ok)
            return Capabilities(CanRead);
        return {};
    }

    QImageIOHandler *create(QIODevice *device,
                            const QByteArray &format) const override
    {
        QImageIOHandler *handler = new AicImageHandler;
        handler->setDevice(device);
        handler->setFormat(format);
        return handler;
    }
};

#include "main.moc"
