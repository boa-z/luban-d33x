/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright(c) 2024 ZhuHai AMPLORE Co.,Ltd. All rights reserved. */
/*
	* jy6311.c -- JY6311 ALSA SoC Audio driver
	*
	* The minimum Linux kernel version supported by this driver is Linux-3.18.
	*
	* Copyright (c) 2024 ZhuHai AMPLORE Ltd.
	*/

/* Includes ------------------------------------------------------------------*/
#include <linux/delay.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/version.h>
#include <linux/i2c.h>
#include <sound/soc.h>
#include <sound/tlv.h>
#include <sound/pcm_params.h>

#include "jy6311.h"

/************************************************ JY6311 Basic Operation Interface ************************************************/
/** @defgroup JY6311_Driver JY6311 Driver
		* @brief    JY6311 Driver for Linux ALSA
		* @{
		*/

/* Private Constants ---------------------------------------------------------*/
/* Private Macros ------------------------------------------------------------*/
/** @defgroup JY6311_Private_Macros JY6311 Private Macros
		* @brief    JY6311 Private Macros
		* @{
		*/

/**
		* @brief JY6311 DAC EQx Band Coff config macro function definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  x DAC EQ Band number, range in [1, 2, 3]
		* @param  array_cfg dac eq coff config array pointer
		*/
#define JY6311_DAC_EQx_BAND_COFF_CFG(regmap, x, array_cfg)\
	do {\
		__JY6311_DAC_EQ##x##_Coff_b0h_Set(\
			regmap, (uint8_t)((array_cfg)[0] >> 16));\
		__JY6311_DAC_EQ##x##_Coff_b0m_Set(\
			regmap, (uint8_t)((array_cfg)[0] >> 8));\
		__JY6311_DAC_EQ##x##_Coff_b0l_Set(regmap,\
		(uint8_t)(array_cfg)[0]);\
		__JY6311_DAC_EQ##x##_Coff_b1h_Set(\
			regmap, (uint8_t)((array_cfg)[1] >> 16));\
		__JY6311_DAC_EQ##x##_Coff_b1m_Set(\
			regmap, (uint8_t)((array_cfg)[1] >> 8));\
		__JY6311_DAC_EQ##x##_Coff_b1l_Set(regmap,\
		(uint8_t)(array_cfg)[1]);\
		__JY6311_DAC_EQ##x##_Coff_b2h_Set(\
			regmap, (uint8_t)((array_cfg)[2] >> 16));\
		__JY6311_DAC_EQ##x##_Coff_b2m_Set(\
			regmap, (uint8_t)((array_cfg)[2] >> 8));\
		__JY6311_DAC_EQ##x##_Coff_b2l_Set(regmap,\
		(uint8_t)(array_cfg)[2]);\
		__JY6311_DAC_EQ##x##_Coff_a1h_Set(\
			regmap, (uint8_t)((array_cfg)[3] >> 16));\
		__JY6311_DAC_EQ##x##_Coff_a1m_Set(\
			regmap, (uint8_t)((array_cfg)[3] >> 8));\
		__JY6311_DAC_EQ##x##_Coff_a1l_Set(regmap,\
		(uint8_t)(array_cfg)[3]);\
		__JY6311_DAC_EQ##x##_Coff_a2h_Set(\
			regmap, (uint8_t)((array_cfg)[4] >> 16));\
		__JY6311_DAC_EQ##x##_Coff_a2m_Set(\
			regmap, (uint8_t)((array_cfg)[4] >> 8));\
		__JY6311_DAC_EQ##x##_Coff_a2l_Set(regmap,\
		(uint8_t)(array_cfg)[4]);\
	} while (0)

/**
		* @}
		*/

/* Private Types -------------------------------------------------------------*/
/** @defgroup JY6311_Private_Types JY6311 Private Types
		* @brief    JY6311 Private Types
		* @{
		*/

enum {
	JY6311_SMP_OSR_ADC = 0, /*!< smp_osr_pll_out array idx ADC  */
	JY6311_SMP_OSR_DAC, /*!< smp_osr_pll_out array idx DAC  */
};

/**
		* @brief JY6311 PLL Divider factor struct definition
		* @note  FOUT = FIN * N / (M*P)
		*/
struct pll_div {
	uint32_t freq_in; /*!< PLL input frequence            */
	uint32_t freq_out; /*!< PLL output frequence           */
	uint16_t n; /*!< PLL feedback-div factor N      */
	uint8_t p; /*!< PLL pre-div factor P           */
	uint8_t m; /*!< PLL post-div factor M          */
	JY6311_PLLCpBiasCurrETypeDef cur; /*!< PLL cp bias current            */
};

/**
		* @brief JY6311 register value struct definition
		*/
struct reg_val {
	uint8_t reg; /*!< JY6311 register address        */
	uint8_t val; /*!< JY6311 register value          */
};

/**
		* @brief JY6311 DAC ramp time struct definition
		*/
struct dac_ramp_time {
	JY6311_DAC_OutChargeTimeETypeDef charge_time; /*!< Charging time      */
	JY6311_DAC_OutRampTimeETypeDef ramp_time; /*!< Ramp time          */
	uint16_t rampup_soft_dly; /*!< Rampup soft delay  */
	uint16_t rampdown_soft_dly; /*!< Rampdown soft delay*/
};

/**
		* @brief JY6311 sample rate to OSR and pll frequence out struct definition
		*/
struct smp_osr_pll_out {
	JY6311_UserSmpRateETypeDef smp; /*!< User sample rate in Hz         */
	JY6311_ADDA_OSRETypeDef osr; /*!< ADC/DAC OSR                    */
	uint32_t pll_out; /*!< PLL frequence out              */
};

/**
		* @}
		*/

/* Private Variables ---------------------------------------------------------*/
/** @defgroup JY6311_Private_Variables JY6311 Private Variables
		* @brief    JY6311 Private Variables
		* @{
		*/

/**
		* @brief JY6311 PLL Divider factor array definition
		* @note  FOUT = FIN * N / (M*P), N[1, 256], P[1, 32], M[2, 16] and must be even
		*/
