// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2026 ArtInChip Technology Co., Ltd.
 * Authors:  Huahui Mai <huahui.mai@artinchip.com>
 *
 * Hue/saturation/brightness/contrast to DE CCM matrix conversion.
 */

#include <linux/types.h>

#include "artinchip_disp_enhance.h"

#define Q16_SHIFT		16
#define Q16_ONE			65536LL
#define Q16_HALF		32768LL

#define CCM_COEF_BITS		12
#define CCM_COEF_MIN		(-(1 << (CCM_COEF_BITS - 1)))
#define CCM_COEF_MAX		((1 << (CCM_COEF_BITS - 1)) - 1)
#define CCM_COEF_MASK		((1 << CCM_COEF_BITS) - 1)

#define CCM_OFFSET_BITS		9
#define CCM_OFFSET_MIN		(-(1 << (CCM_OFFSET_BITS - 1)))
#define CCM_OFFSET_MAX		((1 << (CCM_OFFSET_BITS - 1)) - 1)
#define CCM_OFFSET_MASK		((1 << CCM_OFFSET_BITS) - 1)

/* P1 = Y2R * diag(0, 1, 1) * R2Y, Q16 */
static const s32 p_chroma_q16[3][3] = {
	{ 51603, -46875, -4728 },
	{ -13931, 18664, -4732 },
	{ -13936, -46869, 60805 },
};

/* P2 = Y2R * [0 0 0; 0 0 1; 0 -1 0] * R2Y, Q16 */
static const s32 p_rotate_q16[3][3] = {
	{ 11827, 39776, -51603 },
	{ -9652, -6248, 15901 },
	{ 60805, -55234, -5571 },
};

/* sin(x) in Q16 for 0..90 degrees */
static const s32 sin_q16[91] = {
	0, 1144, 2287, 3430, 4572, 5712, 6850, 7987, 9121, 10252,
	11380, 12505, 13626, 14742, 15855, 16962, 18064, 19161, 20252, 21336,
	22415, 23486, 24550, 25607, 26656, 27697, 28729, 29753, 30767, 31772,
	32768, 33754, 34729, 35693, 36647, 37590, 38521, 39441, 40348, 41243,
	42126, 42995, 43852, 44695, 45525, 46341, 47143, 47930, 48703, 49461,
	50203, 50931, 51643, 52339, 53020, 53684, 54332, 54963, 55578, 56175,
	56756, 57319, 57865, 58393, 58903, 59396, 59870, 60326, 60764, 61183,
	61584, 61966, 62328, 62672, 62997, 63303, 63589, 63856, 64104, 64332,
	64540, 64729, 64898, 65048, 65177, 65287, 65376, 65446, 65496, 65526,
	65536,
};

static s64 clamp_s64(s64 value, s64 min, s64 max)
{
	if (value < min)
		return min;
	if (value > max)
		return max;

	return value;
}

static s64 mul_q16(s64 a, s64 b)
{
	return (a * b + Q16_HALF) >> Q16_SHIFT;
}

static void hue_to_sin_cos(s32 hue, s64 *sinv, s64 *cosv)
{
	s32 angle = hue;
	s32 sin_sign = 1;
	s32 cos_sign = 1;

	if (angle < 0) {
		angle = -angle;
		sin_sign = -1;
	}

	if (angle > 90) {
		angle = 180 - angle;
		cos_sign = -1;
	}

	*sinv = sin_sign * sin_q16[angle];
	*cosv = cos_sign * sin_q16[90 - angle];
}

static u32 encode_coef(s64 value)
{
	return (u32)clamp_s64(value, CCM_COEF_MIN, CCM_COEF_MAX) &
	       CCM_COEF_MASK;
}

static u32 encode_offset(s64 value)
{
	return (u32)clamp_s64(value, CCM_OFFSET_MIN, CCM_OFFSET_MAX) &
	       CCM_OFFSET_MASK;
}

bool artinchip_disp_enhance_is_neutral(const struct artinchip_disp_enhance *enhance)
{
	return !enhance->hue && !enhance->saturation &&
	       !enhance->brightness && !enhance->contrast;
}

void artinchip_disp_enhance_matrix(const struct artinchip_disp_enhance *enhance,
				   u32 ccm[CCM_COEF_NUM])
{
	s64 k, gain, bright, sinv, cosv;
	s64 sc, ss, chroma_w, rotate_w;
	s64 matrix[3][3];
	s64 offset;
	int i, j;

	if (artinchip_disp_enhance_is_neutral(enhance)) {
		for (i = 0; i < 3; i++) {
			for (j = 0; j < 3; j++)
				ccm[i * 4 + j] = (i == j) ? 256 : 0;
			ccm[i * 4 + 3] = 0;
		}
		return;
	}

	k = Q16_ONE + (s64)enhance->contrast * Q16_ONE / 200;
	gain = Q16_ONE + (s64)enhance->saturation * Q16_ONE / 100;
	bright = (s64)enhance->brightness * Q16_ONE / 100;

	hue_to_sin_cos(enhance->hue, &sinv, &cosv);

	sc = mul_q16(gain, cosv);
	ss = mul_q16(gain, sinv);
	chroma_w = mul_q16(k, sc) - k;
	rotate_w = mul_q16(k, ss);

	for (i = 0; i < 3; i++) {
		for (j = 0; j < 3; j++)
			matrix[i][j] = mul_q16(chroma_w, p_chroma_q16[i][j]) +
				       mul_q16(rotate_w, p_rotate_q16[i][j]);
		matrix[i][i] += k;
	}

	/* Q16 pixel units, identical for the three channels */
	offset = bright * 256 + 16 * (Q16_ONE - k);

	for (i = 0; i < 3; i++) {
		for (j = 0; j < 3; j++)
			ccm[i * 4 + j] = encode_coef((matrix[i][j] + 128) >> 8);

		ccm[i * 4 + 3] = encode_offset((offset + Q16_HALF) >> Q16_SHIFT);
	}
}
