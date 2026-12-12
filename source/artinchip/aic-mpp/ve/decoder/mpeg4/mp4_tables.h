/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <xiaodong.zhao@artinchip.com>
 *  Desc: mpeg4 tables interface
 *
 */

#ifndef _MP4_TABLES_H_
#define _MP4_TABLES_H_

extern const unsigned int zig_zag_scan[64];
extern const unsigned int alternate_horizontal_scan[64];
extern const unsigned int alternate_vertical_scan[64];
extern const unsigned int intra_quant_matrix[64];
extern const unsigned int nonintra_quant_matrix[64];

extern const int DQtab[4];
extern const unsigned int msk[33];
extern const int roundtab[16];
extern const tab_type MCBPCtabIntra[32];
extern const tab_type MCBPCtabInter[256];
extern const tab_type CBPYtab[48];
extern const tab_type MVtab0[14];
extern const tab_type MVtab1[96];
extern const tab_type MVtab2[124];
extern const tab_type tableB16_1[112];
extern const tab_type tableB16_2[96];
extern const tab_type tableB16_3[120];
extern const tab_type tableB17_1[112];
extern const tab_type tableB17_2[96];
extern const tab_type tableB17_3[120];
extern const tab_type tableI2_1[112];
extern const tab_type tableI2_2[96];
extern const tab_type tableI2_3[120];

#endif