static const struct pll_div jy6311_pll_div[] = {
	// 48k Series @6.144M
	{ 256000, 6144000, 240, 1, 10, JY6311_PLL_CP_BIAS_CURR_1uA },
	{ 512000, 6144000, 192, 1, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 768000, 6144000, 128, 1, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1024000, 6144000, 96, 1, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1536000, 6144000, 64, 1, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 2048000, 6144000, 96, 2, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 3072000, 6144000, 96, 3, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 4096000, 6144000, 96, 4, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 4608000, 6144000, 64, 3, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 6000000, 6144000, 256, 25, 10, JY6311_PLL_CP_BIAS_CURR_1uA },
	{ 12000000, 6144000, 256, 25, 20, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 13000000, 6144000, 121, 16, 16,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 6.1445M
	{ 15360000, 6144000, 64, 10, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 16000000, 6144000, 192, 25, 20, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 19200000, 6144000, 128, 25, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 19680000, 6144000, 118, 21, 18,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 6.1435M
	{ 24000000, 6144000, 128, 25, 20, JY6311_PLL_CP_BIAS_CURR_2uA },

	// 44.1k Series @5.6448M
	{ 705600, 5644800, 128, 1, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1058400, 5644800, 256, 3, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1411200, 5644800, 64, 1, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1587600, 5644800, 256, 3, 24, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 2116800, 5644800, 128, 3, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 2822400, 5644800, 96, 3, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 3175200, 5644800, 128, 3, 24, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 4233600, 5644800, 64, 3, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 6000000, 5644800, 254, 15, 18,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 5.6444M
	{ 12000000, 5644800, 143, 19, 16,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 5.6447M
	{ 13000000, 5644800, 198, 19, 24,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 5.6447M
	{ 15360000, 5644800, 147, 25, 16, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 16000000, 5644800, 163, 21, 22,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 5.645M
	{ 19200000, 5644800, 147, 25, 20, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 19680000, 5644800, 62, 12, 18,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 5.6489M

	// 48k Series @12.288M
	{ 512000, 12288000, 192, 1, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 768000, 12288000, 128, 1, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1024000, 12288000, 96, 1, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1536000, 12288000, 64, 1, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 2048000, 12288000, 96, 2, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 3072000, 12288000, 96, 3, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 4096000, 12288000, 96, 4, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 4608000, 12288000, 64, 3, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 6000000, 12288000, 213, 13, 8,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 12.28846M
	{ 12000000, 12288000, 256, 25, 10, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 13000000, 12288000, 121, 16, 8,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 12.289M
	{ 15360000, 12288000, 64, 10, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 16000000, 12288000, 192, 25, 10, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 19200000, 12288000, 128, 25, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 19680000, 12288000, 181, 29, 10,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 12.283M
	{ 24000000, 12288000, 128, 25, 10, JY6311_PLL_CP_BIAS_CURR_2uA },

	// 44.1k Series @11.2896M
	{ 705600, 11289600, 128, 1, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1058400, 11289600, 256, 3, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1411200, 11289600, 64, 1, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 1587600, 11289600, 256, 3, 12, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 2116800, 11289600, 128, 3, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 2822400, 11289600, 96, 3, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 3175200, 11289600, 128, 3, 12, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 4233600, 11289600, 64, 3, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 6000000, 11289600, 207, 11, 10,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 11.2909M
	{ 12000000, 11289600, 143, 19, 8,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 11.2895M
	{ 13000000, 11289600, 198, 19, 12,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 11.2895M
	{ 15360000, 11289600, 147, 25, 8, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 16000000, 11289600, 127, 15, 12,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 11.2889M
	{ 19200000, 11289600, 147, 25, 10, JY6311_PLL_CP_BIAS_CURR_2uA },
	{ 19680000, 11289600, 109, 19, 10,
		JY6311_PLL_CP_BIAS_CURR_2uA }, //out: 11.2901M
};

/**
		* @brief jy6311 all register defalut value array
		*/
static const struct reg_default jy6311_reg_defaults[] = {
	// Power and PLL control register
	{ JY6311_SRST, 0x00 },
	{ JY6311_PWR_CTRL1, 0x8c },
	{ JY6311_PWR_CTRL2, 0x48 },
	{ JY6311_PLL_CTRL, 0x48 },
	{ JY6311_PLL_CFG1, 0x00 },
	{ JY6311_PLL_CFG2, 0x01 },
	{ JY6311_PLL_CFG3, 0x00 },

	// Clock Control register
	{ JY6311_SYSCLK_CTRL, 0x00 },
	{ JY6311_MODCLK_EN, 0x00 },
	{ JY6311_ADDA_FS, 0x25 },
	{ JY6311_ADC_CLK_CTRL, 0x20 },
	{ JY6311_DAC_CLK_CTRL, 0x20 },

	// I2S Control register
	{ JY6311_I2S_CTRL, 0x00 },
	{ JY6311_I2S_FMT1, 0x00 },
	{ JY6311_I2S_FMT2, 0x3f },
	{ JY6311_I2S_FMT3, 0x05 },
	{ JY6311_I2S_TX_CTRL, 0x35 },
	{ JY6311_I2S_RX_CTRL, 0x05 },
	{ JY6311_I2S_TXM_CTRL, 0x11 },
	{ JY6311_I2S_RXM_CTRL, 0x01 },
	{ JY6311_I2S_PAD_CTRL, 0x80 },

	// ADC Digital control register
	{ JY6311_ADC_DIG_CTRL, 0x06 },
	{ JY6311_ADC_HPF_COEF, 0x00 },
	{ JY6311_ADC_DVC_CTRL, 0xbf },
	{ JY6311_ADC_SMUTE, 0x10 },

	// ADC EQ Control register
	{ JY6311_ADC_EQ_CTRL, 0x00 },
	{ JY6311_ADC_EQ1_b0_H, 0x00 },
	{ JY6311_ADC_EQ1_b0_M, 0x00 },
	{ JY6311_ADC_EQ1_b0_L, 0x00 },
	{ JY6311_ADC_EQ1_b1_H, 0x00 },
	{ JY6311_ADC_EQ1_b1_M, 0x00 },
	{ JY6311_ADC_EQ1_b1_L, 0x00 },
	{ JY6311_ADC_EQ1_b2_H, 0x00 },
	{ JY6311_ADC_EQ1_b2_M, 0x00 },
	{ JY6311_ADC_EQ1_b2_L, 0x00 },
	{ JY6311_ADC_EQ1_a1_H, 0x00 },
	{ JY6311_ADC_EQ1_a1_M, 0x00 },
	{ JY6311_ADC_EQ1_a1_L, 0x00 },
	{ JY6311_ADC_EQ1_a2_H, 0x00 },
	{ JY6311_ADC_EQ1_a2_M, 0x00 },
	{ JY6311_ADC_EQ1_a2_L, 0x00 },

	// ADC DRC Control register
	{ JY6311_ADC_DRC_CTRL, 0x02 },
	{ JY6311_ADC_PEAK_CTRL, 0x16 },
	{ JY6311_ADC_ATK_TIME, 0x27 },
	{ JY6311_ADC_DRC_THD1, 0x02 },
	{ JY6311_ADC_DRC_THD2, 0x0a },
	{ JY6311_ADC_DRC_THD3, 0x16 },
	{ JY6311_ADC_DRC_THD4, 0x0f },
	{ JY6311_ADC_DRC_SLP1, 0x72 },
	{ JY6311_ADC_DRC_SLP2, 0x70 },

	// DAC Digital control register
	{ JY6311_DAC_DIG_CTRL, 0x06 },
	{ JY6311_DAC_DVC_CTRL, 0xbf },
	{ JY6311_DAC_SMUTE, 0x10 },
	{ JY6311_DAC_DMIX_CTRL, 0x01 },

	// DAC EQ Control register
	{ JY6311_DAC_EQ_CTRL, 0x00 },
	{ JY6311_DAC_EQ1_b0_H, 0x00 },
	{ JY6311_DAC_EQ1_b0_M, 0x00 },
	{ JY6311_DAC_EQ1_b0_L, 0x00 },
	{ JY6311_DAC_EQ1_b1_H, 0x00 },
	{ JY6311_DAC_EQ1_b1_M, 0x00 },
	{ JY6311_DAC_EQ1_b1_L, 0x00 },
	{ JY6311_DAC_EQ1_b2_H, 0x00 },
	{ JY6311_DAC_EQ1_b2_M, 0x00 },
	{ JY6311_DAC_EQ1_b2_L, 0x00 },
	{ JY6311_DAC_EQ1_a1_H, 0x00 },
	{ JY6311_DAC_EQ1_a1_M, 0x00 },
	{ JY6311_DAC_EQ1_a1_L, 0x00 },
	{ JY6311_DAC_EQ1_a2_H, 0x00 },
	{ JY6311_DAC_EQ1_a2_M, 0x00 },
	{ JY6311_DAC_EQ1_a2_L, 0x00 },
	{ JY6311_DAC_EQ2_b0_H, 0x00 },
	{ JY6311_DAC_EQ2_b0_M, 0x00 },
	{ JY6311_DAC_EQ2_b0_L, 0x00 },
	{ JY6311_DAC_EQ2_b1_H, 0x00 },
	{ JY6311_DAC_EQ2_b1_M, 0x00 },
	{ JY6311_DAC_EQ2_b1_L, 0x00 },
	{ JY6311_DAC_EQ2_b2_H, 0x00 },
	{ JY6311_DAC_EQ2_b2_M, 0x00 },
	{ JY6311_DAC_EQ2_b2_L, 0x00 },
	{ JY6311_DAC_EQ2_a1_H, 0x00 },
	{ JY6311_DAC_EQ2_a1_M, 0x00 },
	{ JY6311_DAC_EQ2_a1_L, 0x00 },
	{ JY6311_DAC_EQ2_a2_H, 0x00 },
	{ JY6311_DAC_EQ2_a2_M, 0x00 },
	{ JY6311_DAC_EQ2_a2_L, 0x00 },
	{ JY6311_DAC_EQ3_b0_H, 0x00 },
	{ JY6311_DAC_EQ3_b0_M, 0x00 },
	{ JY6311_DAC_EQ3_b0_L, 0x00 },
	{ JY6311_DAC_EQ3_b1_H, 0x00 },
	{ JY6311_DAC_EQ3_b1_M, 0x00 },
	{ JY6311_DAC_EQ3_b1_L, 0x00 },
	{ JY6311_DAC_EQ3_b2_H, 0x00 },
	{ JY6311_DAC_EQ3_b2_M, 0x00 },
	{ JY6311_DAC_EQ3_b2_L, 0x00 },
	{ JY6311_DAC_EQ3_a1_H, 0x00 },
	{ JY6311_DAC_EQ3_a1_M, 0x00 },
	{ JY6311_DAC_EQ3_a1_L, 0x00 },
	{ JY6311_DAC_EQ3_a2_H, 0x00 },
	{ JY6311_DAC_EQ3_a2_M, 0x00 },
	{ JY6311_DAC_EQ3_a2_L, 0x00 },

	// DAC DRC Control register
	{ JY6311_DAC_DRC_CTRL, 0x02 },
	{ JY6311_DAC_PEAK_CTRL, 0x16 },
	{ JY6311_DAC_ATK_TIME, 0x27 },
	{ JY6311_DAC_DRC_THD1, 0x02 },
	{ JY6311_DAC_DRC_THD2, 0x0a },
	{ JY6311_DAC_DRC_THD3, 0x16 },
	{ JY6311_DAC_DRC_THD4, 0x0f },
	{ JY6311_DAC_DRC_SLP1, 0x72 },
	{ JY6311_DAC_DRC_SLP2, 0x70 },

	// ADC Analog Control register
	{ JY6311_ANA_ADC_CTRL1, 0x00 },
	{ JY6311_ANA_ADC_CTRL2, 0x29 },
	{ JY6311_ANA_ADC_CTRL3, 0xff },
	{ JY6311_ANA_ADC_TUNE1, 0x7e },
	{ JY6311_ANA_ADC_TUNE2, 0x5a },

	// DAC Analog Control register
	{ JY6311_ANA_DAC_CTRL1, 0x20 },
	{ JY6311_ANA_DAC_CTRL2, 0x93 },
	{ JY6311_ANA_DAC_CTRL, 0x03 },
	{ JY6311_ANA_DAC_CTRL3, 0x04 },
	{ JY6311_ANA_DAC_TUNE1, 0x50 },
	{ JY6311_ANA_DAC_TUNE2, 0xaa },

	// Debug Register
	{ JY6311_ADDA_DEBUG, 0x80 },
};

/**
		* @brief jy6311 ADC register optimize array
		*/
static const struct reg_val jy6311_adc_reg_optimize[2][2] = {
	// Normal
	{
		{ JY6311_ANA_ADC_TUNE1, 0x66 },
		{ JY6311_ANA_ADC_TUNE2, 0x52 },
	},

	// Double Speed
	{
		{ JY6311_ANA_ADC_TUNE1, 0x7f },
		{ JY6311_ANA_ADC_TUNE2, 0x7a },
	},
};

/**
		* @brief jy6311 DAC register optimize array
		*/
static const struct reg_val jy6311_dac_reg_optimize[2][1] = {
	// Normal
	{
		{ JY6311_ANA_DAC_TUNE2, 0x0c },
	},

	// Double Speed
	{
		{ JY6311_ANA_DAC_TUNE2, 0xae },
	},
};

/**
		* @brief jy6311 DAC output delay array
		*/
static const struct dac_ramp_time
	jy6311_dac_ramp_time[JY6311_DACOUT_DLY_LVL_NUMS] = {
		{ JY6311_DAC_OUT_CHARGE_TIME_128ms,
		JY6311_DAC_OUT_RAMP_TIME_256ms, 200, 384 },
		{ JY6311_DAC_OUT_CHARGE_TIME_256ms,
		JY6311_DAC_OUT_RAMP_TIME_512ms, 500, 650 },
		{ JY6311_DAC_OUT_CHARGE_TIME_768ms,
		JY6311_DAC_OUT_RAMP_TIME_256ms, 800, 650 },
		{ JY6311_DAC_OUT_CHARGE_TIME_1024ms,
		JY6311_DAC_OUT_RAMP_TIME_256ms, 1000, 650 },
	};

/**
		* @brief JY6311 sample rate to OSR and pll frequence out struct variables array definition
		*/
static const struct smp_osr_pll_out jy6311_smp_osr_pll_out[][2][13] = {
	// ADC
	{
		// Normal
		{
			{ JY6311_USER_SR_8K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_12K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_16K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_24K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_32K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_48K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_96K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_192K, JY6311_ADDA_OSR_32, 6144000 },
			{ JY6311_USER_SR_11025, JY6311_ADDA_OSR_64, 5644800 },
			{ JY6311_USER_SR_22050, JY6311_ADDA_OSR_64, 5644800 },
			{ JY6311_USER_SR_44100, JY6311_ADDA_OSR_64, 5644800 },
			{ JY6311_USER_SR_88200, JY6311_ADDA_OSR_64, 5644800 },
			{ JY6311_USER_SR_176400, JY6311_ADDA_OSR_32, 5644800 },
		},

		// Double Speed
		{
			{ JY6311_USER_SR_8K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_12K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_16K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_24K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_32K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_48K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_96K, JY6311_ADDA_OSR_64, 6144000 },
			{ JY6311_USER_SR_192K, JY6311_ADDA_OSR_32, 6144000 },
			{ JY6311_USER_SR_11025, JY6311_ADDA_OSR_128, 5644800 },
			{ JY6311_USER_SR_22050, JY6311_ADDA_OSR_128, 5644800 },
			{ JY6311_USER_SR_44100, JY6311_ADDA_OSR_128, 5644800 },
			{ JY6311_USER_SR_88200, JY6311_ADDA_OSR_64, 5644800 },
			{ JY6311_USER_SR_176400, JY6311_ADDA_OSR_32, 5644800 },
		},
	},

	// DAC
	{
		// Normal
		{
			{ JY6311_USER_SR_8K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_12K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_16K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_24K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_32K, JY6311_ADDA_OSR_128, 12288000 },
			{ JY6311_USER_SR_48K, JY6311_ADDA_OSR_128, 6144000 },
			{ JY6311_USER_SR_96K, JY6311_ADDA_OSR_128, 12288000 },
			{ JY6311_USER_SR_192K, JY6311_ADDA_OSR_64, 12288000 },
			{ JY6311_USER_SR_11025, JY6311_ADDA_OSR_128, 5644800 },
			{ JY6311_USER_SR_22050, JY6311_ADDA_OSR_128, 5644800 },
			{ JY6311_USER_SR_44100, JY6311_ADDA_OSR_128, 5644800 },
			{ JY6311_USER_SR_88200, JY6311_ADDA_OSR_128, 11289600 },
			{ JY6311_USER_SR_176400, JY6311_ADDA_OSR_64, 11289600 },
		},

		// Double Speed
		{
			{ JY6311_USER_SR_8K, JY6311_ADDA_OSR_256, 6144000 },
			{ JY6311_USER_SR_12K, JY6311_ADDA_OSR_256, 6144000 },
			{ JY6311_USER_SR_16K, JY6311_ADDA_OSR_256, 12288000 },
			{ JY6311_USER_SR_24K, JY6311_ADDA_OSR_256, 6144000 },
			{ JY6311_USER_SR_32K, JY6311_ADDA_OSR_128, 12288000 },
			{ JY6311_USER_SR_48K, JY6311_ADDA_OSR_256, 12288000 },
			{ JY6311_USER_SR_96K, JY6311_ADDA_OSR_128, 12288000 },
			{ JY6311_USER_SR_192K, JY6311_ADDA_OSR_64, 12288000 },
			{ JY6311_USER_SR_11025, JY6311_ADDA_OSR_256, 5644800 },
			{ JY6311_USER_SR_22050, JY6311_ADDA_OSR_256, 5644800 },
			{ JY6311_USER_SR_44100, JY6311_ADDA_OSR_256, 11289600 },
			{ JY6311_USER_SR_88200, JY6311_ADDA_OSR_128, 11289600 },
			{ JY6311_USER_SR_176400, JY6311_ADDA_OSR_64, 11289600 },
		},
	},
};

/**
		* @brief jy6311 adc/dac osr real value array
		*/
static const uint16_t jy6311_adda_osr[] = { 32, 64, 128, 256 };

/**
		* @brief jy6311 adc/dac DCLK and I2S BCLK divider real value array
		*/
static const uint8_t jy6311_adda_dclk_div[] = { 1, 2, 3, 4, 6, 8, 12, 16, 24 };

/**
		* @}
		*/

/* Private Function Prototypes -----------------------------------------------*/
/** @addtogroup JY6311_Private_Functions
		* @{
		*/
static uint8_t jy6311_smpRateToRegOrIdx(uint32_t rate, bool reg);
static JY6311_StatusETypeDef jy6311_pllCfg(struct regmap *regmap,
			JY6311_PLLCLKSrcETypeDef clk_src,
			uint32_t freq_in, uint32_t freq_out);
static void jy6311_play_start_internal(struct regmap *regmap,
							bool check_wait_rampup,
							bool lineout_only);
static void jy6311_play_stop_internal(struct regmap *regmap,
						bool check_wait_rampdown);
/**
		* @}
		*/

/* Exported Variables --------------------------------------------------------*/
/* Exported Functions --------------------------------------------------------*/
/** @defgroup JY6311_Exported_Functions JY6311 Exported Functions
		* @brief    JY6311 Exported Functions
		* @{
		*/

/** @defgroup JY6311_Exported_Functions_Group1 JY6311 I2C Read/Write Functions
		* @brief    JY6311 I2C Read/Write Functions
		* @{
		*/

/**
		* @brief  JY6311 I2C read byte
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address to read
		* @return register read value
		*/
static unsigned char jy6311_i2c_read_byte(struct regmap *regmap,
		unsigned char reg)
{
	unsigned int reg_val;
	regmap_read(regmap, reg, &reg_val);
	return reg_val;
}

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Functions_Group2 JY6311 Init and DeInit Functions
		* @brief    JY6311 Init and DeInit Functions
		* @{
		*/

/**
		* @brief  jy6311 init
		* @param  regmap JY6311 struct regmap pointer
		* @param  mod jy6311 init module select
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_init(struct regmap *regmap,
	JY6311_InitModETypeDef mod)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	if (mod == JY6311_INIT_MOD_NONE) {
		JY6311_LOG_D("Init module is None, nothing to do.");
		return JY6311_OK;
	}

	/* ADC Init */
	if (mod & JY6311_INIT_MOD_ADC) {
		// ADC Module Clock Enable
		__JY6311_ADC_ModClkAll_En(regmap);

		// MICBIAS Output Voltage Set and Enable
		//__JY6311_MicbiasVol_Set_And_En(regmap, JY6311_MICBIAS_VOL_2V5);
		__JY6311_MicbiasOutputVol_Set(regmap, JY6311_MICBIAS_VOL_2V5);
		/* [alsa]: MICBIAS Enable has been controlled by DAPM */
		//__JY6311_Micbias_En(regmap);

		// HPF Coff Config, general MIC can only ensure a frequency response above 100Hz
		__JY6311_ADC_HPF_Coff_Set(regmap, JY6311_ADC_HPF_COFF_70Hz);

		// ADC Delay Function set to 16ms
		__JY6311_ADC_DelayFunc_Set(regmap, JY6311_ADC_DELAY_FUNC_16ms);

		// Optimize Config
		__JY6311_ADC_SDM_Optimize_Set(regmap, 0x7);
	}

	/* DAC Init */
	if (mod & JY6311_INIT_MOD_DAC) {
		// DAC Module Clock Enable
		__JY6311_DAC_ModClkAll_En(regmap);

		// DAC Auto Mute Enable
		__JY6311_DAC_AutoMute_En(regmap);

		// DAC Dithering Amplitude Selection
		__JY6311_DAC_DitherAmp_Set(regmap,
			JY6311_DAC_DITHER_AMP_1_8LSB);

		// DAC Auto Ramp Anti-pop Optimize
		//__JY6311_DAC_AutoRamp_Optimize_Set(regmap, 0xc3);
		__JY6311_DAC_AntiPopRes_Set(regmap,
				JY6311_DAC_ANTI_POP_RES_2000ohm);
		// do it @component probe
		//__JY6311_DAC_OutRefTo_VREF(regmap);
		//__JY6311_DAC_RDAC_RampEnd_En(regmap);
		//__JY6311_DAC_OutChargeTime_Set(regmap, JY6311_DAC_OUT_CHARGE_TIME_1024ms);
		//__JY6311_DAC_OutRampTime_Set(regmap, JY6311_DAC_OUT_RAMP_TIME_256ms);
	}

	/* Common Init */ // do it @component probe
	//__JY6311_DMICDAT_Pad_Dis(regmap);
	//__JY6311_I2S_PadDrvLvl_Set(regmap, JY6311_PAD_DRV_LVL_0);

	/* ALDO Power On, and need to delay 10ms for ALDO output stable */
	//__JY6311_ALDO_En(regmap);
	//JY6311_DELAY_MS_USER(2);

	return JY6311_OK;
}

/**
		* @brief  jy6311 deinit
		* @param  regmap JY6311 struct regmap pointer
		* @param  mod jy6311 deinit module select
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_deinit(struct regmap *regmap,
			JY6311_InitModETypeDef mod)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	if (mod == JY6311_INIT_MOD_NONE) {
		JY6311_LOG_D("DeInit module is None, nothing to do.");
		return JY6311_OK;
	}

	/* ADC DeInit */
	if (mod & JY6311_INIT_MOD_ADC) {
		// MICBIAS Disable
		/* [alsa]: MICBIAS Enable has been controlled by DAPM */
		//__JY6311_Micbias_Dis(regmap);

		// ADC Module Clock Disable
		__JY6311_ADC_ModClkAll_Dis(regmap);
	}

	/* DAC DeInit */
	if (mod & JY6311_INIT_MOD_DAC) {
		// DAC Module Clock Disable
		__JY6311_DAC_ModClkAll_Dis(regmap);
	}

	/* Common DeInit */
	if (mod == JY6311_INIT_MOD_ADC_DAC) {
		// I2S Global Disable
		__JY6311_I2S_Global_Dis(regmap);

		// SYSCLK Disable
		__JY6311_SYSCLK_Dis(regmap);
	}

	return JY6311_OK;
}

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Functions_Group3 JY6311 Play and Record Functions
		* @brief    JY6311 Play and Record Functions
		* @{
		*/

/**
		* @brief  jy6311 play start
		* @param  regmap JY6311 struct regmap pointer
		*/
static void __maybe_unused jy6311_play_start(struct regmap *regmap)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// play start internal
	jy6311_play_start_internal(regmap, true, false);
}

/**
		* @brief  jy6311 play stop
		* @param  regmap JY6311 struct regmap pointer
		*/
static void __maybe_unused jy6311_play_stop(struct regmap *regmap)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// play stop internal
	jy6311_play_stop_internal(regmap, true);
}

/**
		* @brief  jy6311 record start
		* @param  regmap JY6311 struct regmap pointer
		*/
static void jy6311_record_start(struct regmap *regmap)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// ADC Analog Enable
	__JY6311_ADC_SDMConvPGA_En(regmap);

	// ADC Digital Enable
	__JY6311_ADC_Dig_En(regmap);

	// I2S Tx Enable
	__JY6311_I2S_Tx_En(regmap);
}

/**
		* @brief  jy6311 record stop
		* @param  regmap JY6311 struct regmap pointer
		*/
static void jy6311_record_stop(struct regmap *regmap)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// I2S Tx Disable
	__JY6311_I2S_Tx_Dis(regmap);

	// ADC Digital Disable
	__JY6311_ADC_Dig_Dis(regmap);

	// ADC Analog Disable
	__JY6311_ADC_SDMConvPGA_Dis(regmap);
}

/**
		* @brief  jy6311 play volume config
		* @param  regmap JY6311 struct regmap pointer
		* @param  vol jy6311 DAC digial volume
		* @note   vol range in [0x0, 0xff], which means [-95dB, 32dB], 0.5dB/Step, while 0 means Mute, 1 means -95dB;
		*         It's required to provide SYSCLK when calling this function to set the playback volumme.
		*/
static void jy6311_play_vol_cfg(struct regmap *regmap, uint8_t vol)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// DAC Digital volume config
	__JY6311_DAC_DigVol_Set(regmap, vol);
}

/**
		* @brief  jy6311 record volume config
		* @param  regmap JY6311 struct regmap pointer
		* @param  vol jy6311 ADC digial volume
		* @note   vol range in [0x0, 0xff], which means [-95dB, 32dB], 0.5dB/Step, while 0 means Mute, 1 means -95dB;
		*         It's required to provide SYSCLK when calling this function to set the record volumme.
		*/
static void __maybe_unused jy6311_record_vol_cfg(struct regmap *regmap,
	uint8_t vol)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// ADC Digital volume config
	__JY6311_ADC_DigVol_Set(regmap, vol);
}

/**
		* @brief  jy6311 record gain config
		* @param  regmap JY6311 struct regmap pointer
		* @param  gain jy6311 ADC analog gain
		*/
static void jy6311_record_gain_cfg(struct regmap *regmap,
			JY6311_ADC_PGAGainETypeDef gain)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// ADC PGA gain config
	__JY6311_ADC_PGAGain_Set(regmap, gain);
}

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Functions_Group4 JY6311 Common Config Functions
		* @brief    JY6311 Common Config Functions
		* @{
		*/

/**
		* @brief  jy6311 i2s config
		* @param  regmap JY6311 struct regmap pointer
		* @param  cfg jy6311 i2s config struct pointer
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_i2s_cfg(struct regmap *regmap,
				JY6311_I2SCfgTypeDef *cfg)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// Check cfg pointer to be valid
	if (cfg == NULL) {
		JY6311_LOG_E("I2S config pointer is NULL!\n");
		return JY6311_INVALID;
	}

	// I2S Global Disable first before config
	__JY6311_I2S_Global_Dis(regmap);

	// I2S Config
	__JY6311_I2S_Role_Set(regmap, cfg->role);
	__JY6311_I2S_Format_Set(regmap, cfg->fmt);
	//__JY6311_I2S_WordLen_Set(regmap, cfg->word_len);
	JY6311_FUNC_ALTER(cfg->lrck_invert,
		__JY6311_I2S_LRCK_Pol_Invert(regmap),
		__JY6311_I2S_LRCK_Pol_Normal(regmap));
	JY6311_FUNC_ALTER(cfg->bclk_invert,
		__JY6311_I2S_BCLK_Pol_Invert(regmap),
		__JY6311_I2S_BCLK_Pol_Normal(regmap));

	if (cfg->fmt == JY6311_I2S_FMT_LEFT_J) {
		__JY6311_I2S_Tx_Slot0Map_Set(regmap, JY6311_TX_SLOT_MAP_TXR);
		__JY6311_I2S_Tx_Slot1Map_Set(regmap, JY6311_TX_SLOT_MAP_TXL);
		__JY6311_I2S_Rx_LeftMap_Set(regmap, JY6311_I2S_RX_CH_MAP_SLOT1);
		__JY6311_I2S_Rx_RightMap_Set(regmap,
					JY6311_I2S_RX_CH_MAP_SLOT0);
	} else {
		__JY6311_I2S_Tx_Slot0Map_Set(regmap, JY6311_TX_SLOT_MAP_TXL);
		__JY6311_I2S_Tx_Slot1Map_Set(regmap, JY6311_TX_SLOT_MAP_TXR);
		__JY6311_I2S_Rx_LeftMap_Set(regmap, JY6311_I2S_RX_CH_MAP_SLOT0);
		__JY6311_I2S_Rx_RightMap_Set(regmap,
					JY6311_I2S_RX_CH_MAP_SLOT1);
	}

	// I2S Global Enable
	__JY6311_I2S_Global_En(regmap);

	return JY6311_OK;
}

/**
		* @brief  jy6311 i2s extend config
		* @param  regmap JY6311 struct regmap pointer
		* @param  chip_nums chip numbers
		* @param  chip_idx chip index
		* @note   i2s extend config is used for Mutil-Chips, single chip don't need to config.
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef
jy6311_i2s_ext_cfg(struct regmap *regmap, uint8_t chip_nums, uint8_t chip_idx)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// Check params config to be valid
	if (chip_nums <= 1) {
		JY6311_LOG_D("Single chip don't need to config i2s extend.\n");
		return JY6311_OK;
	}

	if (chip_nums > JY6311_CHIP_NUMS_MAX) {
		JY6311_LOG_E(
			"I2S extend config max support <%d> chips, while now is %d!\n",
			JY6311_CHIP_NUMS_MAX, chip_nums);
		return JY6311_INVALID;
	}

	if (chip_idx >= JY6311_CHIP_NUMS_MAX) {
		JY6311_LOG_E(
			"I2S extend config chip index <%d> must less than chip numbers <%d>!\n",
			chip_idx, JY6311_CHIP_NUMS_MAX);
		return JY6311_INVALID;
	}

	// I2S Extend Config
	__JY6311_I2S_Tx_SlotEn_Set(regmap, JY6311_BIT(chip_idx));
	__JY6311_I2S_Rx_MixerSrcEn_Set(regmap, JY6311_BIT(chip_idx));
	//__JY6311_I2S_Tx_SlotNums_Set(regmap, chip_nums);
	//__JY6311_I2S_Rx_SlotNums_Set(regmap, chip_nums);

	// Tx Last word and idle state config
	if (chip_nums > 1) {
		__JY6311_I2S_Tx_LastWordState_HiZ(regmap);
		__JY6311_I2S_Tx_IdleState_HiZ(regmap);
	} else {
		__JY6311_I2S_Tx_LastWordState_Normal(regmap);
		__JY6311_I2S_Tx_IdleState_Zero(regmap);
	}

	return JY6311_OK;
}

/**
		* @brief  jy6311 sysclk config
		* @param  regmap JY6311 struct regmap pointer
		* @param  cfg jy6311 sysclk config struct pointer
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_sysclk_cfg(struct regmap *regmap,
							JY6311_SysclkCfgTypeDef *cfg)
{
#define JY6311_DCLK_DIV_INVALID (0xff)
	uint32_t adc_multi_times, dac_multi_times;
	uint32_t sysclk_freq, i2s_lrck_freq;
	uint16_t adc_dclk_div_real, dac_dclk_div_real;
	uint8_t i, adc_smp_idx = 0, dac_smp_idx = 0, adc_osr_reg = 0,
			dac_osr_reg = 0;
	uint8_t i2s_bclk_div_real, adc_dclk_div_reg = JY6311_DCLK_DIV_INVALID,
			dac_dclk_div_reg = JY6311_DCLK_DIV_INVALID;

	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// Check cfg pointer to be valid
	if (cfg == NULL) {
		JY6311_LOG_E("SYSCLK config pointer is NULL!\n");
		return JY6311_INVALID;
	}

	// Check play and record sample rate to be valid
	if (cfg->play_smp_rate == JY6311_USER_SR_NONE &&
				cfg->rec_smp_rate == JY6311_USER_SR_NONE) {
		JY6311_LOG_E(
			"Both play_smp_rate[%d] and rec_smp_rate[%d] are config to JY6311_USER_SR_NONE!\n",
			cfg->play_smp_rate, cfg->rec_smp_rate);
		return JY6311_INVALID;
	}

	// Check play and record sample rate to be the same 48K/44.1K series
	if (cfg->play_smp_rate != JY6311_USER_SR_NONE &&
				cfg->rec_smp_rate != JY6311_USER_SR_NONE) {
		if (!(cfg->play_smp_rate % 1000) ^
				!(cfg->rec_smp_rate % 1000)) {
			JY6311_LOG_E(
				"play_smp_rate[%d] and rec_smp_rate[%d] isn't the same 48K/44.1K series!\n",
				cfg->play_smp_rate, cfg->rec_smp_rate);
			return JY6311_INVALID;
		}
	}

	// SYSCLK Disable first before config
	__JY6311_SYSCLK_Dis(regmap);

	// Calc DAC DCLK Div without PLL if possible
	if (cfg->play_smp_rate != JY6311_USER_SR_NONE) {
		// Decide DAC OSR
		dac_smp_idx =
			jy6311_smpRateToRegOrIdx(cfg->play_smp_rate, false);
		dac_osr_reg =
			jy6311_smp_osr_pll_out[JY6311_SMP_OSR_DAC]
						[cfg->work_mode][dac_smp_idx]
						.osr;

		if (!(cfg->extclk_freq % cfg->play_smp_rate)) {
			dac_multi_times = cfg->extclk_freq / cfg->play_smp_rate;

			if (!(dac_multi_times % jy6311_adda_osr[dac_osr_reg])) {
				dac_dclk_div_real =
					dac_multi_times /
					jy6311_adda_osr[dac_osr_reg];

				for (i = 0; i < JY6311_ARRAY_SIZE(
							jy6311_adda_dclk_div);
					i++) {
					if (jy6311_adda_dclk_div[i] ==
				dac_dclk_div_real) {
						dac_dclk_div_reg = i;
						break;
					}
				}
			}
		}
	}

	// Calc ADC DCLK Div without PLL if possible
	if (cfg->rec_smp_rate != JY6311_USER_SR_NONE) {
		// Decide ADC OSR
		adc_smp_idx =
			jy6311_smpRateToRegOrIdx(cfg->rec_smp_rate, false);
		adc_osr_reg =
			jy6311_smp_osr_pll_out[JY6311_SMP_OSR_ADC]
						[cfg->work_mode][adc_smp_idx]
						.osr;

		if (!(cfg->extclk_freq % cfg->rec_smp_rate)) {
			adc_multi_times = cfg->extclk_freq / cfg->rec_smp_rate;

			if (!(adc_multi_times % jy6311_adda_osr[adc_osr_reg])) {
				adc_dclk_div_real =
					adc_multi_times /
					jy6311_adda_osr[adc_osr_reg];

				for (i = 0; i < JY6311_ARRAY_SIZE(
							jy6311_adda_dclk_div);
					i++) {
					if (jy6311_adda_dclk_div[i] ==
				adc_dclk_div_real) {
						adc_dclk_div_reg = i;
						break;
					}
				}
			}
		}
	}

	if (cfg->rec_smp_rate == JY6311_USER_SR_NONE) { /* Only use DAC */
		if (dac_dclk_div_reg !=
				JY6311_DCLK_DIV_INVALID) { // Don't need to use PLL
			// SYSCLK Source select MCLK/BCLK
			sysclk_freq = cfg->extclk_freq;
			__JY6311_SYSCLK_Src_Set(regmap, cfg->extclk_src);
			JY6311_LOG_D(
				"SYSCLK Source select [%s] @%" PRIu32 "Hz.\n",
				cfg->extclk_src == JY6311_EXT_CLK_SRC_MCLK ?
					"MCLK" :
					"BCLK",
				cfg->extclk_freq);
		} else { // Need to use PLL
			// Get PLL out frequence
			sysclk_freq = jy6311_smp_osr_pll_out[JY6311_SMP_OSR_DAC]
				[cfg->work_mode]
				[dac_smp_idx]
					.pll_out;

			// Calc DAC DCLK Div
			dac_dclk_div_real =
				sysclk_freq / (cfg->play_smp_rate *
							jy6311_adda_osr[dac_osr_reg]);

			for (i = 0; i < JY6311_ARRAY_SIZE(jy6311_adda_dclk_div);
					i++) {
				if (jy6311_adda_dclk_div[i] ==
				dac_dclk_div_real) {
					dac_dclk_div_reg = i;
					break;
				}
			}

			if (i == JY6311_ARRAY_SIZE(jy6311_adda_dclk_div)) {
				JY6311_LOG_E(
					"DAC DCLK divide don't support [%d]!\n",
					dac_dclk_div_real);
				return JY6311_ERROR;
			}

			// PLL Config
			if (jy6311_pllCfg(
				regmap,
				(JY6311_PLLCLKSrcETypeDef)cfg->extclk_src,
				cfg->extclk_freq,
				sysclk_freq) != JY6311_OK) {
				JY6311_LOG_E("PLL config error!\n");
				return JY6311_ERROR;
			}

			// SYSCLK Source select PLL
			__JY6311_SYSCLK_Src_Set(regmap, JY6311_SYSCLK_SRC_PLL);
			JY6311_LOG_D("SYSCLK Source select [PLL] @%" PRIu32
					"Hz.\n",
					sysclk_freq);
		}

		// DAC SR/OSR/DCLK_DIV Config
		__JY6311_DAC_SampleRate_Set(
			regmap,
			jy6311_smpRateToRegOrIdx(cfg->play_smp_rate, true));
		__JY6311_DAC_OsrClkDiv_Set(regmap, dac_osr_reg,
			dac_dclk_div_reg);
		i2s_lrck_freq = cfg->play_smp_rate;

		// DAC optimize config
		for (i = 0;
					i <
					JY6311_ARRAY_SIZE(jy6311_dac_reg_optimize[cfg->work_mode]);
					i++) {
			JY6311_WRITE_REG(
				regmap,
				jy6311_dac_reg_optimize[cfg->work_mode][i].reg,
				jy6311_dac_reg_optimize[cfg->work_mode][i].val);
		}
	} else if (cfg->play_smp_rate ==
			JY6311_USER_SR_NONE) { /* Only use ADC */
		if (adc_dclk_div_reg !=
				JY6311_DCLK_DIV_INVALID) { // Don't need to use PLL
			// SYSCLK Source select MCLK/BCLK
			sysclk_freq = cfg->extclk_freq;
			__JY6311_SYSCLK_Src_Set(regmap, cfg->extclk_src);
			JY6311_LOG_D(
				"SYSCLK Source select [%s] @%" PRIu32 "Hz.\n",
				cfg->extclk_src == JY6311_EXT_CLK_SRC_MCLK ?
					"MCLK" :
					"BCLK",
				cfg->extclk_freq);
		} else { // Need to use PLL
			// Get PLL out frequence
			sysclk_freq = jy6311_smp_osr_pll_out[JY6311_SMP_OSR_ADC]
				[cfg->work_mode]
				[adc_smp_idx]
					.pll_out;

			// Calc ADC DCLK Div
			adc_dclk_div_real =
				sysclk_freq / (cfg->rec_smp_rate *
							jy6311_adda_osr[adc_osr_reg]);

			for (i = 0; i < JY6311_ARRAY_SIZE(jy6311_adda_dclk_div);
					i++) {
				if (jy6311_adda_dclk_div[i] ==
				adc_dclk_div_real) {
					adc_dclk_div_reg = i;
					break;
				}
			}

			if (i == JY6311_ARRAY_SIZE(jy6311_adda_dclk_div)) {
				JY6311_LOG_E(
					"ADC DCLK divide don't support [%d]!\n",
					adc_dclk_div_real);
				return JY6311_ERROR;
			}

			// PLL Config
			if (jy6311_pllCfg(
				regmap,
				(JY6311_PLLCLKSrcETypeDef)cfg->extclk_src,
				cfg->extclk_freq,
				sysclk_freq) != JY6311_OK) {
				JY6311_LOG_E("PLL config error!\n");
				return JY6311_ERROR;
			}

			// SYSCLK Source select PLL
			__JY6311_SYSCLK_Src_Set(regmap, JY6311_SYSCLK_SRC_PLL);
			JY6311_LOG_D("SYSCLK Source select [PLL] @%" PRIu32
					"Hz.\n",
					sysclk_freq);
		}

		// ADC SR/OSR/DCLK_DIV Config
		__JY6311_ADC_SampleRate_Set(
			regmap,
			jy6311_smpRateToRegOrIdx(cfg->rec_smp_rate, true));
		__JY6311_ADC_OsrClkDiv_Set(regmap, adc_osr_reg,
			adc_dclk_div_reg);
		i2s_lrck_freq = cfg->rec_smp_rate;

		// ADC optimize config
		for (i = 0;
					i <
					JY6311_ARRAY_SIZE(jy6311_adc_reg_optimize[cfg->work_mode]);
					i++) {
			JY6311_WRITE_REG(
				regmap,
				jy6311_adc_reg_optimize[cfg->work_mode][i].reg,
				jy6311_adc_reg_optimize[cfg->work_mode][i].val);
		}
	} else { /* Both use ADC/DAC */
		if (dac_dclk_div_reg != JY6311_DCLK_DIV_INVALID &&
				adc_dclk_div_reg !=
				JY6311_DCLK_DIV_INVALID) { // Don't need to use PLL
			// SYSCLK Source select MCLK/BCLK
			sysclk_freq = cfg->extclk_freq;
			__JY6311_SYSCLK_Src_Set(regmap, cfg->extclk_src);
			JY6311_LOG_D(
				"SYSCLK Source select [%s] @%" PRIu32 "Hz.\n",
				cfg->extclk_src == JY6311_EXT_CLK_SRC_MCLK ?
					"MCLK" :
					"BCLK",
				cfg->extclk_freq);
		} else { // Need to use PLL
			// Get PLL out frequence
			sysclk_freq = JY6311_MAX(
				jy6311_smp_osr_pll_out[JY6311_SMP_OSR_DAC]
						[cfg->work_mode]
						[dac_smp_idx]
						.pll_out,
				jy6311_smp_osr_pll_out[JY6311_SMP_OSR_ADC]
						[cfg->work_mode]
						[adc_smp_idx]
						.pll_out);

			// Calc DAC DCLK Div
			dac_dclk_div_real =
				sysclk_freq / (cfg->play_smp_rate *
							jy6311_adda_osr[dac_osr_reg]);

			for (i = 0; i < JY6311_ARRAY_SIZE(jy6311_adda_dclk_div);
					i++) {
				if (jy6311_adda_dclk_div[i] ==
				dac_dclk_div_real) {
					dac_dclk_div_reg = i;
					break;
				}
			}

			if (i == JY6311_ARRAY_SIZE(jy6311_adda_dclk_div)) {
				JY6311_LOG_E(
					"DAC DCLK divide don't support [%d]!\n",
					dac_dclk_div_real);
				return JY6311_ERROR;
			}

			// Calc ADC DCLK Div
			adc_dclk_div_real =
				sysclk_freq / (cfg->rec_smp_rate *
							jy6311_adda_osr[adc_osr_reg]);

			for (i = 0; i < JY6311_ARRAY_SIZE(jy6311_adda_dclk_div);
					i++) {
				if (jy6311_adda_dclk_div[i] ==
				adc_dclk_div_real) {
					adc_dclk_div_reg = i;
					break;
				}
			}

			if (i == JY6311_ARRAY_SIZE(jy6311_adda_dclk_div)) {
				JY6311_LOG_E(
					"ADC DCLK divide don't support [%d]!\n",
					adc_dclk_div_real);
				return JY6311_ERROR;
			}

			// PLL Config
			if (jy6311_pllCfg(
				regmap,
				(JY6311_PLLCLKSrcETypeDef)cfg->extclk_src,
				cfg->extclk_freq,
				sysclk_freq) != JY6311_OK) {
				JY6311_LOG_E("PLL config error!\n");
				return JY6311_ERROR;
			}

			// SYSCLK Source select PLL
			__JY6311_SYSCLK_Src_Set(regmap, JY6311_SYSCLK_SRC_PLL);
			JY6311_LOG_D("SYSCLK Source select [PLL] @%" PRIu32
					"Hz.\n",
					sysclk_freq);
		}

		// DAC SR/OSR/DCLK_DIV Config
		__JY6311_DAC_SampleRate_Set(
			regmap,
			jy6311_smpRateToRegOrIdx(cfg->play_smp_rate, true));
		__JY6311_DAC_OsrClkDiv_Set(regmap, dac_osr_reg,
			dac_dclk_div_reg);

		// ADC SR/OSR/DCLK_DIV Config
		__JY6311_ADC_SampleRate_Set(
			regmap,
			jy6311_smpRateToRegOrIdx(cfg->rec_smp_rate, true));
		__JY6311_ADC_OsrClkDiv_Set(regmap, adc_osr_reg,
			adc_dclk_div_reg);

		i2s_lrck_freq =
			JY6311_MAX(cfg->play_smp_rate, cfg->rec_smp_rate);

		// DAC optimize config
		for (i = 0;
					i <
					JY6311_ARRAY_SIZE(jy6311_dac_reg_optimize[cfg->work_mode]);
					i++) {
			JY6311_WRITE_REG(
				regmap,
				jy6311_dac_reg_optimize[cfg->work_mode][i].reg,
				jy6311_dac_reg_optimize[cfg->work_mode][i].val);
		}

		// ADC optimize config
		for (i = 0;
					i <
					JY6311_ARRAY_SIZE(jy6311_adc_reg_optimize[cfg->work_mode]);
					i++) {
			JY6311_WRITE_REG(
				regmap,
				jy6311_adc_reg_optimize[cfg->work_mode][i].reg,
				jy6311_adc_reg_optimize[cfg->work_mode][i].val);
		}
	}

	// I2S BCLK Divide config in Master mode if need
	if (cfg->i2s_lrck_period) {
		if (sysclk_freq % (i2s_lrck_freq * cfg->i2s_lrck_period)) {
			JY6311_LOG_W(
				"I2S BCLK can't divide for SYSCLK in integer multiples, please check it again!\n");
		}

		// Calc I2S BCLK Div and set
		i2s_bclk_div_real =
			sysclk_freq / (i2s_lrck_freq * cfg->i2s_lrck_period);

		for (i = 0; i < JY6311_ARRAY_SIZE(jy6311_adda_dclk_div); i++) {
			if (jy6311_adda_dclk_div[i] == i2s_bclk_div_real) {
				__JY6311_I2S_BCLK_Div_Set(regmap, i);
				JY6311_LOG_W("I2S BCLK divide set to [%d].\n",
					i2s_bclk_div_real);
				break;
			}
		}

		if (i == JY6311_ARRAY_SIZE(jy6311_adda_dclk_div)) {
			JY6311_LOG_W(
				"I2S BCLK divide don't support [%d], set failed!\n",
				i2s_bclk_div_real);
		}

		// LRCK Div set
		__JY6311_I2S_LRCK_Div_Set(regmap, cfg->i2s_lrck_period);
	}

	// SYSCLK Enable
	__JY6311_SYSCLK_En(regmap);

	return JY6311_OK;
}

/**
		* @brief jy6311 play path config
		* @param regmap JY6311 struct regmap pointer
		* @param path DAC output path
		*/
static void __maybe_unused jy6311_play_path_cfg(struct regmap *regmap,
						JY6311_DAC_OutPathETypeDef path)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// DAC Output Mode Config
	if (path == JY6311_DAC_OUT_PATH_HEADPHONE) {
		__JY6311_DAC_OutMode_Set(regmap, JY6311_DAC_OUT_MODE_SINGLE);
	} else {
		__JY6311_DAC_OutMode_Set(regmap,
	JY6311_DAC_OUT_MODE_DIFFERENTIAL);
	}
}

/**
		* @brief  jy6311 pdm interface config
		* @param  regmap JY6311 struct regmap pointer
		* @param  en pdm enable config
		* @param  cfg jy6311 pdm config struct pointer
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_pdm_cfg(struct regmap *regmap, bool en,
				JY6311_PDMCfgTypeDef *cfg)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	// Check cfg pointer to be valid
	if (en && cfg == NULL) {
		JY6311_LOG_E("PDM config pointer is NULL!\n");
		return JY6311_INVALID;
	}

	if (en) {
		// PDM Interface Enable config
		JY6311_FUNC_ALTER(cfg->timing_invert,
		__JY6311_PDM_Timing_Invert(regmap),
		__JY6311_PDM_Timing_Normal(regmap));

		if (cfg->clk_io == JY6311_PDMCLK_IO_MCLK) {
			__JY6311_MCLK_IO_PinFunc_Set(
				regmap, JY6311_MCLK_IO_PIN_FUNC_OUTPUT_PDMCLK);
		} else if (cfg->clk_io == JY6311_PDMCLK_IO_DEV_ID) {
			__JY6311_PDMIO_PinFunc_OutPDMCLK(regmap);
		} else {
			JY6311_LOG_E("PDMCLK IO config error: %d\n",
					cfg->clk_io);
			return JY6311_INVALID;
		}

		__JY6311_DMICDAT_Pad_En(regmap);
		__JY6311_PDM_En(regmap);
	} else {
		// PDM Interface Disable config
		__JY6311_MCLK_IO_PinFunc_Set(regmap,
					JY6311_MCLK_IO_PIN_FUNC_INPUT);
		__JY6311_PDMIO_PinFunc_InDevID(regmap);
		__JY6311_DMICDAT_Pad_Dis(regmap);
		__JY6311_PDM_Dis(regmap);
	}

	return JY6311_OK;
}

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Functions_Group5 JY6311 EQ and DRC Config Functions
		* @brief    JY6311 EQ and DRC Config Functions
		* @{
		*/

/**
		* @brief  jy6311 adc eq config
		* @param  regmap JY6311 struct regmap pointer
		* @param  en adc eq enable config
		* @param  array_cfg[] adc eq coff config array pointer
		* @param  array_size adc eq coff config array size in int32_t unit
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_adc_eq_cfg(struct regmap *regmap, bool en,
							const int32_t array_cfg[],
							uint8_t array_size)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	if (!en) {
		// ADC EQ Band 1 Disable
		__JY6311_ADC_EQ1_Dis(regmap);
		return JY6311_OK;
	}

	// Check array cfg pointer and array size to be valid
	if (array_cfg == NULL || array_size != JY6311_EQ_BAND_COFF_NUMS) {
		JY6311_LOG_E(
			"ADC EQ config array pointer is NULL or array size isn't equal to %d!\n",
			JY6311_EQ_BAND_COFF_NUMS);
		return JY6311_INVALID;
	}

	// ADC DSP Clock Enable
	__JY6311_ADC_DSP_Clk_En(regmap);

	// ADC EQ Band 1 Disable first before config
	__JY6311_ADC_EQ1_Dis(regmap);

	// b0 coff config
	__JY6311_ADC_EQ1_Coff_b0h_Set(regmap, (uint8_t)(array_cfg[0] >> 16));
	__JY6311_ADC_EQ1_Coff_b0m_Set(regmap, (uint8_t)(array_cfg[0] >> 8));
	__JY6311_ADC_EQ1_Coff_b0l_Set(regmap, (uint8_t)array_cfg[0]);

	// b1 coff config
	__JY6311_ADC_EQ1_Coff_b1h_Set(regmap, (uint8_t)(array_cfg[1] >> 16));
	__JY6311_ADC_EQ1_Coff_b1m_Set(regmap, (uint8_t)(array_cfg[1] >> 8));
	__JY6311_ADC_EQ1_Coff_b1l_Set(regmap, (uint8_t)array_cfg[1]);

	// b2 coff config
	__JY6311_ADC_EQ1_Coff_b2h_Set(regmap, (uint8_t)(array_cfg[2] >> 16));
	__JY6311_ADC_EQ1_Coff_b2m_Set(regmap, (uint8_t)(array_cfg[2] >> 8));
	__JY6311_ADC_EQ1_Coff_b2l_Set(regmap, (uint8_t)array_cfg[2]);

	// a1 coff config
	__JY6311_ADC_EQ1_Coff_a1h_Set(regmap, (uint8_t)(array_cfg[3] >> 16));
	__JY6311_ADC_EQ1_Coff_a1m_Set(regmap, (uint8_t)(array_cfg[3] >> 8));
	__JY6311_ADC_EQ1_Coff_a1l_Set(regmap, (uint8_t)array_cfg[3]);

	// a2 coff config
	__JY6311_ADC_EQ1_Coff_a2h_Set(regmap, (uint8_t)(array_cfg[4] >> 16));
	__JY6311_ADC_EQ1_Coff_a2m_Set(regmap, (uint8_t)(array_cfg[4] >> 8));
	__JY6311_ADC_EQ1_Coff_a2l_Set(regmap, (uint8_t)array_cfg[4]);

	// ADC EQ Band 1 Enable
	__JY6311_ADC_EQ1_En(regmap);

	return JY6311_OK;
}

/**
		* @brief  jy6311 adc drc config
		* @param  regmap JY6311 struct regmap pointer
		* @param  en adc drc enable config
		* @param  array_cfg[] adc drc coff config array pointer
		* @param  array_size adc drc coff config array size in int32_t unit
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_adc_drc_cfg(struct regmap *regmap, bool en,
						const int32_t array_cfg[],
						uint8_t array_size)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	if (!en) {
		// ADC DRC Disable
		__JY6311_ADC_DRC_Dis(regmap);
		return JY6311_OK;
	}

	// Check array cfg pointer and array size to be valid
	if (array_cfg == NULL || array_size != JY6311_DRC_COFF_NUMS) {
		JY6311_LOG_E(
			"ADC DRC config array pointer is NULL or array size isn't equal to %d!\n",
			JY6311_DRC_COFF_NUMS);
		return JY6311_INVALID;
	}

	// ADC DSP Clock Enable
	__JY6311_ADC_DSP_Clk_En(regmap);

	// ADC DRC Disable first before config
	__JY6311_ADC_DRC_Dis(regmap);

	// ADC DRC Coff config
	JY6311_WRITE_REG(regmap, JY6311_ADC_PEAK_CTRL, (uint8_t)array_cfg[0]);
	JY6311_WRITE_REG(regmap, JY6311_ADC_ATK_TIME, (uint8_t)array_cfg[1]);
	JY6311_WRITE_REG(regmap, JY6311_ADC_DRC_THD1, (uint8_t)array_cfg[2]);
	JY6311_WRITE_REG(regmap, JY6311_ADC_DRC_THD2, (uint8_t)array_cfg[3]);
	JY6311_WRITE_REG(regmap, JY6311_ADC_DRC_THD3, (uint8_t)array_cfg[4]);
	JY6311_WRITE_REG(regmap, JY6311_ADC_DRC_THD4, (uint8_t)array_cfg[5]);
	JY6311_WRITE_REG(regmap, JY6311_ADC_DRC_SLP1, (uint8_t)array_cfg[6]);
	JY6311_WRITE_REG(regmap, JY6311_ADC_DRC_SLP2, (uint8_t)array_cfg[7]);

	// ADC DRC Enable
	__JY6311_ADC_DRC_En(regmap);

	return JY6311_OK;
}

/**
		* @brief  jy6311 dac eq config
		* @param  regmap JY6311 struct regmap pointer
		* @param  en dac eq enable config
		* @param  array_cfg[] dac eq coff config array pointer
		* @param  array_size dac eq coff config array size in int32_t unit
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_dac_eq_cfg(struct regmap *regmap, bool en,
							const int32_t array_cfg[],
							uint8_t array_size)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	if (!en) {
		// DAC EQ Band 1/2/3 all Disable
		__JY6311_DAC_EQ_AllBand_Dis(regmap);
		return JY6311_OK;
	}

	// Check array cfg pointer and array size to be valid
	if (array_cfg == NULL || !array_size ||
				(array_size % JY6311_EQ_BAND_COFF_NUMS) ||
				array_size > JY6311_EQ_BAND_COFF_NUMS * JY6311_DAC_EQ_BAND_NUMS) {
		JY6311_LOG_E(
			"DAC EQ config array pointer is NULL or array size is invalid!\n");
		return JY6311_INVALID;
	}

	// DAC DSP Clock Enable
	__JY6311_DAC_DSP_Clk_En(regmap);

	// DAC EQ Band 1/2/3 all Disable first before config
	__JY6311_DAC_EQ_AllBand_Dis(regmap);

	// DAC EQ Band 1 Enable and coff config
	if (array_size >= JY6311_EQ_BAND_COFF_NUMS) {
		JY6311_DAC_EQx_BAND_COFF_CFG(regmap, 1, array_cfg);
		__JY6311_DAC_EQ1_En(regmap);
	}

	// DAC EQ Band 2 Enable and coff config
	if (array_size >= JY6311_EQ_BAND_COFF_NUMS * 2) {
		JY6311_DAC_EQx_BAND_COFF_CFG(
			regmap, 2, array_cfg + JY6311_EQ_BAND_COFF_NUMS * 1);
		__JY6311_DAC_EQ2_En(regmap);
	}

	// DAC EQ Band 3 Enable and coff config
	if (array_size >= JY6311_EQ_BAND_COFF_NUMS * 3) {
		JY6311_DAC_EQx_BAND_COFF_CFG(
			regmap, 3, array_cfg + JY6311_EQ_BAND_COFF_NUMS * 2);
		__JY6311_DAC_EQ3_En(regmap);
	}

	return JY6311_OK;
}

/**
		* @brief  jy6311 dac drc config
		* @param  regmap JY6311 struct regmap pointer
		* @param  en dac drc enable config
		* @param  array_cfg[] dac drc coff config array pointer
		* @param  array_size dac drc coff config array size in int32_t unit
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_dac_drc_cfg(struct regmap *regmap, bool en,
						const int32_t array_cfg[],
						uint8_t array_size)
{
	JY6311_LOG_I("--->%s\n", __FUNCTION__);

	if (!en) {
		// DAC DRC Disable
		__JY6311_DAC_DRC_Dis(regmap);
		return JY6311_OK;
	}

	// Check array cfg pointer and array size to be valid
	if (array_cfg == NULL || array_size != JY6311_DRC_COFF_NUMS) {
		JY6311_LOG_E(
			"DAC DRC config array pointer is NULL or array size isn't equal to %d!\n",
			JY6311_DRC_COFF_NUMS);
		return JY6311_INVALID;
	}

	// DAC DSP Clock Enable
	__JY6311_DAC_DSP_Clk_En(regmap);

	// DAC DRC Disable first before config
	__JY6311_DAC_DRC_Dis(regmap);

	// DAC DRC Coff config
	JY6311_WRITE_REG(regmap, JY6311_DAC_PEAK_CTRL, (uint8_t)array_cfg[0]);
	JY6311_WRITE_REG(regmap, JY6311_DAC_ATK_TIME, (uint8_t)array_cfg[1]);
	JY6311_WRITE_REG(regmap, JY6311_DAC_DRC_THD1, (uint8_t)array_cfg[2]);
	JY6311_WRITE_REG(regmap, JY6311_DAC_DRC_THD2, (uint8_t)array_cfg[3]);
	JY6311_WRITE_REG(regmap, JY6311_DAC_DRC_THD3, (uint8_t)array_cfg[4]);
	JY6311_WRITE_REG(regmap, JY6311_DAC_DRC_THD4, (uint8_t)array_cfg[5]);
	JY6311_WRITE_REG(regmap, JY6311_DAC_DRC_SLP1, (uint8_t)array_cfg[6]);
	JY6311_WRITE_REG(regmap, JY6311_DAC_DRC_SLP2, (uint8_t)array_cfg[7]);

	// DAC DRC Enable
	__JY6311_DAC_DRC_En(regmap);

	return JY6311_OK;
}

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Functions_Group6 JY6311 Debug Functions
		* @brief    JY6311 Debug Functions
		* @{
		*/

/**
		* @brief  jy6311 all registers read for debug
		* @param  regmap JY6311 struct regmap pointer
		* @param  print_all print all registers value or only print the registers value which not equal to default
		*/
static void __maybe_unused jy6311_all_regs_read(struct regmap *regmap,
						bool print_all)
{
	uint16_t i;
	uint8_t reg_val;

	for (i = 0; i < JY6311_ARRAY_SIZE(jy6311_reg_defaults); i++) {
		reg_val = JY6311_I2C_READ_BYTE(regmap,
							jy6311_reg_defaults[i].reg);

		if (print_all || reg_val != jy6311_reg_defaults[i].def) {
			JY6311_LOG_D("[0x%02x]: 0x%02x\n",
					jy6311_reg_defaults[i].reg, reg_val);
		}
	}
}

/**
		* @}
		*/

/**
		* @}
		*/

/* Private Functions ---------------------------------------------------------*/
/** @defgroup JY6311_Private_Functions JY6311 Private Functions
		* @brief    JY6311 Private Functions
		* @{
		*/

/**
		* @brief  jy6311 sample rate real value to register value or array index
		* @param  rate sample rate real
		* @param  reg return register flag, if true return register value, else return jy6311_smp_osr_pll_out array index
		* @return register value or array index
		*/
static uint8_t jy6311_smpRateToRegOrIdx(uint32_t rate, bool reg)
{
	switch (rate) {
	case 8000:
		return JY6311_ADDA_SR_8K;

	case 12000:
		return JY6311_ADDA_SR_12K;

	case 16000:
		return JY6311_ADDA_SR_16K;

	case 24000:
		return JY6311_ADDA_SR_24K;

	case 32000:
		return JY6311_ADDA_SR_32K;

	case 48000:
		return JY6311_ADDA_SR_48K;

	case 96000:
		return JY6311_ADDA_SR_96K;

	case 192000:
		return JY6311_ADDA_SR_192K;

	case 11025:
		return reg ? JY6311_ADDA_SR_11025 : JY6311_ADDA_SR_192K + 1;

	case 22050:
		return reg ? JY6311_ADDA_SR_22050 : JY6311_ADDA_SR_192K + 2;

	case 44100:
		return reg ? JY6311_ADDA_SR_44100 : JY6311_ADDA_SR_192K + 3;

	case 88200:
		return reg ? JY6311_ADDA_SR_88200 : JY6311_ADDA_SR_192K + 4;

	case 176400:
		return reg ? JY6311_ADDA_SR_176400 : JY6311_ADDA_SR_192K + 5;

	default:
		JY6311_LOG_E(
			"jy6311 don't support sample rate real value: %" PRIu32
			"!\n",
			rate);
		return 0;
	}
}

/**
		* @brief  jy6311 pll config
		* @param  regmap JY6311 struct regmap pointer
		* @param  clk_src PLLCLK source
		* @param  freq_in PLLCLK input frequence
		* @param  freq_out PLLCLK output frequence
		* @return JY6311_StatusETypeDef
		*/
static JY6311_StatusETypeDef jy6311_pllCfg(struct regmap *regmap,
			JY6311_PLLCLKSrcETypeDef clk_src,
			uint32_t freq_in, uint32_t freq_out)
{
	uint8_t p = 1, m = 2;
	uint16_t i, n = 1;
	JY6311_PLLCpBiasCurrETypeDef cur = JY6311_PLL_CP_BIAS_CURR_2uA;

	// Check PLL frequence out to be valid
	if (!freq_out) {
		JY6311_LOG_E("PLLCLK frequence out [%" PRIu32
					"] config error!\n",
					freq_out);
		return JY6311_INVALID;
	}

	// Check PLL frequence in to be valid
	if (freq_in < 256000 || freq_in > 24576000) {
		JY6311_LOG_E(
			"PLLCLK source input freq only support [256K,24.576M], while now %" PRIu32
			"!\n",
			freq_in);
		return JY6311_INVALID;
	}

	// FOUT = FIN * N / (M*P), N[1, 256], P[1, 32], M[2, 16] and must be even
	for (i = 0; i < JY6311_ARRAY_SIZE(jy6311_pll_div); i++) {
		if (jy6311_pll_div[i].freq_in == freq_in &&
				jy6311_pll_div[i].freq_out == freq_out) {
			n = jy6311_pll_div[i].n;
			p = jy6311_pll_div[i].p;
			m = jy6311_pll_div[i].m;
			cur = jy6311_pll_div[i].cur;
			JY6311_LOG_D("PLLCLK freq_in match:%" PRIu32
					", freq_out:%" PRIu32 ".\n",
					freq_in, freq_out);
			break;
		}
	}

	if (i == JY6311_ARRAY_SIZE(jy6311_pll_div)) {
		JY6311_LOG_E(
			"Don't match PLLCLK freq_in[%" PRIu32
			"] and freq_out[%" PRIu32 "] table, "
			"please add a configuration item in jy6311_pll_div array for this!\n",
			freq_in, freq_out);
		return JY6311_FAILED;
	}

	// PLLCLK Disable first before config
	__JY6311_PLLCLK_Dis(regmap);
	__JY6311_PLL_LDOAndCirc_Dis(regmap);

	// PLL Clock Source Select
	__JY6311_PLLCLK_Src_Set(regmap, clk_src);
	JY6311_LOG_D("PLLCLK input source select %s.\n",
					clk_src == JY6311_PLLCLK_SRC_MCLK ? "MCLK" : "BCLK");

	// PLL DIV param Config
	__JY6311_PLL_FeedbackDiv_Set(regmap, n);
	__JY6311_PLL_PreDiv_Set(regmap, p);
	__JY6311_PLL_PostDiv_Set(regmap, m);
	__JY6311_PLL_CpBiasCurr_Set(regmap, cur);

	// PLLCLK Enable
	__JY6311_PLLCLK_En(regmap);
	__JY6311_PLL_LDOAndCirc_En(regmap);

	return JY6311_OK;
}

/**
		* @brief  jy6311 DAC output delay level get
		* @param  regmap JY6311 struct regmap pointer
		* @return jy6311 DAC output delay level
		*/
static JY6311_DAC_OutDlyLvlETypeDef
jy6311_dac_out_dly_lvl_get(struct regmap *regmap)
{
	uint8_t i;
	JY6311_DAC_OutChargeTimeETypeDef charge_time;
	JY6311_DAC_OutRampTimeETypeDef ramp_time;
	JY6311_DAC_OutDlyLvlETypeDef dac_dly_lvl = JY6311_DACOUT_DLY_LVL_NORMAL;

	// DAC output charge/ramp time get
	charge_time = (JY6311_DAC_OutChargeTimeETypeDef)
		__JY6311_DAC_OutChargeTime_Get(regmap);
	ramp_time =
		(JY6311_DAC_OutRampTimeETypeDef)__JY6311_DAC_OutRampTime_Get(
			regmap);

	// Match DAC output delay level
	for (i = 0; i < JY6311_DACOUT_DLY_LVL_NUMS; i++) {
		if (charge_time == jy6311_dac_ramp_time[i].charge_time &&
				ramp_time == jy6311_dac_ramp_time[i].ramp_time) {
			JY6311_LOG_D("DAC output match delay level[%d]\n", i);
			dac_dly_lvl = (JY6311_DAC_OutDlyLvlETypeDef)i;
			break;
		}
	}

	// Don't match, use default
	if (i == JY6311_DACOUT_DLY_LVL_NUMS) {
		JY6311_LOG_D(
			"DAC output don't match delay level config, use default delay level[%d]\n",
			dac_dly_lvl);
	}

	return dac_dly_lvl;
}

/**
		* @brief  jy6311 play start internal
		* @param  regmap JY6311 struct regmap pointer
		* @param  check_wait_rampup whether need to check for waiting for ramp up complete
		* @param  lineout_only lineout only enable
		*/
static void jy6311_play_start_internal(struct regmap *regmap,
							bool check_wait_rampup,
							bool lineout_only)
{
	uint16_t rampup_soft_dly;

	// I2S Rx Enable
	__JY6311_I2S_Rx_En(regmap);

	// DAC Digital Enable
	__JY6311_DAC_Dig_En(regmap);

	// DAC Analog Enable
	__JY6311_DAC_DCT_En(regmap);
	__JY6311_DAC_OutSrc_DAC_En(regmap);
	JY6311_FUNC_ALTER(lineout_only, __JY6311_DAC_OutAutoRampUp_Dis(regmap),
		__JY6311_DAC_OutAutoRampUp_En(regmap));
	__JY6311_DAC_OutPadPullDown_Dis(regmap);
	__JY6311_DAC_Out_En(regmap);

	// Wait for DAC Ramp Up Complete if Ramp Up Enable
	if (check_wait_rampup && __JY6311_DAC_OutAutoRampUpEn_Get(regmap)) {
		rampup_soft_dly =
			jy6311_dac_ramp_time[jy6311_dac_out_dly_lvl_get(regmap)]
				.rampup_soft_dly;
		JY6311_LOG_D("Wait %dms for DAC Ramp Up Complete...\n",
					rampup_soft_dly);
		JY6311_DELAY_MS_USER(rampup_soft_dly);
		JY6311_LOG_D("DAC Ramp Up Complete\n");
	}
}

/**
		* @brief  jy6311 play stop internal
		* @param  regmap JY6311 struct regmap pointer
		* @param  check_wait_rampdown whether need to check for waiting for ramp down complete
		*/
static void jy6311_play_stop_internal(struct regmap *regmap,
						bool check_wait_rampdown)
{
	uint16_t rampdown_soft_dly;
	bool auto_ramp_up_en = __JY6311_DAC_OutAutoRampUpEn_Get(regmap);

	// DAC Analog Disable
	__JY6311_DAC_Out_Dis(regmap);
	__JY6311_DAC_OutPadPullDown_En(regmap);
	__JY6311_DAC_OutAutoRampUp_En(regmap);
	__JY6311_DAC_OutSrc_DAC_Dis(regmap);
	__JY6311_DAC_DCT_Dis(regmap);

	// Wait for DAC Ramp Down Complete if Ramp Up Enable
	if (check_wait_rampdown && auto_ramp_up_en) {
		rampdown_soft_dly =
			jy6311_dac_ramp_time[jy6311_dac_out_dly_lvl_get(regmap)]
				.rampdown_soft_dly;
		JY6311_LOG_D("Wait %dms for DAC Ramp Down Complete...\n",
					rampdown_soft_dly);
		JY6311_DELAY_MS_USER(rampdown_soft_dly);
		JY6311_LOG_D("DAC Ramp Down Complete\n");
	}

	// DAC Digital Disable
	__JY6311_DAC_Dig_Dis(regmap);

	// I2S Rx Disable
	__JY6311_I2S_Rx_Dis(regmap);
}

/**
		* @}
		*/

/**
		* @}
		*/

/************************************************* JY6311 ALSA Operation Interface *************************************************/
// snd_soc_component_driver is fully supported by Linux-3.18 first
#if LINUX_VERSION_CODE < KERNEL_VERSION(3, 18, 0)
#error "The minimum Linux kernel version supported by this JY6311 driver is Linux-3.18!"
#endif

/* Compatible with Linux-6.15+ version which remove SND_SOC_DAIFMT_CBM_CFM definition */
//#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 15, 0)
#ifndef SND_SOC_DAIFMT_CBM_CFM
#define SND_SOC_DAIFMT_CBM_CFM SND_SOC_DAIFMT_CBP_CFP
#define SND_SOC_DAIFMT_CBS_CFM SND_SOC_DAIFMT_CBC_CFP
#define SND_SOC_DAIFMT_CBM_CFS SND_SOC_DAIFMT_CBP_CFC
#define SND_SOC_DAIFMT_CBS_CFS SND_SOC_DAIFMT_CBC_CFC
#endif

struct jy6311_priv {
	struct regmap *regmap;
	unsigned int extclk_freq;
	unsigned int play_smp_rate;
	unsigned int rec_smp_rate;
	int slots;
	int slot_width;

	struct jy6311_data pdata;
};

static int jy6311_startup(struct snd_pcm_substream *substream,
		struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct regmap *regmap = jy6311->regmap;

	jy6311_init(regmap, substream->stream == SNDRV_PCM_STREAM_PLAYBACK ?
				JY6311_INIT_MOD_DAC :
				JY6311_INIT_MOD_ADC);

	return 0;
}

static void jy6311_shutdown(struct snd_pcm_substream *substream,
				struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct regmap *regmap = jy6311->regmap;

	jy6311_deinit(regmap, substream->stream == SNDRV_PCM_STREAM_PLAYBACK ?
						JY6311_INIT_MOD_DAC :
						JY6311_INIT_MOD_ADC);

	if (jy6311->play_smp_rate == 0 && jy6311->rec_smp_rate == 0) {
		// I2S Global Disable
		__JY6311_I2S_Global_Dis(regmap);

		// SYSCLK Disable
		__JY6311_SYSCLK_Dis(regmap);

		JY6311_LOG_D("ALDO/I2S_Global/SYSCLK Disable.\n");
	}
}

static int jy6311_hw_params(struct snd_pcm_substream *substream,
				struct snd_pcm_hw_params *params,
				struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct jy6311_data *pdata = &jy6311->pdata;
	struct regmap *regmap = jy6311->regmap;
	JY6311_I2S_WordLenETypeDef word_len;
	JY6311_SysclkCfgTypeDef sysclk_cfg;
	unsigned int channels;

	// set word length
	switch (jy6311->slot_width) {
	case 16:
		word_len = JY6311_I2S_WORD_LEN_16bit;
		break;

	case 20:
		word_len = JY6311_I2S_WORD_LEN_20bit;
		break;

	case 24:
		word_len = JY6311_I2S_WORD_LEN_24bit;
		break;

	case 32:
		word_len = JY6311_I2S_WORD_LEN_32bit;
		break;

	default:
		dev_err(dai->dev, "jy6311 don't support slot width[%d]\n",
			jy6311->slot_width);
		return -EINVAL;
	}

	__JY6311_I2S_WordLen_Set(regmap, word_len);

	// set channels
	channels = params_channels(params);

	if (channels > 2) {
		dev_err(dai->dev, "jy6311 don't support channel numbers: %u\n",
			channels);
		return -EINVAL;
	}

	JY6311_FUNC_ALTER(substream->stream == SNDRV_PCM_STREAM_PLAYBACK,
		__JY6311_I2S_Rx_SlotNums_Set(regmap, channels),
		__JY6311_I2S_Tx_SlotNums_Set(regmap, channels));

	// I2S Extend Config if use multichips.
	// Only for chips sharing one I2S bus. Chips on separate buses each own
	// their frame and must not touch the TDM slot enables.
	if (pdata->bus_chip_nums > 1) {
		jy6311_i2s_ext_cfg(regmap, pdata->bus_chip_nums,
			pdata->codec_id);
	}

	// SYSCLK Config
	memset((void *)&sysclk_cfg, 0x0, sizeof(sysclk_cfg));
	sysclk_cfg.extclk_freq = jy6311->extclk_freq;
	sysclk_cfg.extclk_src = pdata->extclk_src;
	sysclk_cfg.work_mode = pdata->double_speed_en ?
							JY6311_ADDA_WORK_MODE_DOUBLE_SPEED :
							JY6311_ADDA_WORK_MODE_NORMAL;
	sysclk_cfg.i2s_lrck_period = jy6311->slots * jy6311->slot_width;

	if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK) {
		sysclk_cfg.play_smp_rate = jy6311->play_smp_rate =
			params_rate(params);
		sysclk_cfg.rec_smp_rate = jy6311->rec_smp_rate;
	} else {
		sysclk_cfg.rec_smp_rate = jy6311->rec_smp_rate =
			params_rate(params);
		sysclk_cfg.play_smp_rate = jy6311->play_smp_rate;
	}

	jy6311_sysclk_cfg(regmap, &sysclk_cfg);

	// Play/Record Start
	if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK) {
		JY6311_LOG_D("Play start codec_id[%d].\n", pdata->codec_id);
		jy6311_play_start_internal(regmap,
			(pdata->bus_chip_nums > 1 &&
				pdata->codec_id <
				pdata->bus_chip_nums - 1) ?
			false :
			true,
			pdata->lineout_only_en);
	} else {
		jy6311_record_start(regmap);
	}

	// I2S Global Enable
	//__JY6311_I2S_Global_En(regmap);

	return 0;
}

static int jy6311_hw_free(struct snd_pcm_substream *substream,
		struct snd_soc_dai *dai)
{
	struct snd_soc_component *component = dai->component;
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct jy6311_data *pdata = &jy6311->pdata;
	struct regmap *regmap = jy6311->regmap;

	JY6311_FUNC_ALTER(substream->stream == SNDRV_PCM_STREAM_PLAYBACK,
		jy6311->play_smp_rate = 0, jy6311->rec_smp_rate = 0);

	// Play or Record Stop
	if (substream->stream == SNDRV_PCM_STREAM_PLAYBACK) {
		JY6311_LOG_D("Play stop codec_id[%d].\n", pdata->codec_id);
		jy6311_play_stop_internal(
			regmap, (pdata->bus_chip_nums > 1 &&
	pdata->codec_id < pdata->bus_chip_nums - 1) ?
					false :
					true);
	} else {
		jy6311_record_stop(regmap);
	}

	return 0;
}

static int jy6311_set_dai_pll(struct snd_soc_dai *dai, int pll_id, int source,
						unsigned int freq_in, unsigned int freq_out)
{
	struct snd_soc_component *component = dai->component;
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct jy6311_data *pdata = &jy6311->pdata;
	struct regmap *regmap = jy6311->regmap;

	JY6311_UNUSED(pdata);
	JY6311_UNUSED(regmap);

	return 0;
}

static int jy6311_set_dai_sysclk(struct snd_soc_dai *dai, int clk_id,
	unsigned int freq, int dir)
{
	struct snd_soc_component *component = dai->component;
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct jy6311_data *pdata = &jy6311->pdata;
	struct regmap *regmap = jy6311->regmap;

	JY6311_UNUSED(pdata);
	JY6311_UNUSED(regmap);

	jy6311->extclk_freq = freq;

	return 0;
}

static int jy6311_set_dai_fmt(struct snd_soc_dai *dai, unsigned int fmt)
{
	struct snd_soc_component *component = dai->component;
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct jy6311_data *pdata = &jy6311->pdata;
	struct regmap *regmap = jy6311->regmap;
	JY6311_I2SCfgTypeDef i2s_cfg;

	memset((void *)&i2s_cfg, 0x0, sizeof(i2s_cfg));

	// I2S Role Config
	switch (fmt & SND_SOC_DAIFMT_MASTER_MASK) {
	case SND_SOC_DAIFMT_CBM_CFM:
		// Only Chip 0 set to Master, others all set to Slave
		i2s_cfg.role = pdata->codec_id > 0 ? JY6311_I2S_ROLE_SLAVE :
					JY6311_I2S_ROLE_MASTER;
		break;

	case SND_SOC_DAIFMT_CBS_CFS:
		i2s_cfg.role = JY6311_I2S_ROLE_SLAVE;
		break;

	default:
		dev_err(dai->dev, "jy6311 only support CBM_CFM or CBS_CFS!\n");
		return -EINVAL;
	}

	// I2S Format Config
	switch (fmt & SND_SOC_DAIFMT_FORMAT_MASK) {
	case SND_SOC_DAIFMT_I2S:
		i2s_cfg.fmt = JY6311_I2S_FMT_I2S;
		break;

	case SND_SOC_DAIFMT_LEFT_J:
		i2s_cfg.fmt = JY6311_I2S_FMT_LEFT_J;
		break;

	case SND_SOC_DAIFMT_DSP_A:
		i2s_cfg.fmt = JY6311_I2S_FMT_PCM_A;
		break;

	case SND_SOC_DAIFMT_DSP_B:
		i2s_cfg.fmt = JY6311_I2S_FMT_PCM_B;
		break;

	case SND_SOC_DAIFMT_RIGHT_J:
		dev_err(dai->dev,
			"jy6311 don't support SND_SOC_DAIFMT_RIGHT_J!\n");
		return -EINVAL;

	default:
		dev_err(dai->dev, "jy6311 don't support %d DAIFMT!\n",
			(fmt & SND_SOC_DAIFMT_FORMAT_MASK));
		return -EINVAL;
	}

	// BCLK&LRCK polarity Config
	switch (fmt & SND_SOC_DAIFMT_INV_MASK) {
	case SND_SOC_DAIFMT_NB_NF:
		i2s_cfg.bclk_invert = false;
		i2s_cfg.lrck_invert = false;
		break;

	case SND_SOC_DAIFMT_NB_IF:
		i2s_cfg.bclk_invert = false;
		i2s_cfg.lrck_invert = true;
		break;

	case SND_SOC_DAIFMT_IB_NF:
		i2s_cfg.bclk_invert = true;
		i2s_cfg.lrck_invert = false;
		break;

	case SND_SOC_DAIFMT_IB_IF:
		i2s_cfg.bclk_invert = true;
		i2s_cfg.lrck_invert = true;
		break;

	default:
		return -EINVAL;
	}

	// I2S Config
	jy6311_i2s_cfg(regmap, &i2s_cfg);

	return 0;
}

static int jy6311_set_dai_tdm_slot(struct snd_soc_dai *dai,
			unsigned int tx_mask, unsigned int rx_mask,
			int slots, int slot_width)
{
	struct snd_soc_component *component = dai->component;
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct regmap *regmap = jy6311->regmap;

	jy6311->slots = slots;
	jy6311->slot_width = slot_width;

	JY6311_UNUSED(regmap);

	return 0;
}

static const struct snd_soc_dai_ops jy6311_dai_ops = {
	.startup = jy6311_startup,
	.shutdown = jy6311_shutdown,
	.hw_params = jy6311_hw_params,
	.hw_free = jy6311_hw_free,
	.set_pll = jy6311_set_dai_pll,
	.set_sysclk = jy6311_set_dai_sysclk,
	.set_fmt = jy6311_set_dai_fmt,
	.set_tdm_slot = jy6311_set_dai_tdm_slot,
};

#define CREATE_DAI_DRV(n)\
	static struct snd_soc_dai_driver jy6311_dai##n = {\
								.name = "jy6311-codec" #n,\
								.playback = {\
												.stream_name    = "Playback",\
												.channels_min   = 1,\
												.channels_max   = 2,\
												.rates      = SNDRV_PCM_RATE_8000_192000\
																				| SNDRV_PCM_RATE_KNOT,\
												.formats    = /* SNDRV_PCM_FMTBIT_S8 */\
																/*|*/ SNDRV_PCM_FMTBIT_S16_LE\
																				| SNDRV_PCM_FMTBIT_S20_3LE\
																				| SNDRV_PCM_FMTBIT_S24_LE\
																				| SNDRV_PCM_FMTBIT_S32_LE,\
												},\
								.capture = {\
												.stream_name    = "Capture",\
												.channels_min   = 1,\
												.channels_max   = 2,\
												.rates      = SNDRV_PCM_RATE_8000_192000\
																				| SNDRV_PCM_RATE_KNOT,\
												.formats    = /* SNDRV_PCM_FMTBIT_S8 */\
																/*|*/ SNDRV_PCM_FMTBIT_S16_LE\
																				| SNDRV_PCM_FMTBIT_S20_3LE\
																				| SNDRV_PCM_FMTBIT_S24_LE\
																				| SNDRV_PCM_FMTBIT_S32_LE,\
												},\
								.ops = &jy6311_dai_ops,\
				}

CREATE_DAI_DRV(0);
CREATE_DAI_DRV(1);
CREATE_DAI_DRV(2);
CREATE_DAI_DRV(3);

static struct snd_soc_dai_driver *jy6311_dai[] = {
	&jy6311_dai0,
	&jy6311_dai1,
	&jy6311_dai2,
	&jy6311_dai3,
};

static int jy6311_probe(struct snd_soc_component *component)
{
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct jy6311_data *pdata = &jy6311->pdata;
	struct regmap *regmap = jy6311->regmap;

	/* Common Init */
	__JY6311_DMICDAT_Pad_Dis(regmap);
	__JY6311_I2S_PadDrvLvl_Set(regmap, JY6311_PAD_DRV_LVL_0);
	__JY6311_ALDO_En(regmap);
	//JY6311_DELAY_MS_USER(2);

	__JY6311_I2S_Tx_LastWordState_Normal(regmap);
	__JY6311_I2S_Tx_IdleState_Zero(regmap);

	/* ADC gain/EQ/DRC Config */
	jy6311_record_gain_cfg(regmap,
							(JY6311_ADC_PGAGainETypeDef)pdata->adc_pga_gain);
	jy6311_adc_eq_cfg(regmap, pdata->adc_eq_en, pdata->adc_eq_coff,
		JY6311_EQ_BAND_COFF_NUMS);
	jy6311_adc_drc_cfg(regmap, pdata->adc_drc_en, pdata->adc_drc_coff,
			JY6311_DRC_COFF_NUMS);

	/* DAD volume/EQ/DRC Config */
	jy6311_play_vol_cfg(regmap, pdata->dac_dig_vol);
	jy6311_dac_eq_cfg(regmap, pdata->dac_eq_en, pdata->dac_eq_coff,
		pdata->dac_eq_band_nums * JY6311_EQ_BAND_COFF_NUMS);
	jy6311_dac_drc_cfg(regmap, pdata->dac_drc_en, pdata->dac_drc_coff,
			JY6311_DRC_COFF_NUMS);
	__JY6311_DAC_OutRefTo_VREF(regmap);
	__JY6311_DAC_RDAC_RampEnd_En(regmap);
	__JY6311_DAC_OutChargeTime_Set(
		regmap,
		jy6311_dac_ramp_time[pdata->dacout_dly_lvl].charge_time);
	__JY6311_DAC_OutRampTime_Set(
		regmap, jy6311_dac_ramp_time[pdata->dacout_dly_lvl].ramp_time);

	return 0;
}

static void jy6311_remove(struct snd_soc_component *component)
{
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct regmap *regmap = jy6311->regmap;

	/* reset chip */
	__JY6311_Chip_SoftReset(regmap);
}

/* Compatible with Linux-4.10+ version which add suppend&resume interfaces */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 10, 0)
static int jy6311_suspend(struct snd_soc_component *component)
{
	(void)component;

	return 0;
}

static int jy6311_resume(struct snd_soc_component *component)
{
	jy6311_probe(component);

	return 0;
}
#endif

static void jy6311_adc_hpf_auto_en(struct regmap *regmap)
{
	int dbg_en, dbg_func;

	dbg_en = __JY6311_DebugEn_Get(regmap);
	dbg_func = __JY6311_DebugFunc_Get(regmap);

	// Disable ADC HPF when record const data
	if (dbg_en &&
				dbg_func == 0) { // Debug Enable and Debug Function select ADC
		__JY6311_ADC_HPF_Dis(regmap);
		JY6311_LOG_D("[%s] ADC HPF Disable for ADC Debug Function.\n",
					__FUNCTION__);
	} else {
		__JY6311_ADC_HPF_En(regmap);
		JY6311_LOG_D("[%s] ADC HPF restore Enable default.\n",
					__FUNCTION__);
	}
}

static int jy6311_dbg_func_en_get_volsw(struct snd_kcontrol *kcontrol,
					struct snd_ctl_elem_value *ucontrol)
{
	return snd_soc_get_volsw(kcontrol, ucontrol);
}

static int jy6311_dbg_func_en_put_volsw(struct snd_kcontrol *kcontrol,
					struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct regmap *regmap = component->regmap;
	int ret;

	ret = snd_soc_put_volsw(kcontrol, ucontrol);

	if (ret < 0) { // Error
		return ret;
	}

	if (ret) { // Change
		jy6311_adc_hpf_auto_en(regmap);
	}

	return ret;
}

static int
jy6311_dbg_func_sel_get_enum_double(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	return snd_soc_get_enum_double(kcontrol, ucontrol);
}

static int
jy6311_dbg_func_sel_put_enum_double(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_component *component = snd_kcontrol_chip(kcontrol);
	struct regmap *regmap = component->regmap;
	int ret;

	ret = snd_soc_put_enum_double(kcontrol, ucontrol);

	if (ret < 0) { // Error
		return ret;
	}

	if (ret) { // Change
		jy6311_adc_hpf_auto_en(regmap);
	}

	return ret;
}

static int
jy6311_adc_dmic_mux_get_enum_double(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	return snd_soc_dapm_get_enum_double(kcontrol, ucontrol);
}

static int
jy6311_adc_dmic_mux_put_enum_double(struct snd_kcontrol *kcontrol,
				struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_dapm_context *dapm =
		snd_soc_dapm_kcontrol_dapm(kcontrol);
	struct snd_soc_component *component = snd_soc_dapm_to_component(dapm);
	struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
	struct jy6311_data *pdata = &jy6311->pdata;
	struct regmap *regmap = jy6311->regmap;
	int ret, pdm_en;

	ret = snd_soc_dapm_put_enum_double(kcontrol, ucontrol);

	if (ret < 0) { // Error
		return ret;
	}

	pdm_en = dapm_kcontrol_get_value(kcontrol) & JY6311_PDM_EN_Msk;
	JY6311_LOG_D("[%s] pdm_en: %d.\n", __FUNCTION__, !!pdm_en);

	if (ret) { // Change
		jy6311_pdm_cfg(
			regmap, !!pdm_en,
			&(JY6311_PDMCfgTypeDef){ pdata->adc_pdm_timing_invert,
	pdata->adc_pdmclk_io });
	}

	return ret;
}
#if 0
static int jy6311_dac_out_src_mux_get_enum_double(struct snd_kcontrol *kcontrol,
								struct snd_ctl_elem_value *ucontrol)
{
				return snd_soc_dapm_get_enum_double(kcontrol, ucontrol);
}

static int jy6311_dac_out_src_mux_put_enum_double(struct snd_kcontrol *kcontrol,
								struct snd_ctl_elem_value *ucontrol)
{
				struct snd_soc_dapm_context *dapm = snd_soc_dapm_kcontrol_dapm(kcontrol);
				struct snd_soc_component *component = snd_soc_dapm_to_component(dapm);
				struct jy6311_priv *jy6311 = snd_soc_component_get_drvdata(component);
				struct regmap *regmap = jy6311->regmap;
				struct jy6311_data *pdata = &jy6311->pdata;
				JY6311_DAC_OutModeETypeDef dac_out_mode;
				int ret;

				ret = snd_soc_dapm_put_enum_double(kcontrol, ucontrol);

				if (ret < 0) {  // Error
								return ret;
				}

				dac_out_mode = (JY6311_DAC_OutModeETypeDef)((dapm_kcontrol_get_value(kcontrol) & JY6311_DAC_OUT_MODE_Msk) >> JY6311_DAC_OUT_MODE_Pos);
				JY6311_LOG_D("[%s] DAC out mode: %s.\n", __FUNCTION__, dac_out_mode ? "Differential-[Lineout]" : "Single-[Headphone]");

				if (ret) {      // Change
								// DAC output Ramp time config
								__JY6311_DAC_OutChargeTime_Set(regmap, jy6311_dac_ramp_time[pdata->dacout_dly_lvl].charge_time);
								__JY6311_DAC_OutRampTime_Set(regmap, jy6311_dac_ramp_time[pdata->dacout_dly_lvl].ramp_time);
				}

				return ret;
}
#endif

// Debug Function Select Mux
static const char *debug_func_sel_mux_text[] = { "ADC", "DAC" };
static const struct soc_enum debug_func_sel_mux_enum = SOC_ENUM_SINGLE(
	JY6311_ADDA_DEBUG, JY6311_DBUG_SEL_Pos, 2, debug_func_sel_mux_text);

// Debug Pattern Select Mux
static const char *debug_pattern_sel_mux_text[] = { "Zero_Data", "0xA5A5A5",
				"0x123454", "0dB_Sin" };
static const struct soc_enum debug_pattern_sel_mux_enum = SOC_ENUM_SINGLE(
	JY6311_ADDA_DEBUG, JY6311_DEBUG_PTN_Pos, 4, debug_pattern_sel_mux_text);

static const DECLARE_TLV_DB_SCALE(digital_vol_tlv, -9550, 50, 0);
static const DECLARE_TLV_DB_SCALE(adc_pga_gain_tlv, 0, 300, 0);

#define CREAT_DAPM_CONTROL(n)\
	static const struct snd_kcontrol_new jy6311_snd_controls##n[] = {\
		SOC_SINGLE_TLV("C" #n " ADC PGA Gain", JY6311_ANA_ADC_CTRL1,\
							JY6311_ADC_PGA_GAIN_Pos, 0xf, 0,\
							adc_pga_gain_tlv),\
		SOC_SINGLE_TLV("C" #n " DAC Digital Volume",\
							JY6311_DAC_DVC_CTRL, JY6311_DAC_DIG_VOL_Pos,\
							0xff, 0, digital_vol_tlv),\
		SOC_SINGLE_TLV("C" #n " ADC Digital Volume",\
							JY6311_ADC_DVC_CTRL, JY6311_ADC_DIG_VOL_Pos,\
							0xff, 0, digital_vol_tlv),\
\
		/* Debug controls */\
		SOC_SINGLE_EXT("C" #n " Debug Function Enable",\
							JY6311_ADDA_DEBUG, JY6311_DBUG_EN_Pos, 1, 0,\
							jy6311_dbg_func_en_get_volsw,\
							jy6311_dbg_func_en_put_volsw),\
		SOC_ENUM_EXT("C" #n " Debug Function Select",\
					debug_func_sel_mux_enum,\
					jy6311_dbg_func_sel_get_enum_double,\
					jy6311_dbg_func_sel_put_enum_double),\
		SOC_ENUM("C" #n " Debug Pattern Select",\
	debug_pattern_sel_mux_enum),\
	};\
