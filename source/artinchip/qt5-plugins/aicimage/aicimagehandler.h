/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Authors:  Ning Fang <ning.fang@artinchip.com>
 */

#ifndef AICIMAGEHANDLER_H
#define AICIMAGEHANDLER_H

#include <QImageIOHandler>

class AicImageHandler : public QImageIOHandler
{
public:
    AicImageHandler();
    ~AicImageHandler() override;

    bool canRead() const override;
    bool read(QImage *image) override;

    static bool canRead(QIODevice *device);
};

#endif // AICIMAGEHANDLER_H