\
	/* ADC DMIC Source Select Mux */\
	static const char *adc_dmic_src_mux_text##n[] = {\
		"C" #n " ADC Switch", "C" #n " DMIC Switch"\
	};\
	static const struct soc_enum adc_dmic_src_mux_enum##n =\
		SOC_ENUM_SINGLE(JY6311_ADC_DIG_CTRL, JY6311_PDM_EN_Pos, 2,\
				adc_dmic_src_mux_text##n);\
	static const struct snd_kcontrol_new adc_dmic_src_mux##n =\
		SOC_DAPM_ENUM_EXT("C" #n " ADC DMIC MUX",\
		adc_dmic_src_mux_enum##n,\
		jy6311_adc_dmic_mux_get_enum_double,\
		jy6311_adc_dmic_mux_put_enum_double);\
\
	/* I2S Tx Left Source Mixer */\
	static const struct snd_kcontrol_new i2s_txl_src_mixer##n[] = {\
		SOC_DAPM_SINGLE("C" #n " ADC_DO_L Switch",\
				JY6311_I2S_TXM_CTRL,\
				JY6311_TX_MIXL_SRC_ADC_DO_Pos, 1, 0),\
		SOC_DAPM_SINGLE("C" #n " DAC_DI_L Switch",\
				JY6311_I2S_TXM_CTRL,\
				JY6311_TX_MIXL_SRC_DAC_DI_Pos, 1, 0),\
	};\
\
	/* I2S Tx Rigth Source Mixer */\
	static const struct snd_kcontrol_new i2s_txr_src_mixer##n[] = {\
		SOC_DAPM_SINGLE("C" #n " ADC_DO_R Switch",\
				JY6311_I2S_TXM_CTRL,\
				JY6311_TX_MIXR_SRC_ADC_DO_Pos, 1, 0),\
		SOC_DAPM_SINGLE("C" #n " DAC_LOOP Switch",\
				JY6311_I2S_TXM_CTRL,\
				JY6311_TX_MIXR_SRC_DAC_LOOP_Pos, 1, 0),\
	};\
\
	/* I2S Rx Source Mixer */\
	static const struct snd_kcontrol_new i2s_rx_src_mixer##n[] = {\
		SOC_DAPM_SINGLE("C" #n " RXL Switch", JY6311_I2S_RXM_CTRL,\
				JY6311_RX_MIX_SRC_RXL_Pos, 1, 0),\
		SOC_DAPM_SINGLE("C" #n " RXR Switch", JY6311_I2S_RXM_CTRL,\
				JY6311_RX_MIX_SRC_RXR_Pos, 1, 0),\
	};\
\
	/* DAC Digital Source Mixer */\
	static const struct snd_kcontrol_new dac_dig_src_mixer##n[] = {\
		SOC_DAPM_SINGLE("C" #n " DAC_DI Switch", JY6311_DAC_DMIX_CTRL,\
				JY6311_DAC_DMX_SRC_DAC_DI_Pos, 1, 0),\
		SOC_DAPM_SINGLE("C" #n " ADC_DO Switch", JY6311_DAC_DMIX_CTRL,\
				JY6311_DAC_DMX_SRC_ADC_DO_Pos, 1, 0),\
	};\
\
	/* DAC Output Source Mux */\
	static const char *dac_out_src_mux_text##n[] = {\
		"C" #n " Headphone Switch", "C" #n " Lineout Switch"\
	};\
	static const struct soc_enum dac_out_src_mux_enum##n =\
		SOC_ENUM_SINGLE(JY6311_ANA_DAC_CTRL1, JY6311_DAC_OUT_MODE_Pos,\
				2, dac_out_src_mux_text##n);\
	static const struct snd_kcontrol_new dac_out_src_mux##n =\
		SOC_DAPM_ENUM /*_EXT*/\
		("C" #n " DAC OUT MUX",\
	dac_out_src_mux_enum##n /*, jy6311_dac_out_src_mux_get_enum_double, jy6311_dac_out_src_mux_put_enum_double*/);\
\
	static const struct snd_soc_dapm_widget jy6311_dapm_widgets##n[] = {\
		/* Input Widgets */\
		SND_SOC_DAPM_INPUT("C" #n " MIC1P"),\
		SND_SOC_DAPM_INPUT("C" #n " MIC1N"),\
\
		SND_SOC_DAPM_INPUT("C" #n " DMIC"),\
\
		/* MIC PGA */\
		SND_SOC_DAPM_PGA("C" #n " MIC1 PGA", JY6311_PWR_CTRL2,\
	JY6311_POWER_MICBIAS_EN_Pos, 0, NULL, 0),\
\
		/* ADC PGA */\
		SND_SOC_DAPM_PGA("C" #n " ADC PGA", SND_SOC_NOPM, 0, 0, NULL,\
	0),\
\
		/* ADC DMIC MUX */\
		SND_SOC_DAPM_MUX("C" #n " ADC DMIC MUX", SND_SOC_NOPM, 0, 0,\
	&adc_dmic_src_mux##n),\
\
		/* I2S TXL MIXER */\
		SND_SOC_DAPM_MIXER("C" #n " I2S TXL MIXER", SND_SOC_NOPM, 0,\
			0, i2s_txl_src_mixer##n,\
			ARRAY_SIZE(i2s_txl_src_mixer##n)),\
\
		/* I2S TXR MIXER */\
		SND_SOC_DAPM_MIXER("C" #n " I2S TXR MIXER", SND_SOC_NOPM, 0,\
			0, i2s_txr_src_mixer##n,\
			ARRAY_SIZE(i2s_txr_src_mixer##n)),\
\
		/* AIF ADC OUT->(stream widget,stname must be same with codec dai_driver stream_name,which will be used to build dai widget) */\
		SND_SOC_DAPM_AIF_OUT("C" #n " AIF ADC OUT", "Capture", 0,\
					SND_SOC_NOPM, 0, 0),\
\
		/* AIF DAC IN->(stream widget,stname must be same with codec dai_driver stream_name,which will be used to build dai widget) */\
		SND_SOC_DAPM_AIF_IN("C" #n " AIF DAC IN", "Playback", 0,\
				SND_SOC_NOPM, 0, 0),\
\
		/* I2S RX MIXER */\
		SND_SOC_DAPM_MIXER("C" #n " I2S RX MIXER", SND_SOC_NOPM, 0, 0,\
			i2s_rx_src_mixer##n,\
			ARRAY_SIZE(i2s_rx_src_mixer##n)),\
\
		/* DAC DIG MIXER */\
		SND_SOC_DAPM_MIXER("C" #n " DAC DIG MIXER", SND_SOC_NOPM, 0,\
			0, dac_dig_src_mixer##n,\
			ARRAY_SIZE(dac_dig_src_mixer##n)),\
\
		/* DAC OUT MUX */\
		SND_SOC_DAPM_MUX("C" #n " DAC OUT MUX", SND_SOC_NOPM, 0, 0,\
	&dac_out_src_mux##n),\
\
		/* Output Widgets */\
		SND_SOC_DAPM_OUTPUT("C" #n " HPOUTP"),\
		SND_SOC_DAPM_OUTPUT("C" #n " HPOUTN"),\
\
		SND_SOC_DAPM_OUTPUT("C" #n " LOUTP"),\
		SND_SOC_DAPM_OUTPUT("C" #n " LOUTN"),\
	};\
\
	static const struct snd_soc_dapm_route jy6311_dapm_routes##n[] = {\
		/* MIC1 PGA */\
		{ "C" #n " MIC1 PGA", NULL, "C" #n " MIC1P" },\
		{ "C" #n " MIC1 PGA", NULL, "C" #n " MIC1N" },\
\
		/* ADC PGA */\
		{ "C" #n " ADC PGA", NULL, "C" #n " MIC1 PGA" },\
\
		/* ADC DMIC MUX */\
		{ "C" #n " ADC DMIC MUX", "C" #n " ADC Switch",\
		"C" #n " ADC PGA" },\
		{ "C" #n " ADC DMIC MUX", "C" #n " DMIC Switch",\
		"C" #n " DMIC" },\
\
		/* I2S TXL MIXER */\
		{ "C" #n " I2S TXL MIXER", "C" #n " ADC_DO_L Switch",\
		"C" #n " ADC DMIC MUX" },\
		{ "C" #n " I2S TXL MIXER", "C" #n " DAC_DI_L Switch",\
		"C" #n " I2S RX MIXER" },\
\
		/* I2S TXR MIXER */\
		{ "C" #n " I2S TXR MIXER", "C" #n " ADC_DO_R Switch",\
		"C" #n " ADC DMIC MUX" },\
		{ "C" #n " I2S TXR MIXER", "C" #n " DAC_LOOP Switch",\
		"C" #n " DAC DIG MIXER" },\
\
		/* AIF ADC OUT */\
		{ "C" #n " AIF ADC OUT", NULL, "C" #n " I2S TXL MIXER" },\
		{ "C" #n " AIF ADC OUT", NULL, "C" #n " I2S TXR MIXER" },\
\
		/* I2S RX MIXER & AIF DAC IN */\
		{ "C" #n " I2S RX MIXER", "C" #n " RXL Switch",\
		"C" #n " AIF DAC IN" },\
		{ "C" #n " I2S RX MIXER", "C" #n " RXR Switch",\
		"C" #n " AIF DAC IN" },\
\
		/* DAC DIG MIXER */\
		{ "C" #n " DAC DIG MIXER", "C" #n " DAC_DI Switch",\
		"C" #n " I2S RX MIXER" },\
		{ "C" #n " DAC DIG MIXER", "C" #n " ADC_DO Switch",\
		"C" #n " ADC DMIC MUX" },\
\
		/* DAC OUT MUX */\
		{ "C" #n " DAC OUT MUX", "C" #n " Lineout Switch",\
		"C" #n " DAC DIG MIXER" },\
		{ "C" #n " DAC OUT MUX", "C" #n " Headphone Switch",\
		"C" #n " DAC DIG MIXER" },\
\
		/* LINEOUT */\
		{ "C" #n " LOUTP", NULL, "C" #n " DAC OUT MUX" },\
		{ "C" #n " LOUTN", NULL, "C" #n " DAC OUT MUX" },\
\
		/* HPOUT */\
		{ "C" #n " HPOUTP", NULL, "C" #n " DAC OUT MUX" },\
		{ "C" #n " HPOUTN", NULL, "C" #n " DAC OUT MUX" },\
	}

/* Compatible with Linux-4.10+ version which add suppend&resume interfaces */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(4, 10, 0)
#define CREAT_SND_SOC_COMPONENT(n)\
	static const struct snd_soc_component_driver\
		soc_component_dev_jy6311##n = {\
			.probe = jy6311_probe,\
			.remove = jy6311_remove,\
			.suspend = jy6311_suspend,\
			.resume = jy6311_resume,\
			.controls = jy6311_snd_controls##n,\
			.num_controls = ARRAY_SIZE(jy6311_snd_controls##n),\
			.dapm_widgets = jy6311_dapm_widgets##n,\
			.num_dapm_widgets =\
				ARRAY_SIZE(jy6311_dapm_widgets##n),\
			.dapm_routes = jy6311_dapm_routes##n,\
			.num_dapm_routes = ARRAY_SIZE(jy6311_dapm_routes##n),\
		}
#else
#define CREAT_SND_SOC_COMPONENT(n)\
	static const struct snd_soc_component_driver\
		soc_component_dev_jy6311##n = {\
			.probe = jy6311_probe,\
			.remove = jy6311_remove,\
			.controls = jy6311_snd_controls##n,\
			.num_controls = ARRAY_SIZE(jy6311_snd_controls##n),\
			.dapm_widgets = jy6311_dapm_widgets##n,\
			.num_dapm_widgets =\
				ARRAY_SIZE(jy6311_dapm_widgets##n),\
			.dapm_routes = jy6311_dapm_routes##n,\
			.num_dapm_routes = ARRAY_SIZE(jy6311_dapm_routes##n),\
		}
#endif

CREAT_DAPM_CONTROL(0);
CREAT_DAPM_CONTROL(1);
CREAT_DAPM_CONTROL(2);
CREAT_DAPM_CONTROL(3);
CREAT_SND_SOC_COMPONENT(0);
CREAT_SND_SOC_COMPONENT(1);
CREAT_SND_SOC_COMPONENT(2);
CREAT_SND_SOC_COMPONENT(3);

static const struct snd_soc_component_driver *soc_component_dev_jy6311[] = {
	&soc_component_dev_jy63110,
	&soc_component_dev_jy63111,
	&soc_component_dev_jy63112,
	&soc_component_dev_jy63113,
};

static const struct regmap_config jy6311_regmap = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = JY6311_MAX_REG,

	.reg_defaults = jy6311_reg_defaults,
	.num_reg_defaults = ARRAY_SIZE(jy6311_reg_defaults),
	.cache_type = REGCACHE_NONE,
};

static void jy6311_set_params_from_of(struct i2c_client *i2c,
						struct jy6311_data *pdata)
{
	const struct device_node *np = i2c->dev.of_node;
	int i, ret;
	const char *str;
	struct of_keyval_tavle {
		char *name;
		unsigned int val;
	};

	struct of_keyval_tavle of_extclk_src_table[] = {
		{ "MCLK", JY6311_EXT_CLK_SRC_MCLK },
		{ "BCLK", JY6311_EXT_CLK_SRC_BCLK },
	};

	struct of_keyval_tavle of_adc_pdmclk_io_table[] = {
		{ "MCLK", JY6311_PDMCLK_IO_MCLK },
		{ "DEVID", JY6311_PDMCLK_IO_DEV_ID },
	};

	// parse property extclk-src
	ret = of_property_read_string(np, "extclk-src", &str);

	if (ret == 0) {
		for (i = 0; i < ARRAY_SIZE(of_extclk_src_table); i++) {
			if (strcmp(str, of_extclk_src_table[i].name) == 0) {
				pdata->extclk_src = of_extclk_src_table[i].val;
				break;
			}
		}

		if (i == ARRAY_SIZE(of_extclk_src_table)) {
			dev_warn(
				&i2c->dev,
				"extclk-src property match failed, use default [MCLK].\n");
			pdata->extclk_src = JY6311_EXT_CLK_SRC_MCLK;
		}
	} else {
		dev_warn(
			&i2c->dev,
			"extclk-src property read failed, use default [MCLK].\n");
		pdata->extclk_src = JY6311_EXT_CLK_SRC_MCLK;
	}

	// parse property codec-id
	ret = of_property_read_u32(np, "codec-id", &pdata->codec_id);

	if (ret < 0 || pdata->codec_id >= JY6311_CHIP_NUMS_MAX) {
		pdata->codec_id = 0;
	}

	// parse property i2s-bus-chip-nums
	ret = of_property_read_u32(np, "i2s-bus-chip-nums",
			&pdata->bus_chip_nums);

	if (ret < 0 || pdata->bus_chip_nums < 1 ||
				pdata->bus_chip_nums > JY6311_CHIP_NUMS_MAX) {
		pdata->bus_chip_nums = 1;
	}

	if (pdata->bus_chip_nums > 1 &&
				pdata->codec_id >= pdata->bus_chip_nums) {
		// codec_id doubles as the slot index within the shared bus. Rather
		// than drive the wrong TDM slot enables, fall back to a chip that
		// owns its bus.
		dev_err(&i2c->dev,
			"codec-id[%u] out of range for a %u chip I2S bus, i2s extend disabled.\n",
			pdata->codec_id, pdata->bus_chip_nums);
		pdata->bus_chip_nums = 1;
	}

	// parse property dac-dig-vol
	ret = of_property_read_u32(np, "dac-dig-vol", &pdata->dac_dig_vol);

	if (ret < 0) {
		pdata->dac_dig_vol = JY6311_DAC_DIG_VOL_0dB;
	}

	// parse property adc-pga-gain
	ret = of_property_read_u32(np, "adc-pga-gain", &pdata->adc_pga_gain);

	if (ret < 0) {
		pdata->adc_pga_gain = JY6311_ADC_PGA_GAIN_0dB;
	}

	// parse property dacout-dly-lvl
	ret = of_property_read_u32(np, "dacout-dly-lvl",
			&pdata->dacout_dly_lvl);

	if (ret < 0 || pdata->dacout_dly_lvl >= JY6311_DACOUT_DLY_LVL_NUMS) {
		pdata->dacout_dly_lvl = JY6311_DACOUT_DLY_LVL_NORMAL;
	}

	// parse property double-speed-en
	pdata->double_speed_en = of_property_read_bool(np, "double-speed-en");

	// parse property lineout-only-en
	pdata->lineout_only_en = of_property_read_bool(np, "lineout-only-en");

	// parse property adc-pdm-timing-invert
	pdata->adc_pdm_timing_invert =
		of_property_read_bool(np, "adc-pdm-timing-invert");

	// parse property adc-pdmclk-io
	ret = of_property_read_string(np, "adc-pdmclk-io", &str);

	if (ret == 0) {
		for (i = 0; i < ARRAY_SIZE(of_adc_pdmclk_io_table); i++) {
			if (strcmp(str, of_adc_pdmclk_io_table[i].name) == 0) {
				pdata->adc_pdmclk_io =
					of_adc_pdmclk_io_table[i].val;
				break;
			}
		}

		if (i == ARRAY_SIZE(of_adc_pdmclk_io_table)) {
			dev_warn(
				&i2c->dev,
				"adc-pdmclk-io property match failed, use default [MCLK].\n");
			pdata->adc_pdmclk_io = JY6311_PDMCLK_IO_MCLK;
		}
	} else {
		dev_warn(
			&i2c->dev,
			"adc-pdmclk-io property read failed, use default [MCLK].\n");
		pdata->adc_pdmclk_io = JY6311_PDMCLK_IO_MCLK;
	}

	// parse property adc-eq-en
	pdata->adc_eq_en = of_property_read_bool(np, "adc-eq-en");

	if (pdata->adc_eq_en) {
		// parse property adc-eq-coff
		ret = of_property_count_elems_of_size(np, "adc-eq-coff",
						sizeof(u32));

		if (ret < 0) {
			dev_warn(
				&i2c->dev,
				"adc-eq-coff property config array size read failed, disable adc_eq_en!\n");
			pdata->adc_eq_en = false;
		} else {
			for (i = 0; i < JY6311_ADC_EQ_BAND_NUMS; i++) {
				if (ret == (i + 1) * JY6311_EQ_BAND_COFF_NUMS) {
					break;
				}
			}

			if (i == JY6311_ADC_EQ_BAND_NUMS) {
				dev_warn(
					&i2c->dev,
					"adc-eq-coff property config array size %d unmatch, disable adc_eq_en!\n",
					ret);
				pdata->adc_eq_en = false;
			} else {
				ret = of_property_read_u32_array(
					np, "adc-eq-coff", pdata->adc_eq_coff,
					ret);

				if (ret) {
					dev_warn(
						&i2c->dev,
						"adc-eq-coff property config array read failed, disable adc_eq_en!\n");
					pdata->adc_eq_en = false;
				}
			}
		}
	}

	// parse property adc-drc-en
	pdata->adc_drc_en = of_property_read_bool(np, "adc-drc-en");

	if (pdata->adc_drc_en) {
		// parse property adc-drc-coff
		ret = of_property_count_elems_of_size(np, "adc-drc-coff",
						sizeof(u32));

		if (ret < 0) {
			dev_warn(
				&i2c->dev,
				"adc-drc-coff property config array size read failed, disable adc_drc_en!\n");
			pdata->adc_drc_en = false;
		} else {
			if (ret != JY6311_DRC_COFF_NUMS) {
				dev_warn(
					&i2c->dev,
					"adc-drc-coff property config array size %d unmatch, disable adc_drc_en!\n",
					ret);
				pdata->adc_drc_en = false;
			} else {
				ret = of_property_read_u32_array(
					np, "adc-drc-coff", pdata->adc_drc_coff,
					ret);

				if (ret) {
					dev_warn(
						&i2c->dev,
						"adc-drc-coff property config array read failed, disable adc_drc_en!\n");
					pdata->adc_drc_en = false;
				}
			}
		}
	}

	// parse property dac-eq-en
	pdata->dac_eq_en = of_property_read_bool(np, "dac-eq-en");

	if (pdata->dac_eq_en) {
		// parse property dac-eq-coff
		ret = of_property_count_elems_of_size(np, "dac-eq-coff",
						sizeof(u32));

		if (ret < 0) {
			dev_warn(
				&i2c->dev,
				"dac-eq-coff property config array size read failed, disable dac_eq_en!\n");
			pdata->dac_eq_en = false;
		} else {
			for (i = 0; i < JY6311_DAC_EQ_BAND_NUMS; i++) {
				if (ret == (i + 1) * JY6311_EQ_BAND_COFF_NUMS) {
					break;
				}
			}

			if (i == JY6311_DAC_EQ_BAND_NUMS) {
				dev_warn(
					&i2c->dev,
					"dac-eq-coff property config array size %d unmatch, disable dac_eq_en!\n",
					ret);
				pdata->dac_eq_en = false;
			} else {
				ret = of_property_read_u32_array(
					np, "dac-eq-coff", pdata->dac_eq_coff,
					ret);

				if (ret) {
					dev_warn(
						&i2c->dev,
						"dac-eq-coff property config array read failed, disable dac_eq_en!\n");
					pdata->dac_eq_en = false;
				} else {
					pdata->dac_eq_band_nums = i + 1;
				}
			}
		}
	}

	// parse property dac-drc-en
	pdata->dac_drc_en = of_property_read_bool(np, "dac-drc-en");

	if (pdata->dac_drc_en) {
		// parse property dac-drc-coff
		ret = of_property_count_elems_of_size(np, "dac-drc-coff",
						sizeof(u32));

		if (ret < 0) {
			dev_warn(
				&i2c->dev,
				"dac-drc-coff property config array size read failed, disable dac_drc_en!\n");
			pdata->dac_drc_en = false;
		} else {
			if (ret != JY6311_DRC_COFF_NUMS) {
				dev_warn(
					&i2c->dev,
					"dac-drc-coff property config array size %d unmatch, disable dac_drc_en!\n",
					ret);
				pdata->dac_drc_en = false;
			} else {
				ret = of_property_read_u32_array(
					np, "dac-drc-coff", pdata->dac_drc_coff,
					ret);

				if (ret) {
					dev_warn(
						&i2c->dev,
						"dac-drc-coff property config array read failed, disable dac_drc_en!\n");
					pdata->dac_drc_en = false;
				}
			}
		}
	}
}

/* Compatible with Linux-6.3+ version */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 3, 0)
static int jy6311_i2c_probe(struct i2c_client *i2c)
#else
static int jy6311_i2c_probe(struct i2c_client *i2c,
				const struct i2c_device_id *id)
#endif
{
	struct jy6311_data *pdata = dev_get_platdata(&i2c->dev);
	struct jy6311_priv *jy6311;
	int ret;

	jy6311 = devm_kzalloc(&i2c->dev, sizeof(*jy6311), GFP_KERNEL);

	if (IS_ERR_OR_NULL(jy6311)) {
		dev_err(&i2c->dev, "Unable to allocate jy6311 private data\n");
		return -ENOMEM;
	}

	jy6311->regmap = devm_regmap_init_i2c(i2c, &jy6311_regmap);

	if (IS_ERR(jy6311->regmap)) {
		return PTR_ERR(jy6311->regmap);
	}

	if (pdata) {
		memcpy(&jy6311->pdata, pdata, sizeof(*pdata));
	} else if (i2c->dev.of_node) {
		jy6311_set_params_from_of(i2c, &jy6311->pdata);
	} else {
		dev_err(&i2c->dev, "Unable to allocate jy6311 private data\n");
	}

	i2c_set_clientdata(i2c, jy6311);

	/* reset chip */
	__JY6311_Chip_SoftReset(jy6311->regmap);
	JY6311_LOG_D("Chip[%d, 0x%02x] ADDA_DEBUG: 0x%02x\n",
					jy6311->pdata.codec_id, i2c->addr,
					JY6311_READ_REG(jy6311->regmap, JY6311_ADDA_DEBUG));

	ret = devm_snd_soc_register_component(
		&i2c->dev, soc_component_dev_jy6311[jy6311->pdata.codec_id],
		jy6311_dai[jy6311->pdata.codec_id], 1);

	if (ret < 0) {
		dev_err(&i2c->dev, "register jy6311 codec failed: %d\n", ret);
	}

	return ret;
}

static const struct of_device_id jy6311_of_match[] = {
	{
		.compatible = "amplore,amplore-jy6311",
	},
	{}
};
MODULE_DEVICE_TABLE(of, jy6311_of_match);

static struct i2c_driver jy6311_i2c_driver = {
				.driver = {
								.name = "amplore-jy6311",
								.of_match_table = jy6311_of_match,
				},
				.probe = jy6311_i2c_probe,
};

module_i2c_driver(jy6311_i2c_driver);

MODULE_DESCRIPTION("ASoC JY6311 driver");
MODULE_AUTHOR("Amplore");
MODULE_LICENSE("GPL");
MODULE_VERSION("1.0.0");
