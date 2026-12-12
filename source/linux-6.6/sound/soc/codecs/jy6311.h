/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright(c) 2024 ZhuHai AMPLORE Co.,Ltd. All rights reserved. */
/*
	* jy6311.h -- JY6311 ALSA SoC Audio driver
	*
	* Copyright (c) 2024 ZhuHai AMPLORE Ltd.
	*/

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef _JY6311_H_
#define _JY6311_H_

/* Includes ------------------------------------------------------------------*/

/** @addtogroup JY6311_Driver
		* @{
		*/

/* Exported Constants --------------------------------------------------------*/
/** @defgroup JY6311_Exported_Constants JY6311 Exported Constants
		* @brief    JY6311 Exported Constants
		* @{
		*/

/** @defgroup JY6311_Exported_Constants_Group1 JY6311 Common Constants Definition
		* @brief    JY6311 Common Constants Definition
		* @{
		*/

/**
		* @brief JY6311 debug level macro definition
		*/
#define JY6311_DBG_NONE (0) /*!< Debug None                         */
#define JY6311_DBG_ERROR (1) /*!< Debug Error                        */
#define JY6311_DBG_WARNING (2) /*!< Debug Warning                      */
#define JY6311_DBG_INFO (3) /*!< Debug Information                  */
#define JY6311_DBG_LOG (4) /*!< Debug Log                          */

/**
		* @brief JY6311 debug level user select
		* @note The debug information which is less than or equal to this debug level will be printed
		*/
#define JY6311_DBG_LVL (JY6311_DBG_LOG)

/**
		* @brief JY6311 delay ms user macro definition
		*/
#define JY6311_DELAY_MS_USER(ms) mdelay(ms)

/**
		* @brief  JY6311 I2C read byte function macro definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address to read
		* @return register read value
		*/
#define JY6311_I2C_READ_BYTE(regmap, reg) jy6311_i2c_read_byte(regmap, reg)

/**
		* @brief JY6311 PRIu32 macro Definition for linux kernel
		*/
#define PRIu32 "u"

/**
		* @brief JY6311 Chip Numbers Max Definition
		*/
#define JY6311_CHIP_NUMS_MAX (4)

/**
		* @brief JY6311 7bit I2C Address Definition
		*/
#define JY6311_I2C_ADDR_0 (0x44) /*!< JY6311 7bit I2C Address 0: 0x44    */
#define JY6311_I2C_ADDR_1 (0x45) /*!< JY6311 7bit I2C Address 1: 0x45    */

/**
		* @brief JY6311 ADC EQ Band numbers Definition
		*/
#define JY6311_ADC_EQ_BAND_NUMS (1)

/**
		* @brief JY6311 DAC EQ Band numbers Definition
		*/
#define JY6311_DAC_EQ_BAND_NUMS (3)

/**
		* @brief JY6311 EQ Band Coff numbers in int32_t Definition
		*/
#define JY6311_EQ_BAND_COFF_NUMS (5)

/**
		* @brief JY6311 DRC Coff numbers in int32_t Definition
		*/
#define JY6311_DRC_COFF_NUMS (8)

/**
		* @brief JY6311 DAC Digital Volume 0dB Register value Definition
		*/
#define JY6311_DAC_DIG_VOL_0dB (0xBF)

/**
		* @brief JY6311 Chip ID Definition
		*/
#define JY6311_CHIP_ID (0x12)

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Constants_Group2 JY6311 Register Bit Definition
		* @brief    JY6311 Register Bit Definition
		* @{
		*/

/* =========================================================  SRST  =========================================================== */
#define JY6311_SOFT_RESET_Pos\
	(0U) /*!< SOFT_RESET (Bit 0)                                         */
#define JY6311_SOFT_RESET_Msk\
	(0x1U) /*!< SOFT_RESET (Bitfield-Mask: 0x1)                            */

/* =======================================================  PWR_CTRL1  ======================================================== */
#define JY6311_POWER_VREF_BYP_Pos\
	(4U) /*!< VREF filter resistor bypass for test (Bit 4)               */
#define JY6311_POWER_VREF_BYP_Msk\
	(0x10U) /*!< VREF filter resistor bypass for test (Bitfield-Mask: 0x1)  */
#define JY6311_POWER_ALDO_VCTRL_Pos\
	(1U) /*!< ALDO output voltage control (Bit 1)                        */
#define JY6311_POWER_ALDO_VCTRL_Msk\
	(0xeU) /*!< ALDO output voltage control (Bitfield-Mask: 0x7)           */
#define JY6311_POWER_ALDO_EN_Pos\
	(0U) /*!< ALDO enable (Bit 0)                                        */
#define JY6311_POWER_ALDO_EN_Msk\
	(0x1U) /*!< ALDO enable (Bitfield-Mask: 0x1)                           */

/* =======================================================  PWR_CTRL2  ======================================================== */
#define JY6311_POWER_MICBIAS_BYP_Pos\
	(7U) /*!< MICBIAS regulator bypass (Bit 7)                           */
#define JY6311_POWER_MICBIAS_BYP_Msk\
	(0x80U) /*!< MICBIAS regulator bypass (Bitfield-Mask: 0x1)              */
#define JY6311_POWER_MICBIAS_CHOP_FREQ_Pos\
	(4U) /*!< MICBIAS chop frequency control@6144kHz (Bit 4)             */
#define JY6311_POWER_MICBIAS_CHOP_FREQ_Msk\
	(0x70U) /*!< MICBIAS chop frequency control@6144kHz (Bitfield-Mask: 0x7)*/
#define JY6311_POWER_MICBIAS_CHOP_EN_Pos\
	(3U) /*!< MICBIAS chop enable (Bit 3)                                */
#define JY6311_POWER_MICBIAS_CHOP_EN_Msk\
	(0x8U) /*!< MICBIAS chop enable (Bitfield-Mask: 0x1)                   */
#define JY6311_POWER_MICBIAS_VCTRL_Pos\
	(1U) /*!< MICBIAS output voltage contro (Bit 1)                      */
#define JY6311_POWER_MICBIAS_VCTRL_Msk\
	(0x6U) /*!< MICBIAS output voltage contro (Bitfield-Mask: 0x3)         */
#define JY6311_POWER_MICBIAS_EN_Pos\
	(0U) /*!< MICBIAS enable (Bit 0)                                     */
#define JY6311_POWER_MICBIAS_EN_Msk\
	(0x1U) /*!< MICBIAS enable (Bitfield-Mask: 0x1)                        */

/* =======================================================  PLL_CTRL  ========================================================= */
#define JY6311_PLL_CP_ITRIM_Pos\
	(6U) /*!< PLL Charge pump bias current control (Bit 6)               */
#define JY6311_PLL_CP_ITRIM_Msk\
	(0xc0U) /*!< PLL Charge pump bias current control (Bitfield-Mask: 0x3)  */
#define JY6311_PLL_LDO_VCTRL_Pos\
	(2U) /*!< PLL LDO output selection (Bit 2)                           */
#define JY6311_PLL_LDO_VCTRL_Msk\
	(0xcU) /*!< PLL LDO output selection (Bitfield-Mask: 0x3)              */
#define JY6311_PLL_LDO_EN_Pos\
	(1U) /*!< PLL LDO circuit enable (Bit 1)                             */
#define JY6311_PLL_LDO_EN_Msk\
	(0x2U) /*!< PLL LDO circuit enable (Bitfield-Mask: 0x1)                */
#define JY6311_PLL_EN_Pos\
	(0U) /*!< PLL circuit Enable (Bit 0)                                 */
#define JY6311_PLL_EN_Msk\
	(0x1U) /*!< PLL circuit Enable (Bitfield-Mask: 0x1)                    */

/* =======================================================  PLL_CFG1  ========================================================= */
#define JY6311_PLL_P_DIV_Pos\
	(0U) /*!< PLL pre divider control (Bit 0)                            */
#define JY6311_PLL_P_DIV_Msk\
	(0x1fU) /*!< PLL pre divider control (Bitfield-Mask: 0x1f)              */

/* =======================================================  PLL_CFG2  ========================================================= */
#define JY6311_PLL_N_DIV_Pos\
	(0U) /*!< PLL feedback divider control (Bit 0)                       */
#define JY6311_PLL_N_DIV_Msk\
	(0xffU) /*!< PLL feedback divider control (Bitfield-Mask: 0xff)         */

/* =======================================================  PLL_CFG3  ========================================================= */
#define JY6311_PLL_M_DIV_Pos\
	(0U) /*!< PLL post divider control (Bit 0)                           */
#define JY6311_PLL_M_DIV_Msk\
	(0xfU) /*!< PLL post divider control (Bitfield-Mask: 0xf)              */

/* ======================================================  SYSCLK_CTRL  ======================================================= */
#define JY6311_PLLCLK_SRC_Pos\
	(4U) /*!< PLL Clock Source Select (Bit 4)                            */
#define JY6311_PLLCLK_SRC_Msk\
	(0x10U) /*!< PLL Clock Source Select (Bitfield-Mask: 0x1)               */
#define JY6311_PLLCLK_EN_Pos\
	(3U) /*!< PLLCLK Enable (Bit 3)                                      */
#define JY6311_PLLCLK_EN_Msk\
	(0x8U) /*!< PLLCLK Enable (Bitfield-Mask: 0x1)                         */
#define JY6311_SYSCLK_SRC_Pos\
	(1U) /*!< System Clock Source Select (Bit 1)                         */
#define JY6311_SYSCLK_SRC_Msk\
	(0x6U) /*!< System Clock Source Select (Bitfield-Mask: 0x3)            */
#define JY6311_SYSCLK_EN_Pos\
	(0U) /*!< SYSCLK Enable (Bit 0)                                      */
#define JY6311_SYSCLK_EN_Msk\
	(0x1U) /*!< SYSCLK Enable (Bitfield-Mask: 0x1)                         */

/* ======================================================  MODCLK_EN  ========================================================= */
#define JY6311_DAC_DSP_CLK_EN_Pos\
	(7U) /*!< DAC Biquad/DRC clock Enable (Bit 7)                        */
#define JY6311_DAC_DSP_CLK_EN_Msk\
	(0x80U) /*!< DAC Biquad/DRC clock Enable (Bitfield-Mask: 0x1)           */
#define JY6311_DAC_DIGITAL_CLK_EN_Pos\
	(6U) /*!< DAC digital clock Enable (Bit 6)                           */
#define JY6311_DAC_DIGITAL_CLK_EN_Msk\
	(0x40U) /*!< DAC digital clock Enable (Bitfield-Mask: 0x1)              */
#define JY6311_DAC_ANALOG_CLK_EN_Pos\
	(5U) /*!< DAC analog clock Enable (Bit 5)                            */
#define JY6311_DAC_ANALOG_CLK_EN_Msk\
	(0x20U) /*!< DAC analog clock Enable (Bitfield-Mask: 0x1)               */
#define JY6311_DAC_PATH_CLK_EN_Pos\
	(4U) /*!< DAC path clock Enable (Bit 4)                              */
#define JY6311_DAC_PATH_CLK_EN_Msk\
	(0x10U) /*!< DAC path clock Enable (Bitfield-Mask: 0x1)                 */
#define JY6311_ADC_DSP_CLK_EN_Pos\
	(3U) /*!< ADC Biquad/DRC clock Enable (Bit 3)                        */
#define JY6311_ADC_DSP_CLK_EN_Msk\
	(0x8U) /*!< ADC Biquad/DRC clock Enable (Bitfield-Mask: 0x1)           */
#define JY6311_ADC_DIGITAL_CLK_EN_Pos\
	(2U) /*!< ADC digital clock Enable (Bit 2)                           */
#define JY6311_ADC_DIGITAL_CLK_EN_Msk\
	(0x4U) /*!< ADC digital clock Enable (Bitfield-Mask: 0x1)              */
#define JY6311_ADC_ANALOG_CLK_EN_Pos\
	(1U) /*!< ADC analog clock Enable (Bit 1)                            */
#define JY6311_ADC_ANALOG_CLK_EN_Msk\
	(0x2U) /*!< ADC analog clock Enable (Bitfield-Mask: 0x1)               */
#define JY6311_ADC_PATH_CLK_EN_Pos\
	(0U) /*!< ADC path clock Enable (Bit 0)                              */
#define JY6311_ADC_PATH_CLK_EN_Msk\
	(0x1U) /*!< ADC path clock Enable (Bitfield-Mask: 0x1)                 */
#define JY6311_DAC_MODULE_CLK_ALL_EN_Pos\
	(4U) /*!< DAC module clock all Enable (Bit 4)                        */
#define JY6311_DAC_MODULE_CLK_ALL_EN_Msk\
	(0xf0U) /*!< DAC module clock all Enable (Bitfield-Mask: 0xf)           */
#define JY6311_ADC_MODULE_CLK_ALL_EN_Pos\
	(0U) /*!< ADC module clock all Enable (Bit 0)                        */
#define JY6311_ADC_MODULE_CLK_ALL_EN_Msk\
	(0xfU) /*!< ADC module clock all Enable (Bitfield-Mask: 0xf)           */

/* =======================================================  ADDA_FS  ========================================================== */
#define JY6311_ADC_FS_Pos\
	(4U) /*!< The ADC frequency of sample (Bit 4)                        */
#define JY6311_ADC_FS_Msk\
	(0x70U) /*!< The ADC frequency of sample (Bitfield-Mask: 0x7)           */
#define JY6311_DAC_FS_Pos\
	(0U) /*!< The DAC frequency of sample (Bit 0)                        */
#define JY6311_DAC_FS_Msk\
	(0x7U) /*!< The DAC frequency of sample (Bitfield-Mask: 0x7)           */

/* =====================================================  ADC_CLK_CTRL  ======================================================= */
#define JY6311_ADC_OSR_Pos\
	(4U) /*!< ADC Oversampling Ratio (Bit 4)                             */
#define JY6311_ADC_OSR_Msk\
	(0x30U) /*!< ADC Oversampling Ratio (Bitfield-Mask: 0x3)                */
#define JY6311_ADC_DIV_Pos\
	(0U) /*!< ADC_DCLK divide ratio from SYS_CLK (Bit 0)                 */
#define JY6311_ADC_DIV_Msk\
	(0xfU) /*!< ADC_DCLK divide ratio from SYS_CLK (Bitfield-Mask: 0xf)    */

/* =====================================================  DAC_CLK_CTRL  ======================================================= */
#define JY6311_DAC_OSR_Pos\
	(4U) /*!< DAC Oversampling Ratio (Bit 4)                             */
#define JY6311_DAC_OSR_Msk\
	(0x30U) /*!< DAC Oversampling Ratio (Bitfield-Mask: 0x3)                */
#define JY6311_DAC_DIV_Pos\
	(0U) /*!< DAC_DCLK divide ratio from SYS_CLK (Bit 0)                 */
#define JY6311_DAC_DIV_Msk\
	(0xfU) /*!< DAC_DCLK divide ratio from SYS_CLK (Bitfield-Mask: 0xf)    */

/* =======================================================  I2S_CTRL  ========================================================= */
#define JY6311_MCLK_IO_Pos\
	(6U) /*!< MCLK IO config (Bit 6)                                     */
#define JY6311_MCLK_IO_Msk\
	(0xc0U) /*!< MCLK IO config (Bitfield-Mask: 0x3)                        */
#define JY6311_I2S_ROLE_Pos\
	(3U) /*!< I2S Role config (Bit 3)                                    */
#define JY6311_I2S_ROLE_Msk\
	(0x8U) /*!< I2S Role config (Bitfield-Mask: 0x1)                       */
#define JY6311_I2S_TXEN_Pos\
	(2U) /*!< I2S Transmitter Block Enable (Bit 2)                       */
#define JY6311_I2S_TXEN_Msk\
	(0x4U) /*!< I2S Transmitter Block Enable (Bitfield-Mask: 0x1)          */
#define JY6311_I2S_RXEN_Pos\
	(1U) /*!< I2S Receiver Block Enable (Bit 1)                          */
#define JY6311_I2S_RXEN_Msk\
	(0x2U) /*!< I2S Receiver Block Enable (Bitfield-Mask: 0x1)             */
#define JY6311_I2S_EN_Pos\
	(0U) /*!< I2S Interface Enable (Bit 0)                               */
#define JY6311_I2S_EN_Msk\
	(0x1U) /*!< I2S Interface Enable (Bitfield-Mask: 0x1)                  */

/* =======================================================  I2S_FMT1  ========================================================= */
#define JY6311_BCLK_DIV_Pos\
	(0U) /*!< BCLK divide from SYSCLK (Bit 0)                            */
#define JY6311_BCLK_DIV_Msk\
	(0xfU) /*!< BCLK divide from SYSCLK (Bitfield-Mask: 0xf)               */

/* =======================================================  I2S_FMT2  ========================================================= */
#define JY6311_LRCK_DIV_Pos\
	(0U) /*!< LRCK period numbers of BCLK (Bit 0)                        */
#define JY6311_LRCK_DIV_Msk\
	(0xffU) /*!< LRCK period numbers of BCLK (Bitfield-Mask: 0xff)          */

/* =======================================================  I2S_FMT3  ========================================================= */
#define JY6311_BCLK_POLARITY_Pos\
	(7U) /*!< BCLK POLARITY (Bit 7)                                      */
#define JY6311_BCLK_POLARITY_Msk\
	(0x80U) /*!< BCLK POLARITY (Bitfield-Mask: 0x1)                         */
#define JY6311_LRCK_POLARITY_Pos\
	(6U) /*!< LRCK POLARITY (Bit 6)                                      */
#define JY6311_LRCK_POLARITY_Msk\
	(0x40U) /*!< LRCK POLARITY (Bitfield-Mask: 0x1)                         */
#define JY6311_MODE_SEL_Pos\
	(4U) /*!< Mode Selection (Bit 4)                                     */
#define JY6311_MODE_SEL_Msk\
	(0x30U) /*!< Mode Selection (Bitfield-Mask: 0x3)                        */
#define JY6311_WL_Pos\
	(2U) /*!< Word Length (Bit 2)                                        */
#define JY6311_WL_Msk\
	(0xcU) /*!< Word Length (Bitfield-Mask: 0x3)                           */
#define JY6311_TX_WORD_HIZ_Pos\
	(1U) /*!< TX WORD HIZ (Bit 1)                                        */
#define JY6311_TX_WORD_HIZ_Msk\
	(0x2U) /*!< TX WORD HIZ (Bitfield-Mask: 0x1)                           */
#define JY6311_TX_STATE_Pos\
	(0U) /*!< TX STATE (Bit 0)                                           */
#define JY6311_TX_STATE_Msk\
	(0x1U) /*!< TX STATE (Bitfield-Mask: 0x1)                              */

/* =====================================================  I2S_TX_CTRL  ======================================================== */
#define JY6311_TX_SLOT_EN_Pos\
	(4U) /*!< TX SLOT Enable (Bit 4)                                     */
#define JY6311_TX_SLOT_EN_Msk\
	(0x30U) /*!< TX SLOT Enable (Bitfield-Mask: 0x3)                        */
#define JY6311_TX_SLOT1_EN_Pos\
	(5U) /*!< TX SLOT1 Enable (Bit 5)                                    */
#define JY6311_TX_SLOT1_EN_Msk\
	(0x20U) /*!< TX SLOT1 Enable (Bitfield-Mask: 0x1)                       */
#define JY6311_TX_SLOT0_EN_Pos\
	(4U) /*!< TX SLOT0 Enable (Bit 4)                                    */
#define JY6311_TX_SLOT0_EN_Msk\
	(0x10U) /*!< TX SLOT0 Enable (Bitfield-Mask: 0x1)                       */
#define JY6311_TX_SLOT1_MAP_Pos\
	(2U) /*!< TX SLOT1 MAP (Bit 2)                                       */
#define JY6311_TX_SLOT1_MAP_Msk\
	(0x4U) /*!< TX SLOT1 MAP (Bitfield-Mask: 0x1)                          */
#define JY6311_TX_SLOT0_MAP_Pos\
	(1U) /*!< TX SLOT0 MAP (Bit 1)                                       */
#define JY6311_TX_SLOT0_MAP_Msk\
	(0x2U) /*!< TX SLOT0 MAP (Bitfield-Mask: 0x1)                          */
#define JY6311_TX_SLOT_SEL_Pos\
	(0U) /*!< TX data line Slot number Select (Bit 0)                    */
#define JY6311_TX_SLOT_SEL_Msk\
	(0x1U) /*!< TX data line Slot number Select (Bitfield-Mask: 0x1)       */

/* =====================================================  I2S_RX_CTRL  ======================================================== */
#define JY6311_RXR_MAP_Pos\
	(2U) /*!< RX right data Mapping source (Bit 2)                       */
#define JY6311_RXR_MAP_Msk\
	(0x4U) /*!< RX right data Mapping source (Bitfield-Mask: 0x1)          */
#define JY6311_RXL_MAP_Pos\
	(1U) /*!< RX left data Mapping source (Bit 1)                        */
#define JY6311_RXL_MAP_Msk\
	(0x2U) /*!< RX left data Mapping source (Bitfield-Mask: 0x1)           */
#define JY6311_RX_SLOT_SEL_Pos\
	(0U) /*!< RX data line Slot number Select (Bit 0)                    */
#define JY6311_RX_SLOT_SEL_Msk\
	(0x1U) /*!< RX data line Slot number Select (Bitfield-Mask: 0x1)       */

/* =====================================================  I2S_TXM_CTRL  ======================================================= */
#define JY6311_TX_MIXR_GAIN_Pos\
	(6U) /*!< I2S TX right mixer gain control (Bit 6)                    */
#define JY6311_TX_MIXR_GAIN_Msk\
	(0xc0U) /*!< I2S TX right mixer gain control (Bitfield-Mask: 0x3)       */
#define JY6311_TX_MIXR_SRC_Pos\
	(4U) /*!< I2S TX right mixer source control (Bit 4)                  */
#define JY6311_TX_MIXR_SRC_Msk\
	(0x30U) /*!< I2S TX right mixer source control (Bitfield-Mask: 0x3)     */
#define JY6311_TX_MIXL_GAIN_Pos\
	(2U) /*!< I2S TX left mixer gain control (Bit 2)                     */
#define JY6311_TX_MIXL_GAIN_Msk\
	(0xcU) /*!< I2S TX left mixer gain control (Bitfield-Mask: 0x3)        */
#define JY6311_TX_MIXL_SRC_Pos\
	(0U) /*!< I2S TX left mixer source control (Bit 0)                   */
#define JY6311_TX_MIXL_SRC_Msk\
	(0x3U) /*!< I2S TX left mixer source control (Bitfield-Mask: 0x3)      */

#define JY6311_TX_MIXR_GAIN_DAC_LOOP_Pos\
	(7U) /*!< I2S TXR mixer gain DAC_LOOP control (Bit 7)                */
#define JY6311_TX_MIXR_GAIN_DAC_LOOP_Msk\
	(0x80U) /*!< I2S TXR mixer gain DAC_LOOP control (Bitfield-Mask: 0x1)   */
#define JY6311_TX_MIXR_GAIN_ADC_DO_Pos\
	(6U) /*!< I2S TXR mixer gain ADC_DO control (Bit 6)                  */
#define JY6311_TX_MIXR_GAIN_ADC_DO_Msk\
	(0x40U) /*!< I2S TXR mixer gain ADC_DO control (Bitfield-Mask: 0x1)     */
#define JY6311_TX_MIXR_SRC_DAC_LOOP_Pos\
	(5U) /*!< I2S TXR mixer source DAC_LOOP control (Bit 5)              */
#define JY6311_TX_MIXR_SRC_DAC_LOOP_Msk\
	(0x20U) /*!< I2S TXR mixer source DAC_LOOP control (Bitfield-Mask: 0x1) */
#define JY6311_TX_MIXR_SRC_ADC_DO_Pos\
	(4U) /*!< I2S TXR mixer source ADC_DO control (Bit 4)                */
#define JY6311_TX_MIXR_SRC_ADC_DO_Msk\
	(0x10U) /*!< I2S TXR mixer source ADC_DO control (Bitfield-Mask: 0x1)   */
#define JY6311_TX_MIXL_GAIN_DAC_DI_Pos\
	(3U) /*!< I2S TXL mixer gain DAC_DI control (Bit 3)                  */
#define JY6311_TX_MIXL_GAIN_DAC_DI_Msk\
	(0x8U) /*!< I2S TXL mixer gain DAC_DI control (Bitfield-Mask: 0x1)     */
#define JY6311_TX_MIXL_GAIN_ADC_DO_Pos\
	(2U) /*!< I2S TXL mixer gain ADC_DO control (Bit 2)                  */
#define JY6311_TX_MIXL_GAIN_ADC_DO_Msk\
	(0x4U) /*!< I2S TXL mixer gain ADC_DO control (Bitfield-Mask: 0x1)     */
#define JY6311_TX_MIXL_SRC_DAC_DI_Pos\
	(1U) /*!< I2S TXL mixer source DAC_DI control (Bit 1)                */
#define JY6311_TX_MIXL_SRC_DAC_DI_Msk\
	(0x2U) /*!< I2S TXL mixer source DAC_DI control (Bitfield-Mask: 0x1)   */
#define JY6311_TX_MIXL_SRC_ADC_DO_Pos\
	(0U) /*!< I2S TXL mixer source ADC_DO control (Bit 0)                */
#define JY6311_TX_MIXL_SRC_ADC_DO_Msk\
	(0x1U) /*!< I2S TXL mixer source ADC_DO control (Bitfield-Mask: 0x1)   */

/* =====================================================  I2S_RXM_CTRL  ======================================================= */
#define JY6311_RX_MIX_GAIN_Pos\
	(2U) /*!< I2S RX mixer gain control (Bit 2)                          */
#define JY6311_RX_MIX_GAIN_Msk\
	(0xcU) /*!< I2S RX mixer gain control (Bitfield-Mask: 0x3)             */
#define JY6311_RX_MIX_SRC_Pos\
	(0U) /*!< I2S RX mixer source control (Bit 0)                        */
#define JY6311_RX_MIX_SRC_Msk\
	(0x3U) /*!< I2S RX mixer source control (Bitfield-Mask: 0x3)           */

#define JY6311_RX_MIX_GAIN_RXR_Pos\
	(3U) /*!< I2S RX mixer gain RXR control (Bit 3)                      */
#define JY6311_RX_MIX_GAIN_RXR_Msk\
	(0x8U) /*!< I2S RX mixer gain RXR control (Bitfield-Mask: 0x1)         */
#define JY6311_RX_MIX_GAIN_RXL_Pos\
	(2U) /*!< I2S RX mixer gain RXL control (Bit 2)                      */
#define JY6311_RX_MIX_GAIN_RXL_Msk\
	(0x4U) /*!< I2S RX mixer gain RXL control (Bitfield-Mask: 0x1)         */
#define JY6311_RX_MIX_SRC_RXR_Pos\
	(1U) /*!< I2S RX mixer source RXR control (Bit 1)                    */
#define JY6311_RX_MIX_SRC_RXR_Msk\
	(0x2U) /*!< I2S RX mixer source RXR control (Bitfield-Mask: 0x1)       */
#define JY6311_RX_MIX_SRC_RXL_Pos\
	(0U) /*!< I2S RX mixer source RXL control (Bit 0)                    */
#define JY6311_RX_MIX_SRC_RXL_Msk\
	(0x1U) /*!< I2S RX mixer source RXL control (Bitfield-Mask: 0x1)       */

/* =====================================================  I2S_PAD_CTRL  ======================================================= */
#define JY6311_I2S_PAD_DRV_LEVEL_Pos\
	(6U) /*!< I2S PAD driver level (Bit 6)                               */
#define JY6311_I2S_PAD_DRV_LEVEL_Msk\
	(0xc0U) /*!< I2S PAD driver level (Bitfield-Mask: 0x3)                  */
#define JY6311_DMICDAT_PAD_DIS_Pos\
	(5U) /*!< DMICDAT pad disable (Bit 5)                                */
#define JY6311_DMICDAT_PAD_DIS_Msk\
	(0x20U) /*!< DMICDAT pad disable (Bitfield-Mask: 0x1)                   */
#define JY6311_SDOUT_PAD_DIS_Pos\
	(4U) /*!< SDOUT pad disable (Bit 4)                                  */
#define JY6311_SDOUT_PAD_DIS_Msk\
	(0x10U) /*!< SDOUT pad disable (Bitfield-Mask: 0x1)                     */
#define JY6311_SDIN_PAD_DIS_Pos\
	(3U) /*!< SDIN pad disable (Bit 3)                                   */
#define JY6311_SDIN_PAD_DIS_Msk\
	(0x8U) /*!< SDIN pad disable (Bitfield-Mask: 0x1)                      */
#define JY6311_LRCK_PAD_DIS_Pos\
	(2U) /*!< LRCK pad disable (Bit 2)                                   */
#define JY6311_LRCK_PAD_DIS_Msk\
	(0x4U) /*!< LRCK pad disable (Bitfield-Mask: 0x1)                      */
#define JY6311_BCLK_PAD_DIS_Pos\
	(1U) /*!< BCLK pad disable (Bit 1)                                   */
#define JY6311_BCLK_PAD_DIS_Msk\
	(0x2U) /*!< BCLK pad disable (Bitfield-Mask: 0x1)                      */
#define JY6311_MCLK_PAD_DIS_Pos\
	(0U) /*!< MCLK pad disable (Bit 0)                                   */
#define JY6311_MCLK_PAD_DIS_Msk\
	(0x1U) /*!< MCLK pad disable (Bitfield-Mask: 0x1)                      */

#define JY6311_I2S_ALL_PAD_DIS_Pos\
	(0U) /*!< I2S All pad disable (Bit 0)                                */
#define JY6311_I2S_ALL_PAD_DIS_Msk\
	(0x1fU) /*!< I2S All pad disable (Bitfield-Mask: 0x1f)                  */

/* =====================================================  ADC_DIG_CTRL  ======================================================= */
#define JY6311_PDM_IO_Pos\
	(7U) /*!< PDM IO multiplexing function select (Bit 7)                */
#define JY6311_PDM_IO_Msk\
	(0x80U) /*!< PDM IO multiplexing function select (Bitfield-Mask: 0x1)   */
#define JY6311_ADOUT_DLY_Pos\
	(5U) /*!< ADC Delay Function (Bit 5)                                 */
#define JY6311_ADOUT_DLY_Msk\
	(0x60U) /*!< ADC Delay Function (Bitfield-Mask: 0x3)                    */
#define JY6311_PDM_TIMING_Pos\
	(4U) /*!< PDM timing control (Bit 4)                                 */
#define JY6311_PDM_TIMING_Msk\
	(0x10U) /*!< PDM timing control (Bitfield-Mask: 0x1)                    */
#define JY6311_PDM_EN_Pos\
	(3U) /*!< PDM interface Enable (Bit 3)                               */
#define JY6311_PDM_EN_Msk\
	(0x8U) /*!< PDM interface Enable (Bitfield-Mask: 0x1)                  */
#define JY6311_ADC_HPF_EN_Pos\
	(2U) /*!< ADC digital HPF enable (Bit 2)                             */
#define JY6311_ADC_HPF_EN_Msk\
	(0x4U) /*!< ADC digital HPF enable (Bitfield-Mask: 0x1)                */
#define JY6311_ADC_DITHEN_Pos\
	(1U) /*!< ADC dithering enable (Bit 1)                               */
#define JY6311_ADC_DITHEN_Msk\
	(0x2U) /*!< ADC dithering enable (Bitfield-Mask: 0x1)                  */
#define JY6311_ADC_DIG_EN_Pos\
	(0U) /*!< ADC digital part enable (Bit 0)                            */
#define JY6311_ADC_DIG_EN_Msk\
	(0x1U) /*!< ADC digital part enable (Bitfield-Mask: 0x1)               */

/* =====================================================  ADC_HPF_COEF  ======================================================= */
#define JY6311_ADC_COEF_Pos\
	(0U) /*!< ADC HPF Coefficient (Bit 0)                                */
#define JY6311_ADC_COEF_Msk\
	(0x7U) /*!< ADC HPF Coefficient (Bitfield-Mask: 0x7)                   */

/* =====================================================  ADC_DVC_CTRL  ======================================================= */
#define JY6311_ADC_DIG_VOL_Pos\
	(0U) /*!< ADC Digital Volume Control (Bit 0)                         */
#define JY6311_ADC_DIG_VOL_Msk\
	(0xffU) /*!< ADC Digital Volume Control (Bitfield-Mask: 0xff)           */

/* ======================================================  ADC_SMUTE  ========================================================= */
#define JY6311_ADC_ZERO_CROSS_EN_Pos\
	(4U) /*!< ADC Zero-cross enable (Bit 4)                              */
#define JY6311_ADC_ZERO_CROSS_EN_Msk\
	(0x10U) /*!< ADC Zero-cross enable (Bitfield-Mask: 0x1)                 */
#define JY6311_ADC_SOFT_VOL_RATE_Pos\
	(1U) /*!< ADC Volume ramp rate (Bit 1)                               */
#define JY6311_ADC_SOFT_VOL_RATE_Msk\
	(0xeU) /*!< ADC Volume ramp rate (Bitfield-Mask: 0x7)                  */
#define JY6311_ADC_SOFT_VOL_EN_Pos\
	(0U) /*!< ADC Soft volume enable (Bit 0)                             */
#define JY6311_ADC_SOFT_VOL_EN_Msk\
	(0x1U) /*!< ADC Soft volume enable (Bitfield-Mask: 0x1)                */

/* =====================================================  ADC_EQ_CTRL  ======================================================== */
#define JY6311_ADC_EQ1_EN_Pos\
	(0U) /*!< ADC band-1 EQ enable (Bit 0)                               */
#define JY6311_ADC_EQ1_EN_Msk\
	(0x1U) /*!< ADC band-1 EQ enable (Bitfield-Mask: 0x1)                  */

/* ====================================================  ADC_DRC_CTRL  ======================================================== */
#define JY6311_ADC_DRC_SMTH_MODE_Pos\
	(2U) /*!< ADC DRC smooth filter mode (Bit 2)                         */
#define JY6311_ADC_DRC_SMTH_MODE_Msk\
	(0x4U) /*!< ADC DRC smooth filter mode (Bitfield-Mask: 0x1)            */
#define JY6311_ADC_DRC_SMTH_EN_Pos\
	(1U) /*!< ADC DRC smooth filter enable (Bit 1)                       */
#define JY6311_ADC_DRC_SMTH_EN_Msk\
	(0x2U) /*!< ADC DRC smooth filter enable (Bitfield-Mask: 0x1)          */
#define JY6311_ADC_DRC_EN_Pos\
	(0U) /*!< ADC DRC enable (Bit 0)                                     */
#define JY6311_ADC_DRC_EN_Msk\
	(0x1U) /*!< ADC DRC enable (Bitfield-Mask: 0x1)                        */

/* ===================================================  ADC_PEAK_CTRL  ======================================================== */
#define JY6311_ADC_DRC_PEAK_AT_Pos\
	(4U) /*!< ADC DRC peak filter attack time (Bit 4)                    */
#define JY6311_ADC_DRC_PEAK_AT_Msk\
	(0xf0U) /*!< ADC DRC peak filter attack time (Bitfield-Mask: 0xf)       */
#define JY6311_ADC_DRC_PEAK_RT_Pos\
	(0U) /*!< ADC DRC peak filter release time (Bit 0)                   */
#define JY6311_ADC_DRC_PEAK_RT_Msk\
	(0xfU) /*!< ADC DRC peak filter release time (Bitfield-Mask: 0xf)      */

/* ====================================================  ADC_ATK_TIME  ======================================================== */
#define JY6311_ADC_DRC_ATK_TIME_Pos\
	(4U) /*!< ADC DRC attack time control (Bit 4)                        */
#define JY6311_ADC_DRC_ATK_TIME_Msk\
	(0xf0U) /*!< ADC DRC attack time control (Bitfield-Mask: 0xf)           */
#define JY6311_ADC_DRC_DCY_TIME_Pos\
	(0U) /*!< ADC DRC decay time control (Bit 0)                         */
#define JY6311_ADC_DRC_DCY_TIME_Msk\
	(0xfU) /*!< ADC DRC decay time control (Bitfield-Mask: 0xf)            */

/* ====================================================  ADC_DRC_THD1  ======================================================== */
#define JY6311_ADC_DRC_LMT_THD_Pos\
	(0U) /*!< ADC DRC limiter threshold (Bit 0)                          */
#define JY6311_ADC_DRC_LMT_THD_Msk\
	(0x1fU) /*!< ADC DRC limiter threshold (Bitfield-Mask: 0x1f)            */

/* ====================================================  ADC_DRC_THD2  ======================================================== */
#define JY6311_ADC_DRC_CMP_THD_Pos\
	(0U) /*!< ADC DRC compressor threshold (Bit 0)                       */
#define JY6311_ADC_DRC_CMP_THD_Msk\
	(0x3fU) /*!< ADC DRC compressor threshold (Bitfield-Mask: 0x3f)         */

/* ====================================================  ADC_DRC_THD3  ======================================================== */
#define JY6311_ADC_DRC_EXP_THD_Pos\
	(0U) /*!< ADC DRC expander threshold (Bit 0)                         */
#define JY6311_ADC_DRC_EXP_THD_Msk\
	(0x3fU) /*!< ADC DRC expander threshold (Bitfield-Mask: 0x3f)           */

/* ====================================================  ADC_DRC_THD4  ======================================================== */
#define JY6311_ADC_DRC_NG_THD_Pos\
	(0U) /*!< ADC DRC noise gate threshold (Bit 0)                       */
#define JY6311_ADC_DRC_NG_THD_Msk\
	(0x3fU) /*!< ADC DRC noise gate threshold (Bitfield-Mask: 0x3f)         */

/* ====================================================  ADC_DRC_SLP1  ======================================================== */
#define JY6311_ADC_DRC_LMT_SLP_Pos\
	(4U) /*!< ADC DRC limiter slope (Bit 4)                              */
#define JY6311_ADC_DRC_LMT_SLP_Msk\
	(0x70U) /*!< ADC DRC limiter slope (Bitfield-Mask: 0x7)                 */
#define JY6311_ADC_DRC_CMP_SLP_Pos\
	(0U) /*!< ADC DRC compressor slope (Bit 0)                           */
#define JY6311_ADC_DRC_CMP_SLP_Msk\
	(0x7U) /*!< ADC DRC compressor slope (Bitfield-Mask: 0x7)              */

/* ====================================================  ADC_DRC_SLP2  ======================================================== */
#define JY6311_ADC_DRC_EXP_SLP_Pos\
	(6U) /*!< ADC DRC expander slope (Bit 6)                             */
#define JY6311_ADC_DRC_EXP_SLP_Msk\
	(0xc0U) /*!< ADC DRC expander slope (Bitfield-Mask: 0x3)                */
#define JY6311_ADC_DRC_NG_SLP_Pos\
	(4U) /*!< ADC DRC noise gate slope (Bit 4)                           */
#define JY6311_ADC_DRC_NG_SLP_Msk\
	(0x30U) /*!< ADC DRC noise gate slope (Bitfield-Mask: 0x3)              */
#define JY6311_ADC_DRC_GAIN_Pos\
	(0U) /*!< ADC DRC makeup gain (Bit 0)                                */
#define JY6311_ADC_DRC_GAIN_Msk\
	(0xfU) /*!< ADC DRC makeup gain (Bitfield-Mask: 0xf)                   */

/* ====================================================  DAC_DIG_CTRL  ======================================================== */
#define JY6311_DAC_DITHSEL_Pos\
	(2U) /*!< DAC dithering amplitude selection (Bit 2)                  */
#define JY6311_DAC_DITHSEL_Msk\
	(0xcU) /*!< DAC dithering amplitude selection (Bitfield-Mask: 0x3)     */
#define JY6311_DAC_DITHEN_Pos\
	(1U) /*!< DAC dithering enable (Bit 1)                               */
#define JY6311_DAC_DITHEN_Msk\
	(0x2U) /*!< DAC dithering enable (Bitfield-Mask: 0x1)                  */
#define JY6311_DAC_DIG_EN_Pos\
	(0U) /*!< DAC Digital part enable (Bit 0)                            */
#define JY6311_DAC_DIG_EN_Msk\
	(0x1U) /*!< DAC Digital part enable (Bitfield-Mask: 0x1)               */

/* ====================================================  DAC_DVC_CTRL  ======================================================== */
#define JY6311_DAC_DIG_VOL_Pos\
	(0U) /*!< DAC Digital Volume Control (Bit 0)                         */
#define JY6311_DAC_DIG_VOL_Msk\
	(0xffU) /*!< DAC Digital Volume Control (Bitfield-Mask: 0xff)           */

/* =====================================================  DAC_SMUTE  ========================================================== */
#define JY6311_DAC_AMUTE_EN_Pos\
	(5U) /*!< DAC Auto Mute Enable Control (Bit 5)                       */
#define JY6311_DAC_AMUTE_EN_Msk\
	(0x20U) /*!< DAC Auto Mute Enable Control (Bitfield-Mask: 0x1)          */
#define JY6311_DAC_ZERO_CROSS_EN_Pos\
	(4U) /*!< DAC Zero-cross enable (Bit 4)                              */
#define JY6311_DAC_ZERO_CROSS_EN_Msk\
	(0x10U) /*!< DAC Zero-cross enable (Bitfield-Mask: 0x1)                 */
#define JY6311_DAC_SOFT_VOL_RATE_Pos\
	(1U) /*!< DAC volume ramp rate  (Bit 1)                              */
#define JY6311_DAC_SOFT_VOL_RATE_Msk\
	(0xeU) /*!< DAC volume ramp rate  (Bitfield-Mask: 0x7)                 */
#define JY6311_DAC_SOFT_VOL_EN_Pos\
	(0U) /*!< DAC Soft volume enable (Bit 0)                             */
#define JY6311_DAC_SOFT_VOL_EN_Msk\
	(0x1U) /*!< DAC Soft volume enable (Bitfield-Mask: 0x1)                */

/* ===================================================  DAC_DMIX_CTRL  ======================================================== */
#define JY6311_DAC_DMX_GAIN_Pos\
	(2U) /*!< DAC digital mixer gain control (Bit 2)                     */
#define JY6311_DAC_DMX_GAIN_Msk\
	(0xcU) /*!< DAC digital mixer gain control (Bitfield-Mask: 0x3)        */
#define JY6311_DAC_DMX_SRC_Pos\
	(0U) /*!< DAC digital mixer source select (Bit 0)                    */
#define JY6311_DAC_DMX_SRC_Msk\
	(0x3U) /*!< DAC digital mixer source select (Bitfield-Mask: 0x3)       */

#define JY6311_DAC_DMX_GAIN_ADC_DO_Pos\
	(3U) /*!< DAC digital mixer gain ADC_DO control (Bit 3)              */
#define JY6311_DAC_DMX_GAIN_ADC_DO_Msk\
	(0x8U) /*!< DAC digital mixer gain ADC_DO control (Bitfield-Mask: 0x1) */
#define JY6311_DAC_DMX_GAIN_DAC_DI_Pos\
	(2U) /*!< DAC digital mixer gain DAC_DI control (Bit 2)              */
#define JY6311_DAC_DMX_GAIN_DAC_DI_Msk\
	(0x4U) /*!< DAC digital mixer gain DAC_DI control (Bitfield-Mask: 0x1) */
#define JY6311_DAC_DMX_SRC_ADC_DO_Pos\
	(1U) /*!< DAC digital mixer source ADC_DO enable (Bit 1)             */
#define JY6311_DAC_DMX_SRC_ADC_DO_Msk\
	(0x2U) /*!< DAC digital mixer source ADC_DO enable (Bitfield-Mask: 0x1)*/
#define JY6311_DAC_DMX_SRC_DAC_DI_Pos\
	(0U) /*!< DAC digital mixer source DAC_DI enable (Bit 0)             */
#define JY6311_DAC_DMX_SRC_DAC_DI_Msk\
	(0x1U) /*!< DAC digital mixer source DAC_DI enable (Bitfield-Mask: 0x1)*/

/* ====================================================  DAC_EQ_CTRL  ========================================================= */
#define JY6311_DAC_EQ3_EN_Pos\
	(2U) /*!< DAC band-3 EQ enable (Bit 2)                               */
#define JY6311_DAC_EQ3_EN_Msk\
	(0x4U) /*!< DAC band-3 EQ enable (Bitfield-Mask: 0x1)                  */
#define JY6311_DAC_EQ2_EN_Pos\
	(1U) /*!< DAC band-2 EQ enable (Bit 1)                               */
#define JY6311_DAC_EQ2_EN_Msk\
	(0x2U) /*!< DAC band-2 EQ enable (Bitfield-Mask: 0x1)                  */
#define JY6311_DAC_EQ1_EN_Pos\
	(0U) /*!< DAC band-1 EQ enable (Bit 0)                               */
#define JY6311_DAC_EQ1_EN_Msk\
	(0x1U) /*!< DAC band-1 EQ enable (Bitfield-Mask: 0x1)                  */

/* ===================================================  DAC_DRC_CTRL  ========================================================= */
#define JY6311_DAC_DRC_SMTH_MODE_Pos\
	(2U) /*!< DAC DRC smooth filter mode (Bit 2)                         */
#define JY6311_DAC_DRC_SMTH_MODE_Msk\
	(0x4U) /*!< DAC DRC smooth filter mode (Bitfield-Mask: 0x1)            */
#define JY6311_DAC_DRC_SMTH_EN_Pos\
	(1U) /*!< DAC DRC smooth filter enable (Bit 1)                       */
#define JY6311_DAC_DRC_SMTH_EN_Msk\
	(0x2U) /*!< DAC DRC smooth filter enable (Bitfield-Mask: 0x1)          */
#define JY6311_DAC_DRC_EN_Pos\
	(0U) /*!< DAC DRC enable (Bit 0)                                     */
#define JY6311_DAC_DRC_EN_Msk\
	(0x1U) /*!< DAC DRC enable (Bitfield-Mask: 0x1)                        */

/* ===================================================  DAC_PEAK_CTRL  ======================================================== */
#define JY6311_DAC_DRC_PEAK_AT_Pos\
	(4U) /*!< DAC DRC peak filter attack time (Bit 4)                    */
#define JY6311_DAC_DRC_PEAK_AT_Msk\
	(0xf0U) /*!< DAC DRC peak filter attack time (Bitfield-Mask: 0xf)       */
#define JY6311_DAC_DRC_PEAK_RT_Pos\
	(0U) /*!< DAC DRC peak filter release time (Bit 0)                   */
#define JY6311_DAC_DRC_PEAK_RT_Msk\
	(0xfU) /*!< DAC DRC peak filter release time (Bitfield-Mask: 0xf)      */

/* ===================================================  DAC_ATK_TIME  ========================================================= */
#define JY6311_DAC_DRC_ATK_TIME_Pos\
	(4U) /*!< DAC DRC attack time control (Bit 4)                        */
#define JY6311_DAC_DRC_ATK_TIME_Msk\
	(0xf0U) /*!< DAC DRC attack time control (Bitfield-Mask: 0xf)           */
#define JY6311_DAC_DRC_DCY_TIME_Pos\
	(0U) /*!< DAC DRC decay time control (Bit 0)                         */
#define JY6311_DAC_DRC_DCY_TIME_Msk\
	(0xfU) /*!< DAC DRC decay time control (Bitfield-Mask: 0xf)            */

/* ===================================================  DAC_DRC_THD1  ========================================================= */
#define JY6311_DAC_DRC_LMT_THD_Pos\
	(0U) /*!< DAC DRC limiter threshold (Bit 0)                          */
#define JY6311_DAC_DRC_LMT_THD_Msk\
	(0x1fU) /*!< DAC DRC limiter threshold (Bitfield-Mask: 0x1f)            */

/* ===================================================  DAC_DRC_THD2  ========================================================= */
#define JY6311_DAC_DRC_CMP_THD_Pos\
	(0U) /*!< DAC DRC compressor threshold (Bit 0)                       */
#define JY6311_DAC_DRC_CMP_THD_Msk\
	(0x3fU) /*!< DAC DRC compressor threshold (Bitfield-Mask: 0x3f)         */

/* ===================================================  DAC_DRC_THD3  ========================================================= */
#define JY6311_DAC_DRC_EXP_THD_Pos\
	(0U) /*!< DAC_DRC_EXP_THD (Bit 0)                                    */
#define JY6311_DAC_DRC_EXP_THD_Msk\
	(0x3fU) /*!< DAC_DRC_EXP_THD (Bitfield-Mask: 0x3f)                      */

/* ===================================================  DAC_DRC_THD4  ========================================================= */
#define JY6311_DAC_DRC_NG_THD_Pos\
	(0U) /*!< DAC DRC noise gate threshold (Bit 0)                       */
#define JY6311_DAC_DRC_NG_THD_Msk\
	(0x3fU) /*!< DAC DRC noise gate threshold (Bitfield-Mask: 0x3f)         */

/* ===================================================  DAC_DRC_SLP1  ========================================================= */
#define JY6311_DAC_DRC_LMT_SLP_Pos\
	(4U) /*!< DAC DRC limiter slope (Bit 4)                              */
#define JY6311_DAC_DRC_LMT_SLP_Msk\
	(0x70U) /*!< DAC DRC limiter slope (Bitfield-Mask: 0x7)                 */
#define JY6311_DAC_DRC_CMP_SLP_Pos\
	(0U) /*!< DAC DRC compressor slope (Bit 0)                           */
#define JY6311_DAC_DRC_CMP_SLP_Msk\
	(0x7U) /*!< DAC DRC compressor slope (Bitfield-Mask: 0x7)              */

/* ===================================================  DAC_DRC_SLP2  ========================================================= */
#define JY6311_DAC_DRC_EXP_SLP_Pos\
	(6U) /*!< DAC DRC expander slope (Bit 6)                             */
#define JY6311_DAC_DRC_EXP_SLP_Msk\
	(0xc0U) /*!< DAC DRC expander slope (Bitfield-Mask: 0x3)                */
#define JY6311_DAC_DRC_NG_SLP_Pos\
	(4U) /*!< DAC DRC noise gate slope (Bit 4)                           */
#define JY6311_DAC_DRC_NG_SLP_Msk\
	(0x30U) /*!< DAC DRC noise gate slope (Bitfield-Mask: 0x3)              */
#define JY6311_DAC_DRC_GAIN_Pos\
	(0U) /*!< DAC DRC makeup gain (Bit 0)                                */
#define JY6311_DAC_DRC_GAIN_Msk\
	(0xfU) /*!< DAC DRC makeup gain (Bitfield-Mask: 0xf)                   */

/* ==================================================  ANA_ADC_CTRL1  ========================================================= */
#define JY6311_ADC_PGA_GAIN_Pos\
	(4U) /*!< ADC PGA Gain control (Bit 4)                               */
#define JY6311_ADC_PGA_GAIN_Msk\
	(0xf0U) /*!< ADC PGA Gain control (Bitfield-Mask: 0xf)                  */
#define JY6311_ADC_CONV_EN_Pos\
	(2U) /*!< ADC SDM conversion start signal enable (Bit 2)             */
#define JY6311_ADC_CONV_EN_Msk\
	(0x4U) /*!< ADC SDM conversion start signal enable (Bitfield-Mask: 0x1)*/
#define JY6311_ADC_SDM_EN_Pos\
	(1U) /*!< ADC SDM related circuit enable (Bit 1)                     */
#define JY6311_ADC_SDM_EN_Msk\
	(0x2U) /*!< ADC SDM related circuit enable (Bitfield-Mask: 0x1)        */
#define JY6311_ADC_PGA_EN_Pos\
	(0U) /*!< ADC PGA related circuit enable (Bit 0)                     */
#define JY6311_ADC_PGA_EN_Msk\
	(0x1U) /*!< ADC PGA related circuit enable (Bitfield-Mask: 0x1)        */

/* ==================================================  ANA_ADC_CTRL2  ========================================================= */
#define JY6311_ADC_PGA_FAST_SET_Pos\
	(6U) /*!< ADC PGA high-pass filter fast settling (Bit 6)             */
#define JY6311_ADC_PGA_FAST_SET_Msk\
	(0x40U) /*!< ADC PGA high-pass filter fast settling (Bitfield-Mask: 0x1)*/
#define JY6311_ADC_PGA_OPTIMIZE_Pos\
	(0U) /*!< ADC PGA optimize control (Bit 0)                           */
#define JY6311_ADC_PGA_OPTIMIZE_Msk\
	(0x3fU) /*!< ADC PGA optimize control (Bitfield-Mask: 0x3f)             */

/* ==================================================  ANA_ADC_CTRL3  ========================================================= */
#define JY6311_ADC_SDM_OPTIMIZE_Pos\
	(0U) /*!< ADC SDM chopper control (Bit 0)                            */
#define JY6311_ADC_SDM_OPTIMIZE_Msk\
	(0xfU) /*!< ADC SDM chopper control (Bitfield-Mask: 0xf)               */

/* ==================================================  ANA_DAC_CTRL1  ========================================================= */
#define JY6311_DAC_OUT_MODE_Pos\
	(5U) /*!< DAC OUTPUT mode control (Bit 5)                            */
#define JY6311_DAC_OUT_MODE_Msk\
	(0x20U) /*!< DAC OUTPUT mode control (Bitfield-Mask: 0x1)               */
#define JY6311_DAC_OUT_SEL_DAC_Pos\
	(3U) /*!< DAC OUTPUT source select dac (Bit 3)                       */
#define JY6311_DAC_OUT_SEL_DAC_Msk\
	(0x8U) /*!< DAC OUTPUT source select dac (Bitfield-Mask: 0x1)          */
#define JY6311_DAC_OUT_SEL_MIC_Pos\
	(2U) /*!< DAC OUTPUT source select mic inp (Bit 2)                   */
#define JY6311_DAC_OUT_SEL_MIC_Msk\
	(0x4U) /*!< DAC OUTPUT source select mic inp (Bitfield-Mask: 0x1)      */
#define JY6311_DAC_OUT_EN_Pos\
	(1U) /*!< DAC OUTPUT STAGE enable (Bit 1)                            */
#define JY6311_DAC_OUT_EN_Msk\
	(0x2U) /*!< DAC OUTPUT STAGE enable (Bitfield-Mask: 0x1)               */
#define JY6311_DAC_DCT_EN_Pos\
	(0U) /*!< DAC DCT enable (Bit 0)                                     */
#define JY6311_DAC_DCT_EN_Msk\
	(0x1U) /*!< DAC DCT enable (Bitfield-Mask: 0x1)                        */

/* ==================================================  ANA_DAC_CTRL2  ========================================================= */
#define JY6311_DAC_AUTO_RAMP_Pos\
	(7U) /*!< DAC OUTPUT auto ramp up (Bit 7)                            */
#define JY6311_DAC_AUTO_RAMP_Msk\
	(0x80U) /*!< DAC OUTPUT auto ramp up (Bitfield-Mask: 0x1)               */
#define JY6311_DAC_CHARGING_TIME_Pos\
	(4U) /*!< DAC OUTPUT charging time after ramp up (Bit 4)             */
#define JY6311_DAC_CHARGING_TIME_Msk\
	(0x70U) /*!< DAC OUTPUT charging time after ramp up (Bitfield-Mask: 0x7)*/
#define JY6311_DAC_RAMP_TIME_Pos\
	(1U) /*!< DAC OUTPUT ramp time (Bit 1)                               */
#define JY6311_DAC_RAMP_TIME_Msk\
	(0xeU) /*!< DAC OUTPUT ramp time (Bitfield-Mask: 0x7)                  */
#define JY6311_DAC_RAMP_EN_Pos\
	(0U) /*!< DAC OUTPUT ramp up function enable (Bit 0)                 */
#define JY6311_DAC_RAMP_EN_Msk\
	(0x1U) /*!< DAC OUTPUT ramp up function enable (Bitfield-Mask: 0x1)    */

/* ==================================================  ANA_DAC_CTRL   ========================================================= */
#define JY6311_DAC_RPOP_SEL_Pos\
	(6U) /*!< DAC anti-pop resistor control (Bit 6)                      */
#define JY6311_DAC_RPOP_SEL_Msk\
	(0xc0U) /*!< DAC anti-pop resistor control (Bitfield-Mask: 0x3)         */
#define JY6311_DAC_RDAC_EN_Pos\
	(3U) /*!< DAC RDAC enable (Bit 3)                                    */
#define JY6311_DAC_RDAC_EN_Msk\
	(0x8U) /*!< DAC RDAC enable (Bitfield-Mask: 0x1)                       */
#define JY6311_DAC_RDAC_END_Pos\
	(2U) /*!< DAC RDAC ramp end (Bit 2)                                  */
#define JY6311_DAC_RDAC_END_Msk\
	(0x4U) /*!< DAC RDAC ramp end (Bitfield-Mask: 0x1)                     */
#define JY6311_DACOUT_PULL_DOWN_Pos\
	(1U) /*!< DAC OUTPUT PAD pull down (Bit 1)                           */
#define JY6311_DACOUT_PULL_DOWN_Msk\
	(0x2U) /*!< DAC OUTPUT PAD pull down (Bitfield-Mask: 0x1)              */
#define JY6311_DAC_OUT_SW_VREF_Pos\
	(0U) /*!< DAC OUTPUT reference to vref (Bit 0)                       */
#define JY6311_DAC_OUT_SW_VREF_Msk\
	(0x1U) /*!< DAC OUTPUT reference to vref (Bitfield-Mask: 0x1)          */

/* ==================================================  ANA_DAC_CTRL3  ========================================================= */
#define JY6311_DAC_OPOUT_OPTIMIZE_Pos\
	(0U) /*!< DAC OPOUT optimize control (Bit 0)                         */
#define JY6311_DAC_OPOUT_OPTIMIZE_Msk\
	(0xfU) /*!< DAC OPOUT optimize control (Bitfield-Mask: 0xf)            */

/* ===================================================  ADDA_DEBUG  =========================================================== */
#define JY6311_I2C_PAD_DRV_LEVEL_Pos\
	(6U) /*!< I2C PAD driver level (Bit 6)                               */
#define JY6311_I2C_PAD_DRV_LEVEL_Msk\
	(0xc0U) /*!< I2C PAD driver level (Bitfield-Mask: 0x3)                  */
#define JY6311_DAAD_LOOP_EN_Pos\
	(4U) /*!< DAC SDM data loop to ADC filter enable (Bit 4)             */
#define JY6311_DAAD_LOOP_EN_Msk\
	(0x10U) /*!< DAC SDM data loop to ADC filter enable (Bitfield-Mask: 0x1)*/
#define JY6311_DBUG_EN_Pos\
	(3U) /*!< ADC/DAC debug function enable (Bit 3)                      */
#define JY6311_DBUG_EN_Msk\
	(0x8U) /*!< ADC/DAC debug function enable (Bitfield-Mask: 0x1)         */
#define JY6311_DBUG_SEL_Pos\
	(2U) /*!< ADC/DAC debug function Select (Bit 2)                      */
#define JY6311_DBUG_SEL_Msk\
	(0x4U) /*!< ADC/DAC debug function Select (Bitfield-Mask: 0x1)         */
#define JY6311_DEBUG_PTN_Pos\
	(0U) /*!< ADC/DAC Debug Pattern Select (Bit 0)                       */
#define JY6311_DEBUG_PTN_Msk\
	(0x3U) /*!< ADC/DAC Debug Pattern Select (Bitfield-Mask: 0x3)          */

/**
		* @}
		*/

/**
		* @}
		*/

/* Exported Macros -----------------------------------------------------------*/
/** @defgroup JY6311_Exported_Macros JY6311 Exported Macros
		* @brief    JY6311 Exported Macros
		* @{
		*/

/** @defgroup JY6311_Exported_Macros_Group1 JY6311 Debug Macros Definition
		* @brief    JY6311 Debug Macros Definition
		* @{
		*/

/**
		* @brief JY6311 debug print tag definition
		*/
#define JY6311_DBG_TAG "JY6311"

/**
		* @brief JY6311 Debug level print macro definition
		*/
#if (JY6311_DBG_LVL >= JY6311_DBG_LOG)
#define JY6311_LOG_D(fmt, ...)\
	printk(KERN_DEBUG "["\
		"D"\
		"@" JY6311_DBG_TAG "] " fmt,\
							##__VA_ARGS__)
#else
#define JY6311_LOG_D(fmt, ...)
#endif

/**
		* @brief JY6311 Information level print macro definition
		*/
#if (JY6311_DBG_LVL >= JY6311_DBG_INFO)
#define JY6311_LOG_I(fmt, ...)\
	printk(KERN_INFO "["\
	"I"\
	"@" JY6311_DBG_TAG "] " fmt,\
							##__VA_ARGS__)
#else
#define JY6311_LOG_I(fmt, ...)
#endif

/**
		* @brief JY6311 Warning level print macro definition
		*/
#if (JY6311_DBG_LVL >= JY6311_DBG_WARNING)
#define JY6311_LOG_W(fmt, ...)\
	printk(KERN_WARNING "["\
				"W"\
				"@" JY6311_DBG_TAG "] " fmt,\
							##__VA_ARGS__)
#else
#define JY6311_LOG_W(fmt, ...)
#endif

/**
		* @brief JY6311 Error level print macro definition
		*/
#if (JY6311_DBG_LVL >= JY6311_DBG_ERROR)
#define JY6311_LOG_E(fmt, ...)\
	printk(KERN_ERR "["\
			"E"\
			"@" JY6311_DBG_TAG "] " fmt,\
							##__VA_ARGS__)
#else
#define JY6311_LOG_E(fmt, ...)
#endif

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Macros_Group2 JY6311 Register Bits Operation Definition
		* @brief    JY6311 Register Bits Operation Definition
		* @{
		*/

/**
		* @brief  JY6311 Bit left shift definition
		* @param  pos left shift position
		* @return Bit left shift value
		*/
#define JY6311_BIT(pos) (1U << (pos))

/**
		* @brief  JY6311 Set bit definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address
		* @param  bit Bit to set
		* @retval 0      Register set bit Success
		* @retval others Register set bit Failed
		*/
#define JY6311_SET_BIT(regmap, reg, bit)\
	regmap_update_bits(regmap, reg, bit, bit)

/**
		* @brief  JY6311 Clear bit definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address
		* @param  bit Bit to clear
		* @retval 0      Register clear bit Success
		* @retval others Register clear bit Failed
		*/
#define JY6311_CLEAR_BIT(regmap, reg, bit)\
	regmap_update_bits(regmap, reg, bit, 0)

/**
		* @brief  JY6311 Read bit definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address
		* @param  bit Bit to read
		* @return Read bit value
		*/
#define JY6311_READ_BIT(regmap, reg, bit)\
	((JY6311_I2C_READ_BYTE(regmap, reg)) & (bit))

/**
		* @brief  JY6311 Read bit shift definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address
		* @param  bit Bit to read
		* @param  shift right shift after read
		* @return Read bit shift value
		*/
#define JY6311_READ_BIT_SHIFT(regmap, reg, bit, shift)\
	(((JY6311_I2C_READ_BYTE(regmap, reg)) & (bit)) >> (shift))

/**
		* @brief  JY6311 Read Register definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address
		* @return Read Register value
		*/
#define JY6311_READ_REG(regmap, reg) JY6311_I2C_READ_BYTE(regmap, reg)

/**
		* @brief  JY6311 Write Register definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address
		* @param  val Register value
		* @retval 0      Register write Success
		* @retval others Register write Failed
		*/
#define JY6311_WRITE_REG(regmap, reg, val) regmap_write(regmap, reg, val)

/**
		* @brief  JY6311 Modify register definition
		* @param  regmap JY6311 struct regmap pointer
		* @param  reg JY6311 register address
		* @param  clr_mask clear mask
		* @param  set_mask set mask
		* @retval 0      Register modify Success
		* @retval others Register modify Failed
		*/
#define JY6311_MODIFY_REG(regmap, reg, clr_mask, set_mask)\
	regmap_update_bits(regmap, reg, clr_mask, set_mask)

/**
		* @brief  Return the Minimum Value between Two Input Params
		* @param  a One Input Param
		* @param  b The other Input Param
		* @return the Minimum Value between Two Input Params
		*/
#define JY6311_MIN(a, b) (((a) < (b)) ? (a) : (b))

/**
		* @brief  Return the Maximum Value between Two Input Params
		* @param  a One Input Params
		* @param  b The other Input Params
		* @return the Maximum Value between Two Input Params
		*/
#define JY6311_MAX(a, b) (((a) > (b)) ? (a) : (b))

/**
		* @brief  To avoid gcc/g++ warnings
		* @param  X avoid warning param
		* @return None
		*/
#define JY6311_UNUSED(X) ((void)(X))

/**
		* @brief  Macro for counting the element number of an array
		* @param  a Array to be Counted
		* @return size of Array
		*/
#define JY6311_ARRAY_SIZE(a) (sizeof((a)) / sizeof((a)[0]))

/**
		* @brief  JY6311 Function Alternative
		* @param  flag Condition Flag
		* @param  func_t True Funciton
		* @param  func_f False Function
		* @return None
		*/
#define JY6311_FUNC_ALTER(flag, func_t, func_f)\
	do {\
		if ((flag)) {\
			func_t;\
		} else {\
			func_f;\
		} \
	} while (0)

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Macros_Group3 JY6311 Register Read/Write Macros Definition
		* @brief    JY6311 Register Read/Write Macros Definition
		* @{
		*/

/**
		* @brief  Chip Soft Reset
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_Chip_SoftReset(regmap)\
	JY6311_SET_BIT(regmap, JY6311_SRST, JY6311_SOFT_RESET_Msk)

/**
		* @brief  ALDO VREF filter resistor bypass Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ALDO_VrefFilResBypass_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_PWR_CTRL1, JY6311_POWER_VREF_BYP_Msk)

/**
		* @brief  ALDO VREF filter resistor bypass Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ALDO_VrefFilResBypass_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_PWR_CTRL1, JY6311_POWER_VREF_BYP_Msk)

/**
		* @brief  ALDO Output Voltage set
		* @param  regmap JY6311 struct regmap pointer
		* @param  vol ALDO output voltage, see @ref JY6311_ALDOVolETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ALDO_OutputVol_Set(regmap, vol)\
	JY6311_MODIFY_REG(regmap, JY6311_PWR_CTRL1,\
		JY6311_POWER_ALDO_VCTRL_Msk,\
		(vol) << JY6311_POWER_ALDO_VCTRL_Pos)

/**
		* @brief  ALDO Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ALDO_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_PWR_CTRL1, JY6311_POWER_ALDO_EN_Msk)

/**
		* @brief  ALDO Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ALDO_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_PWR_CTRL1, JY6311_POWER_ALDO_EN_Msk)

/**
		* @brief  Micbias regulator bypass Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_MicbiasRegBypass_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_PWR_CTRL2, JY6311_POWER_MICBIAS_BYP_Msk)

/**
		* @brief  Micbias regulator bypass Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_MicbiasRegBypass_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_PWR_CTRL2, JY6311_POWER_MICBIAS_BYP_Msk)

/**
		* @brief  Micbias chop frequency control @6144kHz
		* @param  regmap JY6311 struct regmap pointer
		* @param  freq Micbias chop frequency, see @ref JY6311_MicbiasChopFreqETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_MicbiasChopFreq_Set(regmap, freq)\
	JY6311_MODIFY_REG(regmap, JY6311_PWR_CTRL2,\
		JY6311_POWER_MICBIAS_CHOP_FREQ_Msk,\
		(freq) << JY6311_POWER_MICBIAS_CHOP_FREQ_Pos)

/**
		* @brief  Micbias chop Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_MicbiasChop_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_PWR_CTRL2,\
							JY6311_POWER_MICBIAS_CHOP_EN_Msk)

/**
		* @brief  Micbias chop Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_MicbiasChop_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_PWR_CTRL2,\
	JY6311_POWER_MICBIAS_CHOP_EN_Msk)

/**
		* @brief  Micbias output voltage Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  vol Micbias output voltage, see @ref JY6311_MicbiasVolETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_MicbiasOutputVol_Set(regmap, vol)\
	JY6311_MODIFY_REG(regmap, JY6311_PWR_CTRL2,\
		JY6311_POWER_MICBIAS_VCTRL_Msk,\
		(vol) << JY6311_POWER_MICBIAS_VCTRL_Pos)

/**
		* @brief  Micbias output voltage Set and Enable
		* @param  regmap JY6311 struct regmap pointer
		* @param  vol Micbias output voltage, see @ref JY6311_MicbiasVolETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_MicbiasVol_Set_And_En(regmap, vol)\
	JY6311_MODIFY_REG(regmap, JY6311_PWR_CTRL2,\
		JY6311_POWER_MICBIAS_VCTRL_Msk |\
		JY6311_POWER_MICBIAS_EN_Msk,\
		((vol) << JY6311_POWER_MICBIAS_VCTRL_Pos) |\
		JY6311_POWER_MICBIAS_EN_Msk)

/**
		* @brief  Micbias Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_Micbias_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_PWR_CTRL2, JY6311_POWER_MICBIAS_EN_Msk)

/**
		* @brief  Micbias Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_Micbias_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_PWR_CTRL2, JY6311_POWER_MICBIAS_EN_Msk)

/**
		* @brief  PLL Charge pump bias current Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  curr PLL Charge pump bias current @ref JY6311_PLLCpBiasCurrETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLL_CpBiasCurr_Set(regmap, curr)\
	JY6311_MODIFY_REG(regmap, JY6311_PLL_CTRL, JY6311_PLL_CP_ITRIM_Msk,\
		(curr) << JY6311_PLL_CP_ITRIM_Pos)

/**
		* @brief  PLL LDO output voltage Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  vol PLL LDO output voltage, see @ref JY6311_PLLLDOVolETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLLLDO_OutputVol_Set(regmap, vol)\
	JY6311_MODIFY_REG(regmap, JY6311_PLL_CTRL, JY6311_PLL_LDO_VCTRL_Msk,\
		(vol) << JY6311_PLL_LDO_VCTRL_Pos)

/**
		* @brief  PLL LDO circuit Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLLLDO_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_PLL_CTRL, JY6311_PLL_LDO_EN_Msk)

/**
		* @brief  PLL LDO circuit Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLLLDO_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_PLL_CTRL, JY6311_PLL_LDO_EN_Msk)

/**
		* @brief  PLL circuit Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLL_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_PLL_CTRL, JY6311_PLL_EN_Msk)

/**
		* @brief  PLL circuit Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLL_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_PLL_CTRL, JY6311_PLL_EN_Msk)

/**
		* @brief  PLL LDO circuit and PLL circuit Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLL_LDOAndCirc_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_PLL_CTRL,\
							JY6311_PLL_LDO_EN_Msk | JY6311_PLL_EN_Msk)

/**
		* @brief  PLL LDO circuit and PLL circuit Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLL_LDOAndCirc_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_PLL_CTRL,\
	JY6311_PLL_LDO_EN_Msk | JY6311_PLL_EN_Msk)

/**
		* @brief  PLL pre divider Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  pre_div PLL pre divider which range is [0x1, 0x20]
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLL_PreDiv_Set(regmap, pre_div)\
	JY6311_MODIFY_REG(regmap, JY6311_PLL_CFG1, JY6311_PLL_P_DIV_Msk,\
		((pre_div) - 1) << JY6311_PLL_P_DIV_Pos)

/**
		* @brief  PLL feedback divider Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  fb_div PLL feedback divider which range is [0x1, 0x100]
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLL_FeedbackDiv_Set(regmap, fb_div)\
	JY6311_MODIFY_REG(regmap, JY6311_PLL_CFG2, JY6311_PLL_N_DIV_Msk,\
		((fb_div) - 1) << JY6311_PLL_N_DIV_Pos)

/**
		* @brief  PLL post divider Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  post_div PLL post divider which range is [0x2, 0x1e]
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLL_PostDiv_Set(regmap, post_div)\
	JY6311_MODIFY_REG(regmap, JY6311_PLL_CFG3, JY6311_PLL_M_DIV_Msk,\
		((post_div) / 2) << JY6311_PLL_M_DIV_Pos)

/**
		* @brief  PLL Clock Source Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  clk_src PLL Clock Source, see @ref JY6311_PLLCLKSrcETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLLCLK_Src_Set(regmap, clk_src)\
	JY6311_MODIFY_REG(regmap, JY6311_SYSCLK_CTRL, JY6311_PLLCLK_SRC_Msk,\
		(clk_src) << JY6311_PLLCLK_SRC_Pos)

/**
		* @brief  PLLCLK Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLLCLK_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_SYSCLK_CTRL, JY6311_PLLCLK_EN_Msk)

/**
		* @brief  PLLCLK Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PLLCLK_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_SYSCLK_CTRL, JY6311_PLLCLK_EN_Msk)

/**
		* @brief  System Clock Source Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  clk_src System Clock Source, see @ref JY6311_SysclkSrcETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_SYSCLK_Src_Set(regmap, clk_src)\
	JY6311_MODIFY_REG(regmap, JY6311_SYSCLK_CTRL, JY6311_SYSCLK_SRC_Msk,\
		(clk_src) << JY6311_SYSCLK_SRC_Pos)

/**
		* @brief  SYSCLK Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_SYSCLK_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_SYSCLK_CTRL, JY6311_SYSCLK_EN_Msk)

/**
		* @brief  SYSCLK Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_SYSCLK_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_SYSCLK_CTRL, JY6311_SYSCLK_EN_Msk)

/**
		* @brief  DAC DSP(Biquad/DRC) clock Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DSP_Clk_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN, JY6311_DAC_DSP_CLK_EN_Msk)

/**
		* @brief  DAC DSP(Biquad/DRC) clock Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DSP_Clk_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN, JY6311_DAC_DSP_CLK_EN_Msk)

/**
		* @brief  DAC Digital clock Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_Clk_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN, JY6311_DAC_DIGITAL_CLK_EN_Msk)

/**
		* @brief  DAC Digital clock Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_Clk_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN,\
	JY6311_DAC_DIGITAL_CLK_EN_Msk)

/**
		* @brief  DAC Analog clock Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Analog_Clk_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN, JY6311_DAC_ANALOG_CLK_EN_Msk)

/**
		* @brief  DAC Analog clock Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Analog_Clk_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN, JY6311_DAC_ANALOG_CLK_EN_Msk)

/**
		* @brief  DAC Path clock Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Path_Clk_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN, JY6311_DAC_PATH_CLK_EN_Msk)

/**
		* @brief  DAC Path clock Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Path_Clk_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN, JY6311_DAC_PATH_CLK_EN_Msk)

/**
		* @brief  DAC Module clock all Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_ModClkAll_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN,\
							JY6311_DAC_MODULE_CLK_ALL_EN_Msk)

/**
		* @brief  DAC Module clock all Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_ModClkAll_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN,\
	JY6311_DAC_MODULE_CLK_ALL_EN_Msk)

/**
		* @brief  ADC DSP(Biquad/DRC) clock Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DSP_Clk_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN, JY6311_ADC_DSP_CLK_EN_Msk)

/**
		* @brief  ADC DSP(Biquad/DRC) clock Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DSP_Clk_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN, JY6311_ADC_DSP_CLK_EN_Msk)

/**
		* @brief  ADC Digital clock Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Dig_Clk_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN, JY6311_ADC_DIGITAL_CLK_EN_Msk)

/**
		* @brief  ADC Digital clock Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Dig_Clk_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN,\
	JY6311_ADC_DIGITAL_CLK_EN_Msk)

/**
		* @brief  ADC Analog clock Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Analog_Clk_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN, JY6311_ADC_ANALOG_CLK_EN_Msk)

/**
		* @brief  ADC Analog clock Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Analog_Clk_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN, JY6311_ADC_ANALOG_CLK_EN_Msk)

/**
		* @brief  ADC Path clock Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Path_Clk_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN, JY6311_ADC_PATH_CLK_EN_Msk)

/**
		* @brief  ADC Path clock Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Path_Clk_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN, JY6311_ADC_PATH_CLK_EN_Msk)

/**
		* @brief  ADC Module clock all Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_ModClkAll_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_MODCLK_EN,\
							JY6311_ADC_MODULE_CLK_ALL_EN_Msk)

/**
		* @brief  ADC Module clock all Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_ModClkAll_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_MODCLK_EN,\
	JY6311_ADC_MODULE_CLK_ALL_EN_Msk)

/**
		* @brief  ADC Sample Rate Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  rate ADC Sample Rate, see @ref JY6311_ADDA_SmpRateETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SampleRate_Set(regmap, rate)\
	JY6311_MODIFY_REG(regmap, JY6311_ADDA_FS, JY6311_ADC_FS_Msk,\
		(rate) << JY6311_ADC_FS_Pos)

/**
		* @brief  DAC Sample Rate Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  rate DAC Sample Rate, see @ref JY6311_ADDA_SmpRateETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_SampleRate_Set(regmap, rate)\
	JY6311_MODIFY_REG(regmap, JY6311_ADDA_FS, JY6311_DAC_FS_Msk,\
		(rate) << JY6311_DAC_FS_Pos)

/**
		* @brief  ADC and DAC Sample Rate Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  adc_rate ADC Sample Rate, see @ref JY6311_ADDA_SmpRateETypeDef
		* @param  dac_rate DAC Sample Rate, see @ref JY6311_ADDA_SmpRateETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADDA_SampleRate_Set(regmap, adc_rate, dac_rate)\
	JY6311_MODIFY_REG(regmap, JY6311_ADDA_FS,\
		JY6311_ADC_FS_Msk | JY6311_DAC_FS_Msk,\
		((adc_rate) << JY6311_ADC_FS_Pos) |\
		((dac_rate) << JY6311_DAC_FS_Pos))

/**
		* @brief  ADC Oversampling Ratio Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  ratio ADC Oversampling Ratio, see @ref JY6311_ADDA_OSRETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_OverSampleRatio_Set(regmap, ratio)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_CLK_CTRL, JY6311_ADC_OSR_Msk,\
		(ratio) << JY6311_ADC_OSR_Pos)

/**
		* @brief  ADC Oversampling CLK (ADC_DCLK) divide ratio Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  div ADC_DCLK divide ratio, see @ref JY6311_ADDA_DCLKDivETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DCLK_Div_Set(regmap, div)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_CLK_CTRL, JY6311_ADC_DIV_Msk,\
		(div) << JY6311_ADC_DIV_Pos)

/**
		* @brief  ADC Oversampling Ratio and Clock divide Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  ratio ADC Oversampling Ratio, see @ref JY6311_ADDA_OSRETypeDef
		* @param  div ADC_DCLK divide ratio, see @ref JY6311_ADDA_DCLKDivETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_OsrClkDiv_Set(regmap, ratio, div)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_CLK_CTRL,\
	((ratio) << JY6311_ADC_OSR_Pos) |\
	((div) << JY6311_ADC_DIV_Pos))

/**
		* @brief  DAC Oversampling Ratio Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  ratio DAC Oversampling Ratio, see @ref JY6311_ADDA_OSRETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OverSampleRatio_Set(regmap, ratio)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_CLK_CTRL, JY6311_DAC_OSR_Msk,\
		(ratio) << JY6311_DAC_OSR_Pos)

/**
		* @brief  DAC Oversampling CLK (DAC_DCLK) divide ratio Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  div DAC_DCLK divide ratio, see @ref JY6311_ADDA_DCLKDivETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DCLK_Div_Set(regmap, div)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_CLK_CTRL, JY6311_DAC_DIV_Msk,\
		(div) << JY6311_DAC_DIV_Pos)

/**
		* @brief  DAC Oversampling Ratio and Clock divide Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  ratio DAC Oversampling Ratio, see @ref JY6311_ADDA_OSRETypeDef
		* @param  div DAC_DCLK divide ratio, see @ref JY6311_ADDA_DCLKDivETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OsrClkDiv_Set(regmap, ratio, div)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_CLK_CTRL,\
	((ratio) << JY6311_DAC_OSR_Pos) |\
	((div) << JY6311_DAC_DIV_Pos))

/**
		* @brief  MCLK IO Pin Function Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  func MCLK IO Pin Function, see @ref JY6311_MclkIOPinFuncETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_MCLK_IO_PinFunc_Set(regmap, func)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_CTRL, JY6311_MCLK_IO_Msk,\
		(func) << JY6311_MCLK_IO_Pos)

/**
		* @brief  I2S Role Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  role I2S Role, see @ref JY6311_I2SRoleETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Role_Set(regmap, role)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_CTRL, JY6311_I2S_ROLE_Msk,\
		(role) << JY6311_I2S_ROLE_Pos)

/**
		* @brief  I2S Transmitter Block Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_CTRL, JY6311_I2S_TXEN_Msk)

/**
		* @brief  I2S Transmitter Block Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_CTRL, JY6311_I2S_TXEN_Msk)

/**
		* @brief  I2S Receiver Block Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_CTRL, JY6311_I2S_RXEN_Msk)

/**
		* @brief  I2S Receiver Block Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_CTRL, JY6311_I2S_RXEN_Msk)

/**
		* @brief  I2S Audio Interface Global Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Global_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_CTRL, JY6311_I2S_EN_Msk)

/**
		* @brief  I2S Audio Interface Global Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Global_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_CTRL, JY6311_I2S_EN_Msk)

/**
		* @brief  I2S BCLK Divide from SYSCLK Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  div I2S BCLK Divide, see @ref JY6311_I2S_BCLKDivETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_BCLK_Div_Set(regmap, div)\
	JY6311_WRITE_REG(regmap, JY6311_I2S_FMT1, div)

/**
		* @brief  I2S LRCK Divide from BCLK Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  div I2S LRCK Divide from BCLK
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_LRCK_Div_Set(regmap, div)\
	JY6311_WRITE_REG(regmap, JY6311_I2S_FMT2, ((div) - 1))

/**
		* @brief  I2S BCLK Polarity Normal
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_BCLK_Pol_Normal(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_FMT3, JY6311_BCLK_POLARITY_Msk)

/**
		* @brief  I2S BCLK Polarity Invert
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_BCLK_Pol_Invert(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_FMT3, JY6311_BCLK_POLARITY_Msk)

/**
		* @brief  I2S LRCK Polarity Normal
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_LRCK_Pol_Normal(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_FMT3, JY6311_LRCK_POLARITY_Msk)

/**
		* @brief  I2S LRCK Polarity Invert
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_LRCK_Pol_Invert(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_FMT3, JY6311_LRCK_POLARITY_Msk)

/**
		* @brief  I2S Format Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  fmt I2S Format, see @ref JY6311_I2S_FmtETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Format_Set(regmap, fmt)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_FMT3, JY6311_MODE_SEL_Msk,\
		(fmt) << JY6311_MODE_SEL_Pos)

/**
		* @brief  I2S Word Length Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  len I2S Word Length, see @ref JY6311_I2S_WordLenETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_WordLen_Set(regmap, len)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_FMT3, JY6311_WL_Msk,\
		(len) << JY6311_WL_Pos)

/**
		* @brief  I2S Tx normal mode for the last half cycle of BCLK in the word
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_LastWordState_Normal(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_FMT3, JY6311_TX_WORD_HIZ_Msk)

/**
		* @brief  I2S Tx turn to hi-z state for the last half cycle of BCLK in the word
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_LastWordState_HiZ(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_FMT3, JY6311_TX_WORD_HIZ_Msk)

/**
		* @brief  I2S Tx transfer level 0 when not transferring word
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_IdleState_Zero(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_FMT3, JY6311_TX_STATE_Msk)

/**
		* @brief  I2S Tx turn to hi-z state when not transferring word
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_IdleState_HiZ(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_FMT3, JY6311_TX_STATE_Msk)

/**
		* @brief  I2S FMT3 Register Config
		* @param  regmap JY6311 struct regmap pointer
		* @param  bclk_inv BCLK invert flag
		* @param  lrck_inv LRCK invert flag
		* @param  fmt I2S Format, see @ref JY6311_I2S_FmtETypeDef
		* @param  len I2S Word Length, see @ref JY6311_I2S_WordLenETypeDef
		* @param  tx_word_hz tx word HiZ flag
		* @param  tx_state_hz tx state HiZ flag
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_FMT3_Reg_Cfg(regmap, bclk_inv, lrck_inv, fmt, len,\
		tx_word_hz, tx_state_hz)\
	JY6311_WRITE_REG(regmap, JY6311_I2S_FMT3,\
	(!!(bclk_inv) << JY6311_BCLK_POLARITY_Pos) |\
	(!!(lrck_inv) << JY6311_LRCK_POLARITY_Pos) |\
	((fmt) << JY6311_MODE_SEL_Pos) |\
	((len) << JY6311_WL_Pos) |\
	(!!(tx_word_hz) << JY6311_TX_WORD_HIZ_Pos) |\
	(!!(tx_state_hz) << JY6311_TX_STATE_Pos))

/**
		* @brief  I2S Tx Slot 1 Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Slot1_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT1_EN_Msk)

/**
		* @brief  I2S Tx Slot 1 Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Slot1_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT1_EN_Msk)

/**
		* @brief  I2S Tx Slot 0 Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Slot0_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT0_EN_Msk)

/**
		* @brief  I2S Tx Slot 0 Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Slot0_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT0_EN_Msk)

/**
		* @brief  I2S Tx Slot 0&1 Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Slot0And1_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT_EN_Msk)

/**
		* @brief  I2S Tx Slot 0&1 Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Slot0And1_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT_EN_Msk)

/**
		* @brief  I2S Tx Slot Enable Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  tx_en I2S Tx Slot Enable value
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_SlotEn_Set(regmap, tx_en)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT_EN_Msk,\
		(tx_en) << JY6311_TX_SLOT_EN_Pos)

/**
		* @brief  I2S Tx Slot 1 Mapping Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  map I2S Tx Slot 1 Mapping, see @ref JY6311_I2S_TxSlotMapETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Slot1Map_Set(regmap, map)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT1_MAP_Msk,\
		(map) << JY6311_TX_SLOT1_MAP_Pos)

/**
		* @brief  I2S Tx Slot 0 Mapping Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  map I2S Tx Slot 0 Mapping, see @ref JY6311_I2S_TxSlotMapETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_Slot0Map_Set(regmap, map)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT0_MAP_Msk,\
		(map) << JY6311_TX_SLOT0_MAP_Pos)

/**
		* @brief  I2S Tx Slot numbers Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  num I2S Tx Slot numbers range in [1, 2]
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Tx_SlotNums_Set(regmap, num)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_TX_CTRL, JY6311_TX_SLOT_SEL_Msk,\
		((num) - 1) << JY6311_TX_SLOT_SEL_Pos)

/**
		* @brief  I2S Rx Right channel Mapping Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  map I2S Rx Right channel Mapping slot, see @ref JY6311_I2S_RxChMapETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_RightMap_Set(regmap, map)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_RX_CTRL, JY6311_RXR_MAP_Msk,\
		(map) << JY6311_RXR_MAP_Pos)

/**
		* @brief  I2S Rx Left channel Mapping Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  map I2S Rx Left channel Mapping slot, see @ref JY6311_I2S_RxChMapETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_LeftMap_Set(regmap, map)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_RX_CTRL, JY6311_RXL_MAP_Msk,\
		(map) << JY6311_RXL_MAP_Pos)

/**
		* @brief  I2S Rx Slot numbers Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  num I2S Rx Slot numbers range in [1, 2]
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_SlotNums_Set(regmap, num)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_RX_CTRL, JY6311_RX_SLOT_SEL_Msk,\
		((num) - 1) << JY6311_RX_SLOT_SEL_Pos)

/**
		* @brief  I2S Tx Right Mixer Gain DAC_LOOP 0dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxR_MixerGainDACLOOP_0dB(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TXM_CTRL,\
	JY6311_TX_MIXR_GAIN_DAC_LOOP_Msk)

/**
		* @brief  I2S Tx Right Mixer Gain DAC_LOOP -6dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxR_MixerGainDACLOOP_Minus6dB(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TXM_CTRL,\
							JY6311_TX_MIXR_GAIN_DAC_LOOP_Msk)

/**
		* @brief  I2S Tx Right Mixer Gain ADC_DO 0dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxR_MixerGainADCDO_0dB(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TXM_CTRL,\
	JY6311_TX_MIXR_GAIN_ADC_DO_Msk)

/**
		* @brief  I2S Tx Right Mixer Gain ADC_DO -6dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxR_MixerGainADCDO_Minus6dB(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TXM_CTRL,\
							JY6311_TX_MIXR_GAIN_ADC_DO_Msk)

/**
		* @brief  I2S Tx Right Mixer Source DAC_LOOP Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxR_MixerSrcDACLOOP_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TXM_CTRL,\
							JY6311_TX_MIXR_SRC_DAC_LOOP_Msk)

/**
		* @brief  I2S Tx Right Mixer Source DAC_LOOP Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxR_MixerSrcDACLOOP_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TXM_CTRL,\
	JY6311_TX_MIXR_SRC_DAC_LOOP_Msk)

/**
		* @brief  I2S Tx Right Mixer Source ADC_DO Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxR_MixerSrcADCDO_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TXM_CTRL,\
							JY6311_TX_MIXR_SRC_ADC_DO_Msk)

/**
		* @brief  I2S Tx Right Mixer Source ADC_DO Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxR_MixerSrcADCDO_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TXM_CTRL,\
	JY6311_TX_MIXR_SRC_ADC_DO_Msk)

/**
		* @brief  I2S Tx Left Mixer Gain DAC_DI 0dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxL_MixerGainDACDI_0dB(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TXM_CTRL,\
	JY6311_TX_MIXL_GAIN_DAC_DI_Msk)

/**
		* @brief  I2S Tx Left Mixer Gain DAC_DI -6dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxL_MixerGainDACDI_Minus6dB(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TXM_CTRL,\
							JY6311_TX_MIXL_GAIN_DAC_DI_Msk)

/**
		* @brief  I2S Tx Left Mixer Gain ADC_DO 0dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxL_MixerGainADCDO_0dB(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TXM_CTRL,\
	JY6311_TX_MIXL_GAIN_ADC_DO_Msk)

/**
		* @brief  I2S Tx Left Mixer Gain ADC_DO -6dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxL_MixerGainADCDO_Minus6dB(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TXM_CTRL,\
							JY6311_TX_MIXL_GAIN_ADC_DO_Msk)

/**
		* @brief  I2S Tx Left Mixer Source DAC_DI Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxL_MixerSrcDACDI_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TXM_CTRL,\
							JY6311_TX_MIXL_SRC_DAC_DI_Msk)

/**
		* @brief  I2S Tx Left Mixer Source DAC_DI Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxL_MixerSrcDACDI_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TXM_CTRL,\
	JY6311_TX_MIXL_SRC_DAC_DI_Msk)

/**
		* @brief  I2S Tx Left Mixer Source ADC_DO Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxL_MixerSrcADCDO_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_TXM_CTRL,\
							JY6311_TX_MIXL_SRC_ADC_DO_Msk)

/**
		* @brief  I2S Tx Left Mixer Source ADC_DO Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_TxL_MixerSrcADCDO_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_TXM_CTRL,\
	JY6311_TX_MIXL_SRC_ADC_DO_Msk)

/**
		* @brief  I2S Rx Mixer Gain RxR 0dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerGainRxR_0dB(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_RXM_CTRL,\
	JY6311_RX_MIX_GAIN_RXR_Msk)

/**
		* @brief  I2S Rx Mixer Gain RxR -6dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerGainRxR_Minus6dB(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_GAIN_RXR_Msk)

/**
		* @brief  I2S Rx Mixer Gain RxL 0dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerGainRxL_0dB(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_RXM_CTRL,\
	JY6311_RX_MIX_GAIN_RXL_Msk)

/**
		* @brief  I2S Rx Mixer Gain RxL -6dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerGainRxL_Minus6dB(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_GAIN_RXL_Msk)

/**
		* @brief  I2S Rx Mixer Source RxR Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerSrcRxR_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_SRC_RXR_Msk)

/**
		* @brief  I2S Rx Mixer Source RxR Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerSrcRxR_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_SRC_RXR_Msk)

/**
		* @brief  I2S Rx Mixer Source RxL Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerSrcRxL_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_SRC_RXL_Msk)

/**
		* @brief  I2S Rx Mixer Source RxL Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerSrcRxL_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_SRC_RXL_Msk)

/**
		* @brief  I2S Rx Mixer Source All Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerSrc_All_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_SRC_Msk)

/**
		* @brief  I2S Rx Mixer Source All Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerSrc_All_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_SRC_Msk)

/**
		* @brief  I2S Rx Mixer Source Enable Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  rx_en I2S Rx Mixer Source Enable value
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_Rx_MixerSrcEn_Set(regmap, rx_en)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_RXM_CTRL, JY6311_RX_MIX_SRC_Msk,\
		(rx_en) << JY6311_RX_MIX_SRC_Pos)

/**
		* @brief  I2S Pad Driver Level Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  lvl I2S Pad Driver Level, see @ref JY6311_PadDrvLvlETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_PadDrvLvl_Set(regmap, lvl)\
	JY6311_MODIFY_REG(regmap, JY6311_I2S_PAD_CTRL,\
		JY6311_I2S_PAD_DRV_LEVEL_Msk,\
		(lvl) << JY6311_I2S_PAD_DRV_LEVEL_Pos)

/**
		* @brief  DMICDAT Pad Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DMICDAT_Pad_En(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_PAD_CTRL,\
	JY6311_DMICDAT_PAD_DIS_Msk)

/**
		* @brief  DMICDAT Pad Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DMICDAT_Pad_Dis(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_DMICDAT_PAD_DIS_Msk)

/**
		* @brief  I2S SDOUT Pad Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_SDOUT_Pad_En(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_SDOUT_PAD_DIS_Msk)

/**
		* @brief  I2S SDOUT Pad Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_SDOUT_Pad_Dis(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_SDOUT_PAD_DIS_Msk)

/**
		* @brief  I2S SDIN Pad Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_SDIN_Pad_En(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_SDIN_PAD_DIS_Msk)

/**
		* @brief  I2S SDIN Pad Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_SDIN_Pad_Dis(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_SDIN_PAD_DIS_Msk)

/**
		* @brief  I2S LRCK Pad Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_LRCK_Pad_En(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_LRCK_PAD_DIS_Msk)

/**
		* @brief  I2S LRCK Pad Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_LRCK_Pad_Dis(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_LRCK_PAD_DIS_Msk)

/**
		* @brief  I2S BCLK Pad Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_BCLK_Pad_En(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_BCLK_PAD_DIS_Msk)

/**
		* @brief  I2S BCLK Pad Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_BCLK_Pad_Dis(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_BCLK_PAD_DIS_Msk)

/**
		* @brief  I2S MCLK Pad Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_MCLK_Pad_En(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_MCLK_PAD_DIS_Msk)

/**
		* @brief  I2S MCLK Pad Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_MCLK_Pad_Dis(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_MCLK_PAD_DIS_Msk)

/**
		* @brief  I2S All Pad Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_All_Pad_En(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_I2S_PAD_CTRL,\
	JY6311_I2S_ALL_PAD_DIS_Msk)

/**
		* @brief  I2S All Pad Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2S_All_Pad_Dis(regmap)\
	JY6311_SET_BIT(regmap, JY6311_I2S_PAD_CTRL, JY6311_I2S_ALL_PAD_DIS_Msk)

/**
		* @brief  PDM IO Pin Function output as PDMCLK
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PDMIO_PinFunc_OutPDMCLK(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_PDM_IO_Msk)

/**
		* @brief  PDM IO Pin Function Input as Device ID
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PDMIO_PinFunc_InDevID(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_PDM_IO_Msk)

/**
		* @brief  ADC Delay Function Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  func ADC Delay Function, see @ref JY6311_ADCDelayFuncETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DelayFunc_Set(regmap, func)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DIG_CTRL, JY6311_ADOUT_DLY_Msk,\
		(func) << JY6311_ADOUT_DLY_Pos)

/**
		* @brief  PDM Timing Normal
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PDM_Timing_Normal(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_PDM_TIMING_Msk)

/**
		* @brief  PDM Timing Invert
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PDM_Timing_Invert(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_PDM_TIMING_Msk)

/**
		* @brief  PDM Interface Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PDM_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_PDM_EN_Msk)

/**
		* @brief  PDM Interface Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_PDM_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_PDM_EN_Msk)

/**
		* @brief  ADC HPF Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_HPF_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_ADC_HPF_EN_Msk)

/**
		* @brief  ADC HPF Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_HPF_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_ADC_HPF_EN_Msk)

/**
		* @brief  ADC Dither Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Dither_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_ADC_DITHEN_Msk)

/**
		* @brief  ADC Dither Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Dither_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_ADC_DITHEN_Msk)

/**
		* @brief  ADC Digital Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Dig_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_ADC_DIG_EN_Msk)

/**
		* @brief  ADC Digital Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_Dig_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_DIG_CTRL, JY6311_ADC_DIG_EN_Msk)

/**
		* @brief  ADC HPF Coefficient Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  coff ADC HPF Coefficient, see @ref JY6311_ADC_HPFCoffETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_HPF_Coff_Set(regmap, coff)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_HPF_COEF, coff)

/**
		* @brief  ADC Digital Volume Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  vol ADC Digital Volume, range in [0x0, 0xff], which means [-95dB, 32dB], 0.5dB/Step, while 0 means Mute, 1 means -95dB
		* @note   It's required to provide SYSCLK when calling this macro function to set the ADC digital volumme
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DigVol_Set(regmap, vol)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_DVC_CTRL, vol)

/**
		* @brief  ADC Zero Cross Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_ZeroCross_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_SMUTE, JY6311_ADC_ZERO_CROSS_EN_Msk)

/**
		* @brief  ADC Zero Cross Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_ZeroCross_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_SMUTE, JY6311_ADC_ZERO_CROSS_EN_Msk)

/**
		* @brief  ADC Soft Volume Ramp Rate Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  rate ADC Soft Volume Ramp Rate, see @ref JY6311_SoftVolRampRateETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SoftVolRampRate_Set(regmap, rate)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_SMUTE,\
		JY6311_ADC_SOFT_VOL_RATE_Msk,\
		(rate) << JY6311_ADC_SOFT_VOL_RATE_Pos)

/**
		* @brief  ADC Soft Volume Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SoftVol_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_SMUTE, JY6311_ADC_SOFT_VOL_EN_Msk)

/**
		* @brief  ADC Soft Volume Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SoftVol_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_SMUTE, JY6311_ADC_SOFT_VOL_EN_Msk)

/**
		* @brief  ADC EQ Band1 Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_En(regmap)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ_CTRL, 0x1)

/**
		* @brief  ADC EQ Band1 Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Dis(regmap)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ_CTRL, 0x0)

/**
		* @brief  ADC EQ Band1 Coefficient b0 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0h ADC EQ Band1 Coefficient b0 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b0h_Set(regmap, b0h)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b0_H, b0h)

/**
		* @brief  ADC EQ Band1 Coefficient b0 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0m ADC EQ Band1 Coefficient b0 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b0m_Set(regmap, b0m)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b0_M, b0m)

/**
		* @brief  ADC EQ Band1 Coefficient b0 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0l ADC EQ Band1 Coefficient b0 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b0l_Set(regmap, b0l)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b0_L, b0l)

/**
		* @brief  ADC EQ Band1 Coefficient b1 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1h ADC EQ Band1 Coefficient b1 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b1h_Set(regmap, b1h)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b1_H, b1h)

/**
		* @brief  ADC EQ Band1 Coefficient b1 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1m ADC EQ Band1 Coefficient b1 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b1m_Set(regmap, b1m)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b1_M, b1m)

/**
		* @brief  ADC EQ Band1 Coefficient b1 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1l ADC EQ Band1 Coefficient b1 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b1l_Set(regmap, b1l)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b1_L, b1l)

/**
		* @brief  ADC EQ Band1 Coefficient b2 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2h ADC EQ Band1 Coefficient b2 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b2h_Set(regmap, b2h)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b2_H, b2h)

/**
		* @brief  ADC EQ Band1 Coefficient b2 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2m ADC EQ Band1 Coefficient b2 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b2m_Set(regmap, b2m)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b2_M, b2m)

/**
		* @brief  ADC EQ Band1 Coefficient b2 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2l ADC EQ Band1 Coefficient b2 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_b2l_Set(regmap, b2l)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_b2_L, b2l)

/**
		* @brief  ADC EQ Band1 Coefficient a1 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1h ADC EQ Band1 Coefficient a1 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_a1h_Set(regmap, a1h)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_a1_H, a1h)

/**
		* @brief  ADC EQ Band1 Coefficient a1 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1m ADC EQ Band1 Coefficient a1 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_a1m_Set(regmap, a1m)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_a1_M, a1m)

/**
		* @brief  ADC EQ Band1 Coefficient a1 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1l ADC EQ Band1 Coefficient a1 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_a1l_Set(regmap, a1l)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_a1_L, a1l)

/**
		* @brief  ADC EQ Band1 Coefficient a2 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2h ADC EQ Band1 Coefficient a2 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_a2h_Set(regmap, a2h)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_a2_H, a2h)

/**
		* @brief  ADC EQ Band1 Coefficient a2 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2m ADC EQ Band1 Coefficient a2 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_a2m_Set(regmap, a2m)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_a2_M, a2m)

/**
		* @brief  ADC EQ Band1 Coefficient a2 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2l ADC EQ Band1 Coefficient a2 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_EQ1_Coff_a2l_Set(regmap, a2l)\
	JY6311_WRITE_REG(regmap, JY6311_ADC_EQ1_a2_L, a2l)

/**
		* @brief  ADC DRC smooth filter mode Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  mode ADC DRC smooth filter mode, see @ref JY6311_DRCSmoothModeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCSmoothMode_Set(regmap, mode)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_CTRL,\
		JY6311_ADC_DRC_SMTH_MODE_Msk,\
		(mode) << JY6311_ADC_DRC_SMTH_MODE_Pos)

/**
		* @brief  ADC DRC smooth filter Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCSmooth_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_DRC_CTRL, JY6311_ADC_DRC_SMTH_EN_Msk)

/**
		* @brief  ADC DRC smooth filter Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCSmooth_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_DRC_CTRL,\
	JY6311_ADC_DRC_SMTH_EN_Msk)

/**
		* @brief  ADC DRC Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRC_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADC_DRC_CTRL, JY6311_ADC_DRC_EN_Msk)

/**
		* @brief  ADC DRC Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRC_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADC_DRC_CTRL, JY6311_ADC_DRC_EN_Msk)

/**
		* @brief  ADC DRC peak filter attack time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time ADC DRC peak filter attack time, see @ref JY6311_DRCPeakAtkTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCPeakAtkTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_PEAK_CTRL,\
		JY6311_ADC_DRC_PEAK_AT_Msk,\
		(time) << JY6311_ADC_DRC_PEAK_AT_Pos)

/**
		* @brief  ADC DRC peak filter release time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time ADC DRC peak filter release time, see @ref JY6311_DRCPeakRlsTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCPeakRlsTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_PEAK_CTRL,\
		JY6311_ADC_DRC_PEAK_RT_Msk,\
		(time) << JY6311_ADC_DRC_PEAK_RT_Pos)

/**
		* @brief  ADC DRC attack time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time ADC DRC attack time, see @ref JY6311_DRCAtkTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCAtkTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_ATK_TIME,\
		JY6311_ADC_DRC_ATK_TIME_Msk,\
		(time) << JY6311_ADC_DRC_ATK_TIME_Pos)

/**
		* @brief  ADC DRC decay time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time ADC DRC decay time, see @ref JY6311_DRCDcyTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCDcyTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_ATK_TIME,\
		JY6311_ADC_DRC_DCY_TIME_Msk,\
		(time) << JY6311_ADC_DRC_DCY_TIME_Pos)

/**
		* @brief  ADC DRC limiter threshold Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  thres ADC DRC limiter threshold, range in [0, 31], which means [0, -31dB] threshold, with step size -1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCLmtThres_Set(regmap, thres)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_THD1,\
		JY6311_ADC_DRC_LMT_THD_Msk,\
		(thres) << JY6311_ADC_DRC_LMT_THD_Pos)

/**
		* @brief  ADC DRC compressor threshold Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  thres ADC DRC compressor threshold, range in [0, 63], which means [0, -63dB] threshold, with step size -1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCCmpThres_Set(regmap, thres)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_THD2,\
		JY6311_ADC_DRC_CMP_THD_Msk,\
		(thres) << JY6311_ADC_DRC_CMP_THD_Pos)

/**
		* @brief  ADC DRC expander threshold Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  thres ADC DRC expander threshold, range in [0, 63], which means [-18dB, -81dB] threshold, with step size -1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCExpThres_Set(regmap, thres)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_THD3,\
		JY6311_ADC_DRC_EXP_THD_Msk,\
		(thres) << JY6311_ADC_DRC_EXP_THD_Pos)

/**
		* @brief  ADC DRC noise gate threshold Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  thres ADC DRC noise gate threshold, range in [0, 63], which means [-35dB, -98dB] threshold, with step size -1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCNgThres_Set(regmap, thres)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_THD4,\
		JY6311_ADC_DRC_NG_THD_Msk,\
		(thres) << JY6311_ADC_DRC_NG_THD_Pos)

/**
		* @brief  ADC DRC limiter slope Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  slope ADC DRC limiter slope, see @ref JY6311_DRCLmtSlopeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCLmtSlope_Set(regmap, slope)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_SLP1,\
		JY6311_ADC_DRC_LMT_SLP_Msk,\
		(slope) << JY6311_ADC_DRC_LMT_SLP_Pos)

/**
		* @brief  ADC DRC compressor slope Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  slope ADC DRC compressor slope, see @ref JY6311_DRCCmpSlopeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCCmpSlope_Set(regmap, slope)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_SLP1,\
		JY6311_ADC_DRC_CMP_SLP_Msk,\
		(slope) << JY6311_ADC_DRC_CMP_SLP_Pos)

/**
		* @brief  ADC DRC expander slope Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  slope ADC DRC expander slope, see @ref JY6311_DRCExpSlopeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCExpSlope_Set(regmap, slope)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_SLP2,\
		JY6311_ADC_DRC_EXP_SLP_Msk,\
		(slope) << JY6311_ADC_DRC_EXP_SLP_Pos)

/**
		* @brief  ADC DRC noise gate slope Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  slope ADC DRC noise gate slope, see @ref JY6311_DRCNgSlopeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCNgSlope_Set(regmap, slope)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_SLP2,\
		JY6311_ADC_DRC_NG_SLP_Msk,\
		(slope) << JY6311_ADC_DRC_NG_SLP_Pos)

/**
		* @brief  ADC DRC makeup gain Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  gain ADC DRC makeup gain, range in [0, 15], which means [0dB, 15dB], with step size 1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_DRCGain_Set(regmap, gain)\
	JY6311_MODIFY_REG(regmap, JY6311_ADC_DRC_SLP2,\
		JY6311_ADC_DRC_GAIN_Msk,\
		(gain) << JY6311_ADC_DRC_GAIN_Pos)

/**
		* @brief  DAC Dither amplitude Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  amp DAC Dither amplitude, see @ref JY6311_DAC_DitherAmpETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DitherAmp_Set(regmap, amp)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DIG_CTRL, JY6311_DAC_DITHSEL_Msk,\
		(amp) << JY6311_DAC_DITHSEL_Pos)

/**
		* @brief  DAC Dither Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dither_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_DIG_CTRL, JY6311_DAC_DITHEN_Msk)

/**
		* @brief  DAC Dither Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dither_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_DIG_CTRL, JY6311_DAC_DITHEN_Msk)

/**
		* @brief  DAC Digital part Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_DIG_CTRL, JY6311_DAC_DIG_EN_Msk)

/**
		* @brief  DAC Digital part Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_DIG_CTRL, JY6311_DAC_DIG_EN_Msk)

/**
		* @brief  DAC Digital Volume Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  vol DAC Digital Volume, range in [0x0, 0xff], which means [-95dB, 32dB], 0.5dB/Step, while 0 means Mute, 1 means -95dB
		* @note   It's required to provide SYSCLK when calling this macro function to set the DAC digital volumme
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DigVol_Set(regmap, vol)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_DVC_CTRL, vol)

/**
		* @brief  DAC Digital Volume Get
		* @param  regmap JY6311 struct regmap pointer
		* @return DAC Digital Volume, range in [0x0, 0xff], which means [-95dB, 32dB], 0.5dB/Step, while 0 means Mute, 1 means -95dB
		*/
#define __JY6311_DAC_DigVol_Get(regmap)\
	JY6311_READ_REG(regmap, JY6311_DAC_DVC_CTRL)

/**
		* @brief  DAC Auto Mute Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_AutoMute_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_SMUTE, JY6311_DAC_AMUTE_EN_Msk)

/**
		* @brief  DAC Auto Mute Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_AutoMute_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_SMUTE, JY6311_DAC_AMUTE_EN_Msk)

/**
		* @brief  DAC Zero Cross Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_ZeroCross_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_SMUTE, JY6311_DAC_ZERO_CROSS_EN_Msk)

/**
		* @brief  DAC Zero Cross Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_ZeroCross_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_SMUTE, JY6311_DAC_ZERO_CROSS_EN_Msk)

/**
		* @brief  DAC Soft Volume Ramp Rate Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  rate DAC Soft Volume Ramp Rate, see @ref JY6311_SoftVolRampRateETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_SoftVolRampRate_Set(regmap, rate)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_SMUTE,\
		JY6311_DAC_SOFT_VOL_RATE_Msk,\
		(rate) << JY6311_DAC_SOFT_VOL_RATE_Pos)

/**
		* @brief  DAC Soft Volume Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_SoftVol_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_SMUTE, JY6311_DAC_SOFT_VOL_EN_Msk)

/**
		* @brief  DAC Soft Volume Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_SoftVol_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_SMUTE, JY6311_DAC_SOFT_VOL_EN_Msk)

/**
		* @brief  DAC Digital Mixer Gain ADC_DO 0dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_MixerGainADCDO_0dB(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_DMIX_CTRL,\
	JY6311_DAC_DMX_GAIN_ADC_DO_Msk)

/**
		* @brief  DAC Digital Mixer Gain ADC_DO -6dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_MixerGainADCDO_Minus6dB(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_DMIX_CTRL,\
							JY6311_DAC_DMX_GAIN_ADC_DO_Msk)

/**
		* @brief  DAC Digital Mixer Gain DAC_DI 0dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_MixerGainDACDI_0dB(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_DMIX_CTRL,\
	JY6311_DAC_DMX_GAIN_DAC_DI_Msk)

/**
		* @brief  DAC Digital Mixer Gain DAC_DI -6dB
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_MixerGainDACDI_Minus6dB(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_DMIX_CTRL,\
							JY6311_DAC_DMX_GAIN_DAC_DI_Msk)

/**
		* @brief  DAC Digital Mixer Source ADC_DO Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_MixerSrcADCDO_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_DMIX_CTRL,\
							JY6311_DAC_DMX_SRC_ADC_DO_Msk)

/**
		* @brief  DAC Digital Mixer Source ADC_DO Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_MixerSrcADCDO_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_DMIX_CTRL,\
	JY6311_DAC_DMX_SRC_ADC_DO_Msk)

/**
		* @brief  DAC Digital Mixer Source DAC_DI Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_MixerSrcDACDI_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_DMIX_CTRL,\
							JY6311_DAC_DMX_SRC_DAC_DI_Msk)

/**
		* @brief  DAC Digital Mixer Source DAC_DI Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Dig_MixerSrcDACDI_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_DMIX_CTRL,\
	JY6311_DAC_DMX_SRC_DAC_DI_Msk)

/**
		* @brief  DAC EQ Band3 Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_EQ_CTRL, JY6311_DAC_EQ3_EN_Msk)

/**
		* @brief  DAC EQ Band3 Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_EQ_CTRL, JY6311_DAC_EQ3_EN_Msk)

/**
		* @brief  DAC EQ Band2 Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_EQ_CTRL, JY6311_DAC_EQ2_EN_Msk)

/**
		* @brief  DAC EQ Band2 Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_EQ_CTRL, JY6311_DAC_EQ2_EN_Msk)

/**
		* @brief  DAC EQ Band1 Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_EQ_CTRL, JY6311_DAC_EQ1_EN_Msk)

/**
		* @brief  DAC EQ Band1 Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_EQ_CTRL, JY6311_DAC_EQ1_EN_Msk)

/**
		* @brief  DAC EQ All Band Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ_AllBand_En(regmap)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ_CTRL, 0x7)

/**
		* @brief  DAC EQ All Band Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ_AllBand_Dis(regmap)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ_CTRL, 0x0)

/**
		* @brief  DAC EQ Band1 Coefficient b0 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0h DAC EQ Band1 Coefficient b0 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b0h_Set(regmap, b0h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b0_H, b0h)

/**
		* @brief  DAC EQ Band1 Coefficient b0 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0m DAC EQ Band1 Coefficient b0 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b0m_Set(regmap, b0m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b0_M, b0m)

/**
		* @brief  DAC EQ Band1 Coefficient b0 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0l DAC EQ Band1 Coefficient b0 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b0l_Set(regmap, b0l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b0_L, b0l)

/**
		* @brief  DAC EQ Band1 Coefficient b1 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1h DAC EQ Band1 Coefficient b1 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b1h_Set(regmap, b1h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b1_H, b1h)

/**
		* @brief  DAC EQ Band1 Coefficient b1 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1m DAC EQ Band1 Coefficient b1 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b1m_Set(regmap, b1m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b1_M, b1m)

/**
		* @brief  DAC EQ Band1 Coefficient b1 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1l DAC EQ Band1 Coefficient b1 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b1l_Set(regmap, b1l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b1_L, b1l)

/**
		* @brief  DAC EQ Band1 Coefficient b2 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2h DAC EQ Band1 Coefficient b2 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b2h_Set(regmap, b2h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b2_H, b2h)

/**
		* @brief  DAC EQ Band1 Coefficient b2 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2m DAC EQ Band1 Coefficient b2 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b2m_Set(regmap, b2m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b2_M, b2m)

/**
		* @brief  DAC EQ Band1 Coefficient b2 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2l DAC EQ Band1 Coefficient b2 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_b2l_Set(regmap, b2l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_b2_L, b2l)

/**
		* @brief  DAC EQ Band1 Coefficient a1 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1h DAC EQ Band1 Coefficient a1 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_a1h_Set(regmap, a1h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_a1_H, a1h)

/**
		* @brief  DAC EQ Band1 Coefficient a1 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1m DAC EQ Band1 Coefficient a1 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_a1m_Set(regmap, a1m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_a1_M, a1m)

/**
		* @brief  DAC EQ Band1 Coefficient a1 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1l DAC EQ Band1 Coefficient a1 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_a1l_Set(regmap, a1l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_a1_L, a1l)

/**
		* @brief  DAC EQ Band1 Coefficient a2 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2h DAC EQ Band1 Coefficient a2 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_a2h_Set(regmap, a2h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_a2_H, a2h)

/**
		* @brief  DAC EQ Band1 Coefficient a2 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2m DAC EQ Band1 Coefficient a2 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_a2m_Set(regmap, a2m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_a2_M, a2m)

/**
		* @brief  DAC EQ Band1 Coefficient a2 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2l DAC EQ Band1 Coefficient a2 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ1_Coff_a2l_Set(regmap, a2l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ1_a2_L, a2l)

/**
		* @brief  DAC EQ Band2 Coefficient b0 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0h DAC EQ Band2 Coefficient b0 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b0h_Set(regmap, b0h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b0_H, b0h)

/**
		* @brief  DAC EQ Band2 Coefficient b0 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0m DAC EQ Band2 Coefficient b0 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b0m_Set(regmap, b0m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b0_M, b0m)

/**
		* @brief  DAC EQ Band2 Coefficient b0 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0l DAC EQ Band2 Coefficient b0 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b0l_Set(regmap, b0l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b0_L, b0l)

/**
		* @brief  DAC EQ Band2 Coefficient b1 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1h DAC EQ Band2 Coefficient b1 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b1h_Set(regmap, b1h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b1_H, b1h)

/**
		* @brief  DAC EQ Band2 Coefficient b1 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1m DAC EQ Band2 Coefficient b1 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b1m_Set(regmap, b1m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b1_M, b1m)

/**
		* @brief  DAC EQ Band2 Coefficient b1 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1l DAC EQ Band2 Coefficient b1 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b1l_Set(regmap, b1l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b1_L, b1l)

/**
		* @brief  DAC EQ Band2 Coefficient b2 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2h DAC EQ Band2 Coefficient b2 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b2h_Set(regmap, b2h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b2_H, b2h)

/**
		* @brief  DAC EQ Band2 Coefficient b2 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2m DAC EQ Band2 Coefficient b2 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b2m_Set(regmap, b2m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b2_M, b2m)

/**
		* @brief  DAC EQ Band2 Coefficient b2 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2l DAC EQ Band2 Coefficient b2 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_b2l_Set(regmap, b2l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_b2_L, b2l)

/**
		* @brief  DAC EQ Band2 Coefficient a1 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1h DAC EQ Band2 Coefficient a1 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_a1h_Set(regmap, a1h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_a1_H, a1h)

/**
		* @brief  DAC EQ Band2 Coefficient a1 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1m DAC EQ Band2 Coefficient a1 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_a1m_Set(regmap, a1m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_a1_M, a1m)

/**
		* @brief  DAC EQ Band2 Coefficient a1 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1l DAC EQ Band2 Coefficient a1 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_a1l_Set(regmap, a1l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_a1_L, a1l)

/**
		* @brief  DAC EQ Band2 Coefficient a2 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2h DAC EQ Band2 Coefficient a2 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_a2h_Set(regmap, a2h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_a2_H, a2h)

/**
		* @brief  DAC EQ Band2 Coefficient a2 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2m DAC EQ Band2 Coefficient a2 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_a2m_Set(regmap, a2m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_a2_M, a2m)

/**
		* @brief  DAC EQ Band2 Coefficient a2 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2l DAC EQ Band2 Coefficient a2 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ2_Coff_a2l_Set(regmap, a2l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ2_a2_L, a2l)

/**
		* @brief  DAC EQ Band3 Coefficient b0 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0h DAC EQ Band3 Coefficient b0 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b0h_Set(regmap, b0h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b0_H, b0h)

/**
		* @brief  DAC EQ Band3 Coefficient b0 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0m DAC EQ Band3 Coefficient b0 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b0m_Set(regmap, b0m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b0_M, b0m)

/**
		* @brief  DAC EQ Band3 Coefficient b0 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b0l DAC EQ Band3 Coefficient b0 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b0l_Set(regmap, b0l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b0_L, b0l)

/**
		* @brief  DAC EQ Band3 Coefficient b1 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1h DAC EQ Band3 Coefficient b1 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b1h_Set(regmap, b1h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b1_H, b1h)

/**
		* @brief  DAC EQ Band3 Coefficient b1 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1m DAC EQ Band3 Coefficient b1 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b1m_Set(regmap, b1m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b1_M, b1m)

/**
		* @brief  DAC EQ Band3 Coefficient b1 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b1l DAC EQ Band3 Coefficient b1 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b1l_Set(regmap, b1l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b1_L, b1l)

/**
		* @brief  DAC EQ Band3 Coefficient b2 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2h DAC EQ Band3 Coefficient b2 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b2h_Set(regmap, b2h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b2_H, b2h)

/**
		* @brief  DAC EQ Band3 Coefficient b2 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2m DAC EQ Band3 Coefficient b2 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b2m_Set(regmap, b2m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b2_M, b2m)

/**
		* @brief  DAC EQ Band3 Coefficient b2 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  b2l DAC EQ Band3 Coefficient b2 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_b2l_Set(regmap, b2l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_b2_L, b2l)

/**
		* @brief  DAC EQ Band3 Coefficient a1 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1h DAC EQ Band3 Coefficient a1 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_a1h_Set(regmap, a1h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_a1_H, a1h)

/**
		* @brief  DAC EQ Band3 Coefficient a1 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1m DAC EQ Band3 Coefficient a1 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_a1m_Set(regmap, a1m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_a1_M, a1m)

/**
		* @brief  DAC EQ Band3 Coefficient a1 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a1l DAC EQ Band3 Coefficient a1 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_a1l_Set(regmap, a1l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_a1_L, a1l)

/**
		* @brief  DAC EQ Band3 Coefficient a2 High 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2h DAC EQ Band3 Coefficient a2 High 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_a2h_Set(regmap, a2h)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_a2_H, a2h)

/**
		* @brief  DAC EQ Band3 Coefficient a2 Middle 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2m DAC EQ Band3 Coefficient a2 Middle 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_a2m_Set(regmap, a2m)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_a2_M, a2m)

/**
		* @brief  DAC EQ Band3 Coefficient a2 Low 8bit Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  a2l DAC EQ Band3 Coefficient a2 Low 8bit
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_EQ3_Coff_a2l_Set(regmap, a2l)\
	JY6311_WRITE_REG(regmap, JY6311_DAC_EQ3_a2_L, a2l)

/**
		* @brief  DAC DRC smooth filter mode Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  mode DAC DRC smooth filter mode, see @ref JY6311_DRCSmoothModeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCSmoothMode_Set(regmap, mode)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_CTRL,\
		JY6311_DAC_DRC_SMTH_MODE_Msk,\
		(mode) << JY6311_DAC_DRC_SMTH_MODE_Pos)

/**
		* @brief  DAC DRC smooth filter Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCSmooth_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_DRC_CTRL, JY6311_DAC_DRC_SMTH_EN_Msk)

/**
		* @brief  DAC DRC smooth filter Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCSmooth_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_DRC_CTRL,\
	JY6311_DAC_DRC_SMTH_EN_Msk)

/**
		* @brief  DAC DRC Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRC_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_DAC_DRC_CTRL, JY6311_DAC_DRC_EN_Msk)

/**
		* @brief  DAC DRC Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRC_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_DAC_DRC_CTRL, JY6311_DAC_DRC_EN_Msk)

/**
		* @brief  DAC DRC Enable State Get
		* @param  regmap JY6311 struct regmap pointer
		* @return DAC DRC Enable State
		*/
#define __JY6311_DAC_DRCEn_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_DAC_DRC_CTRL,\
						JY6311_DAC_DRC_EN_Msk, JY6311_DAC_DRC_EN_Pos)

/**
		* @brief  DAC DRC peak filter attack time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time DAC DRC peak filter attack time, see @ref JY6311_DRCPeakAtkTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCPeakAtkTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_PEAK_CTRL,\
		JY6311_DAC_DRC_PEAK_AT_Msk,\
		(time) << JY6311_DAC_DRC_PEAK_AT_Pos)

/**
		* @brief  DAC DRC peak filter release time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time DAC DRC peak filter release time, see @ref JY6311_DRCPeakRlsTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCPeakRlsTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_PEAK_CTRL,\
		JY6311_DAC_DRC_PEAK_RT_Msk,\
		(time) << JY6311_DAC_DRC_PEAK_RT_Pos)

/**
		* @brief  DAC DRC attack time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time DAC DRC attack time, see @ref JY6311_DRCAtkTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCAtkTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_ATK_TIME,\
		JY6311_DAC_DRC_ATK_TIME_Msk,\
		(time) << JY6311_DAC_DRC_ATK_TIME_Pos)

/**
		* @brief  DAC DRC decay time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time DAC DRC decay time, see @ref JY6311_DRCDcyTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCDcyTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_ATK_TIME,\
		JY6311_DAC_DRC_DCY_TIME_Msk,\
		(time) << JY6311_DAC_DRC_DCY_TIME_Pos)

/**
		* @brief  DAC DRC limiter threshold Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  thres DAC DRC limiter threshold, range in [0, 31], which means [0, -31dB] threshold, with step size -1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCLmtThres_Set(regmap, thres)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_THD1,\
		JY6311_DAC_DRC_LMT_THD_Msk,\
		(thres) << JY6311_DAC_DRC_LMT_THD_Pos)

/**
		* @brief  DAC DRC compressor threshold Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  thres DAC DRC compressor threshold, range in [0, 63], which means [0, -63dB] threshold, with step size -1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCCmpThres_Set(regmap, thres)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_THD2,\
		JY6311_DAC_DRC_CMP_THD_Msk,\
		(thres) << JY6311_DAC_DRC_CMP_THD_Pos)

/**
		* @brief  DAC DRC expander threshold Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  thres DAC DRC expander threshold, range in [0, 63], which means [-18dB, -81dB] threshold, with step size -1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCExpThres_Set(regmap, thres)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_THD3,\
		JY6311_DAC_DRC_EXP_THD_Msk,\
		(thres) << JY6311_DAC_DRC_EXP_THD_Pos)

/**
		* @brief  DAC DRC noise gate threshold Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  thres DAC DRC noise gate threshold, range in [0, 63], which means [-35dB, -98dB] threshold, with step size -1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCNgThres_Set(regmap, thres)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_THD4,\
		JY6311_DAC_DRC_NG_THD_Msk,\
		(thres) << JY6311_DAC_DRC_NG_THD_Pos)

/**
		* @brief  DAC DRC limiter slope Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  slope DAC DRC limiter slope, see @ref JY6311_DRCLmtSlopeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCLmtSlope_Set(regmap, slope)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_SLP1,\
		JY6311_DAC_DRC_LMT_SLP_Msk,\
		(slope) << JY6311_DAC_DRC_LMT_SLP_Pos)

/**
		* @brief  DAC DRC compressor slope Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  slope DAC DRC compressor slope, see @ref JY6311_DRCCmpSlopeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCCmpSlope_Set(regmap, slope)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_SLP1,\
		JY6311_DAC_DRC_CMP_SLP_Msk,\
		(slope) << JY6311_DAC_DRC_CMP_SLP_Pos)

/**
		* @brief  DAC DRC expander slope Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  slope DAC DRC expander slope, see @ref JY6311_DRCExpSlopeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCExpSlope_Set(regmap, slope)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_SLP2,\
		JY6311_DAC_DRC_EXP_SLP_Msk,\
		(slope) << JY6311_DAC_DRC_EXP_SLP_Pos)

/**
		* @brief  DAC DRC noise gate slope Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  slope DAC DRC noise gate slope, see @ref JY6311_DRCNgSlopeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCNgSlope_Set(regmap, slope)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_SLP2,\
		JY6311_DAC_DRC_NG_SLP_Msk,\
		(slope) << JY6311_DAC_DRC_NG_SLP_Pos)

/**
		* @brief  DAC DRC makeup gain Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  gain DAC DRC makeup gain, range in [0, 15], which means [0dB, 15dB], with step size 1dB
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DRCGain_Set(regmap, gain)\
	JY6311_MODIFY_REG(regmap, JY6311_DAC_DRC_SLP2,\
		JY6311_DAC_DRC_GAIN_Msk,\
		(gain) << JY6311_DAC_DRC_GAIN_Pos)

/**
		* @brief  DAC DRC makeup gain Get
		* @param  regmap JY6311 struct regmap pointer
		* @return DAC DRC makeup gain, range in [0, 15], which means [0dB, 15dB], with step size 1dB
		*/
#define __JY6311_DAC_DRCGain_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_DAC_DRC_SLP2,\
						JY6311_DAC_DRC_GAIN_Msk,\
						JY6311_DAC_DRC_GAIN_Pos)

/**
		* @brief  ADC PGA Gain Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  gain ADC PGA Gain, see @ref JY6311_ADC_PGAGainETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_PGAGain_Set(regmap, gain)\
	JY6311_MODIFY_REG(regmap, JY6311_ANA_ADC_CTRL1,\
		JY6311_ADC_PGA_GAIN_Msk,\
		(gain) << JY6311_ADC_PGA_GAIN_Pos)

/**
		* @brief  ADC SDM conversion Start
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SDM_Conv_Start(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_ADC_CTRL1, JY6311_ADC_CONV_EN_Msk)

/**
		* @brief  ADC SDM conversion remain resetting status
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SDM_Conv_Reset(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_ADC_CTRL1, JY6311_ADC_CONV_EN_Msk)

/**
		* @brief  ADC SDM related circuit Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SDM_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_ADC_CTRL1, JY6311_ADC_SDM_EN_Msk)

/**
		* @brief  ADC SDM related circuit Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SDM_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_ADC_CTRL1, JY6311_ADC_SDM_EN_Msk)

/**
		* @brief  ADC PGA related circuit Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_PGA_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_ADC_CTRL1, JY6311_ADC_PGA_EN_Msk)

/**
		* @brief  ADC PGA related circuit Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_PGA_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_ADC_CTRL1, JY6311_ADC_PGA_EN_Msk)

/**
		* @brief  ADC SDM conversion Start/Enable and PGA Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SDMConvPGA_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_ADC_CTRL1,\
							JY6311_ADC_CONV_EN_Msk | JY6311_ADC_SDM_EN_Msk |\
							JY6311_ADC_PGA_EN_Msk)

/**
		* @brief  ADC SDM conversion Start/Enable and PGA Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SDMConvPGA_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_ADC_CTRL1,\
	JY6311_ADC_CONV_EN_Msk | JY6311_ADC_SDM_EN_Msk |\
	JY6311_ADC_PGA_EN_Msk)

/**
		* @brief  ADC PGA fast Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_PGA_Fast_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_ADC_CTRL2,\
							JY6311_ADC_PGA_FAST_SET_Msk)

/**
		* @brief  ADC PGA fast Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_PGA_Fast_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_ADC_CTRL2,\
	JY6311_ADC_PGA_FAST_SET_Msk)

/**
		* @brief  ADC PGA optimize Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  val ADC PGA optimize Set value
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_PGA_Optimize_Set(regmap, val)\
	JY6311_MODIFY_REG(regmap, JY6311_ANA_ADC_CTRL2,\
		JY6311_ADC_PGA_OPTIMIZE_Msk,\
		(val) << JY6311_ADC_PGA_OPTIMIZE_Pos)

/**
		* @brief  ADC SDM optimize Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  val ADC SDM optimize Set value
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_ADC_SDM_Optimize_Set(regmap, val)\
	JY6311_MODIFY_REG(regmap, JY6311_ANA_ADC_CTRL3,\
		JY6311_ADC_SDM_OPTIMIZE_Msk,\
		(val) << JY6311_ADC_SDM_OPTIMIZE_Pos)

/**
		* @brief  DAC Output Mode Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  mode DAC Output Mode, see @ref JY6311_DAC_OutModeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutMode_Set(regmap, mode)\
	JY6311_MODIFY_REG(regmap, JY6311_ANA_DAC_CTRL1,\
		JY6311_DAC_OUT_MODE_Msk,\
		(mode) << JY6311_DAC_OUT_MODE_Pos)

/**
		* @brief  DAC Output Mode Get
		* @param  regmap JY6311 struct regmap pointer
		* @return DAC Output Mode
		*/
#define __JY6311_DAC_OutMode_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_ANA_DAC_CTRL1,\
						JY6311_DAC_OUT_MODE_Msk,\
						JY6311_DAC_OUT_MODE_Pos)

/**
		* @brief  DAC Output Source DAC Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutSrc_DAC_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL1, JY6311_DAC_OUT_SEL_DAC_Msk)

/**
		* @brief  DAC Output Source DAC Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutSrc_DAC_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL1,\
	JY6311_DAC_OUT_SEL_DAC_Msk)

/**
		* @brief  DAC Output Source MIC Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutSrc_MIC_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL1, JY6311_DAC_OUT_SEL_MIC_Msk)

/**
		* @brief  DAC Output Source MIC Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutSrc_MIC_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL1,\
	JY6311_DAC_OUT_SEL_MIC_Msk)

/**
		* @brief  DAC Output Stage Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Out_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL1, JY6311_DAC_OUT_EN_Msk)

/**
		* @brief  DAC Output Stage Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_Out_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL1, JY6311_DAC_OUT_EN_Msk)

/**
		* @brief  DAC DCT Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DCT_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL1, JY6311_DAC_DCT_EN_Msk)

/**
		* @brief  DAC DCT Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_DCT_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL1, JY6311_DAC_DCT_EN_Msk)

/**
		* @brief  DAC Output Stage And DCT Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutDCT_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL1,\
							JY6311_DAC_OUT_EN_Msk | JY6311_DAC_DCT_EN_Msk)

/**
		* @brief  DAC Output Stage And DCT Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutDCT_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL1,\
	JY6311_DAC_OUT_EN_Msk | JY6311_DAC_DCT_EN_Msk)

/**
		* @brief  DAC Output Auto Ramp Up Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutAutoRampUp_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL2, JY6311_DAC_AUTO_RAMP_Msk)

/**
		* @brief  DAC Output Auto Ramp Up Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutAutoRampUp_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL2, JY6311_DAC_AUTO_RAMP_Msk)

/**
		* @brief  DAC Output Auto Ramp Up Enable State Get
		* @param  regmap JY6311 struct regmap pointer
		* @return DAC Output Auto Ramp Up Enable State
		*/
#define __JY6311_DAC_OutAutoRampUpEn_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_ANA_DAC_CTRL2,\
						JY6311_DAC_AUTO_RAMP_Msk,\
						JY6311_DAC_AUTO_RAMP_Pos)

/**
		* @brief  DAC Output charging time after ramp up Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time DAC Output charging time, see @ref JY6311_DAC_OutChargeTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutChargeTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_ANA_DAC_CTRL2,\
		JY6311_DAC_CHARGING_TIME_Msk,\
		(time) << JY6311_DAC_CHARGING_TIME_Pos)

/**
		* @brief  DAC Output charging time after ramp up Get
		* @param  regmap JY6311 struct regmap pointer
		* @return DAC Output charging time
		*/
#define __JY6311_DAC_OutChargeTime_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_ANA_DAC_CTRL2,\
						JY6311_DAC_CHARGING_TIME_Msk,\
						JY6311_DAC_CHARGING_TIME_Pos)

/**
		* @brief  DAC Output Ramp Time Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  time DAC Output Ramp Time, see @ref JY6311_DAC_OutRampTimeETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutRampTime_Set(regmap, time)\
	JY6311_MODIFY_REG(regmap, JY6311_ANA_DAC_CTRL2,\
		JY6311_DAC_RAMP_TIME_Msk,\
		(time) << JY6311_DAC_RAMP_TIME_Pos)

/**
		* @brief  DAC Output Ramp Time Get
		* @param  regmap JY6311 struct regmap pointer
		* @return DAC Output Ramp Time
		*/
#define __JY6311_DAC_OutRampTime_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_ANA_DAC_CTRL2,\
						JY6311_DAC_RAMP_TIME_Msk,\
						JY6311_DAC_RAMP_TIME_Pos)

/**
		* @brief  DAC Output ramp up function Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutRampUp_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL2, JY6311_DAC_RAMP_EN_Msk)

/**
		* @brief  DAC Output ramp up function Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutRampUp_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL2, JY6311_DAC_RAMP_EN_Msk)

/**
		* @brief  DAC Output ramp up function Enable State Get
		* @param  regmap JY6311 struct regmap pointer
		* @return DAC Output ramp up function Enable State
		*/
#define __JY6311_DAC_OutRampUpEn_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_ANA_DAC_CTRL2,\
						JY6311_DAC_RAMP_EN_Msk, JY6311_DAC_RAMP_EN_Pos)

/**
		* @brief  DAC auto ramp anti-pop optimize
		* @param  regmap JY6311 struct regmap pointer
		* @param  val DAC auto ramp anti-pop optimize value
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_AutoRamp_Optimize_Set(regmap, val)\
	JY6311_WRITE_REG(regmap, JY6311_ANA_DAC_CTRL, val)

/**
		* @brief  DAC anti-pop resistor Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  res DAC anti-pop resistor @ref JY6311_DAC_AntiPopResETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_AntiPopRes_Set(regmap, res)\
	JY6311_MODIFY_REG(regmap, JY6311_ANA_DAC_CTRL,\
		JY6311_DAC_RPOP_SEL_Msk,\
		(res) << JY6311_DAC_RPOP_SEL_Pos)

/**
		* @brief  DAC RDAC Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_RDAC_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL, JY6311_DAC_RDAC_EN_Msk)

/**
		* @brief  DAC RDAC Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_RDAC_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL, JY6311_DAC_RDAC_EN_Msk)

/**
		* @brief  DAC RDAC ramp end Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_RDAC_RampEnd_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL, JY6311_DAC_RDAC_END_Msk)

/**
		* @brief  DAC RDAC ramp end Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_RDAC_RampEnd_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL, JY6311_DAC_RDAC_END_Msk)

/**
		* @brief  DAC Output pad pull dowm Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutPadPullDown_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL, JY6311_DACOUT_PULL_DOWN_Msk)

/**
		* @brief  DAC Output pad pull dowm Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutPadPullDown_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL,\
	JY6311_DACOUT_PULL_DOWN_Msk)

/**
		* @brief  DAC Output reference to vref
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutRefTo_VREF(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ANA_DAC_CTRL, JY6311_DAC_OUT_SW_VREF_Msk)

/**
		* @brief  DAC Output reference to rdac
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OutRefTo_RDAC(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ANA_DAC_CTRL,\
	JY6311_DAC_OUT_SW_VREF_Msk)

/**
		* @brief  DAC OPOUT optimize Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  val DAC OPOUT optimize value
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAC_OPOUT_Optimize_Set(regmap, val)\
	JY6311_MODIFY_REG(regmap, JY6311_ANA_DAC_CTRL3,\
		JY6311_DAC_OPOUT_OPTIMIZE_Msk,\
		(val) << JY6311_DAC_OPOUT_OPTIMIZE_Pos)

/**
		* @brief  I2C Pad Driver Level Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  lvl I2C Pad Driver Level, see @ref JY6311_PadDrvLvlETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_I2C_PadDrvLvl_Set(regmap, lvl)\
	JY6311_MODIFY_REG(regmap, JY6311_ADDA_DEBUG,\
		JY6311_I2C_PAD_DRV_LEVEL_Msk,\
		(lvl) << JY6311_I2C_PAD_DRV_LEVEL_Pos)

/**
		* @brief  DAAD Loop Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAAD_Loop_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADDA_DEBUG, JY6311_DAAD_LOOP_EN_Msk)

/**
		* @brief  DAAD Loop Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DAAD_Loop_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADDA_DEBUG, JY6311_DAAD_LOOP_EN_Msk)

/**
		* @brief  ADC/DAC Debug Function Enable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_Debug_En(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADDA_DEBUG, JY6311_DBUG_EN_Msk)

/**
		* @brief  ADC/DAC Debug Function Disable
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_Debug_Dis(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADDA_DEBUG, JY6311_DBUG_EN_Msk)

/**
		* @brief  ADC/DAC Debug Function Enable Get
		* @param  regmap JY6311 struct regmap pointer
		* @return ADC/DAC Debug Function Enable Status
		*/
#define __JY6311_DebugEn_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_ADDA_DEBUG, JY6311_DBUG_EN_Msk,\
						JY6311_DBUG_EN_Pos)

/**
		* @brief  Debug Function Select DAC
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DebugSel_DAC(regmap)\
	JY6311_SET_BIT(regmap, JY6311_ADDA_DEBUG, JY6311_DBUG_SEL_Msk)

/**
		* @brief  Debug Function Select ADC
		* @param  regmap JY6311 struct regmap pointer
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DebugSel_ADC(regmap)\
	JY6311_CLEAR_BIT(regmap, JY6311_ADDA_DEBUG, JY6311_DBUG_SEL_Msk)

/**
		* @brief  Debug Function Get
		* @param  regmap JY6311 struct regmap pointer
		* @return Debug Function: 0->ADC; 1->DAC
		*/
#define __JY6311_DebugFunc_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_ADDA_DEBUG, JY6311_DBUG_SEL_Msk,\
						JY6311_DBUG_SEL_Pos)

/**
		* @brief  Debug Pattern Set
		* @param  regmap JY6311 struct regmap pointer
		* @param  pat Debug Pattern, see @ref JY6311_DbgPatETypeDef
		* @retval 0      Success
		* @retval others Failed
		*/
#define __JY6311_DebugPat_Set(regmap, pat)\
	JY6311_MODIFY_REG(regmap, JY6311_ADDA_DEBUG, JY6311_DEBUG_PTN_Msk,\
		(pat) << JY6311_DEBUG_PTN_Pos)

/**
		* @brief  Debug Pattern Get
		* @param  regmap JY6311 struct regmap pointer
		* @return Debug Pattern
		*/
#define __JY6311_DebugPat_Get(regmap)\
	JY6311_READ_BIT_SHIFT(regmap, JY6311_ADDA_DEBUG, JY6311_DEBUG_PTN_Msk,\
						JY6311_DEBUG_PTN_Pos)

/**
		* @brief  Chip ID Get
		* @param  regmap JY6311 struct regmap pointer
		* @return Chip ID, see @ref JY6311_CHIP_ID
		*/
#define __JY6311_Chip_ID_Get(regmap) JY6311_READ_REG(regmap, JY6311_CHIP_VER)

/**
		* @}
		*/

/**
		* @}
		*/

/* Exported Types ------------------------------------------------------------*/
/** @defgroup JY6311_Exported_Types JY6311 Exported Types
		* @brief    JY6311 Exported Types
		* @{
		*/

/** @defgroup JY6311_Exported_Types_Group1 JY6311 Register Address Definition
		* @brief    JY6311 Register Address Definition
		* @{
		*/

/**
		* @brief JY6311 Register Definition
		*/
typedef enum {
	// Power and PLL control register
	JY6311_SRST =
		0x00, /*!< Chip Soft Reset Register                       */
	JY6311_PWR_CTRL1, /*!< Power Control Register 1                       */
	JY6311_PWR_CTRL2, /*!< Power Control Register 2                       */
	JY6311_PLL_CTRL, /*!< PLL Control Register                           */
	JY6311_PLL_CFG1, /*!< PLL Configure Register 1                       */
	JY6311_PLL_CFG2, /*!< PLL Configure Register 2                       */
	JY6311_PLL_CFG3, /*!< PLL Configure Register 3                       */

	// Clock Control Register
	JY6311_SYSCLK_CTRL =
		0x0A, /*!< System Clock Control Register                  */
	JY6311_MODCLK_EN, /*!< Module Clock Control Register                  */
	JY6311_ADDA_FS, /*!< ADDA Sampling Frequency Control Register       */
	JY6311_ADC_CLK_CTRL, /*!< ADC Clock Control Register                     */
	JY6311_DAC_CLK_CTRL, /*!< DAC Clock Control Register                     */

	// I2S Control Register
	JY6311_I2S_CTRL =
		0x10, /*!< I2S Control Register                           */
	JY6311_I2S_FMT1, /*!< I2S Format Configure Register 1                */
	JY6311_I2S_FMT2, /*!< I2S Format Configure Register 2                */
	JY6311_I2S_FMT3, /*!< I2S Format Configure Register 3                */
	JY6311_I2S_TX_CTRL, /*!< I2S TX Control Register                        */
	JY6311_I2S_RX_CTRL, /*!< I2S RX Control Register                        */
	JY6311_I2S_TXM_CTRL, /*!< I2S TX Mixer Control Register                  */
	JY6311_I2S_RXM_CTRL, /*!< I2S RX Mixer Control Register                  */
	JY6311_I2S_PAD_CTRL, /*!< I2S PAD Control Register                       */

	// ADC Digital control Register
	JY6311_ADC_DIG_CTRL =
		0x1A, /*!< ADC Digital Control Register                   */
	JY6311_ADC_HPF_COEF, /*!< ADC HPF Coefficient Register                   */
	JY6311_ADC_DVC_CTRL, /*!< ADC Digital Volume Control Register            */
	JY6311_ADC_SMUTE, /*!< ADC Digital Soft-Mute Control Register         */

	// ADC EQ Control Register
	JY6311_ADC_EQ_CTRL =
		0x20, /*!< ADC EQ Control Register                        */
	JY6311_ADC_EQ1_b0_H, /*!< ADC EQ Band1 Coefficient b0 Register 1         */
	JY6311_ADC_EQ1_b0_M, /*!< ADC EQ Band1 Coefficient b0 Register 2         */
	JY6311_ADC_EQ1_b0_L, /*!< ADC EQ Band1 Coefficient b0 Register 3         */
	JY6311_ADC_EQ1_b1_H, /*!< ADC EQ Band1 Coefficient b1 Register 1         */
	JY6311_ADC_EQ1_b1_M, /*!< ADC EQ Band1 Coefficient b1 Register 2         */
	JY6311_ADC_EQ1_b1_L, /*!< ADC EQ Band1 Coefficient b1 Register 3         */
	JY6311_ADC_EQ1_b2_H, /*!< ADC EQ Band1 Coefficient b2 Register 1         */
	JY6311_ADC_EQ1_b2_M, /*!< ADC EQ Band1 Coefficient b2 Register 2         */
	JY6311_ADC_EQ1_b2_L, /*!< ADC EQ Band1 Coefficient b2 Register 3         */
	JY6311_ADC_EQ1_a1_H, /*!< ADC EQ Band1 Coefficient a1 Register 1         */
	JY6311_ADC_EQ1_a1_M, /*!< ADC EQ Band1 Coefficient a1 Register 2         */
	JY6311_ADC_EQ1_a1_L, /*!< ADC EQ Band1 Coefficient a1 Register 3         */
	JY6311_ADC_EQ1_a2_H, /*!< ADC EQ Band1 Coefficient a2 Register 1         */
	JY6311_ADC_EQ1_a2_M, /*!< ADC EQ Band1 Coefficient a2 Register 2         */
	JY6311_ADC_EQ1_a2_L, /*!< ADC EQ Band1 Coefficient a2 Register 3         */

	// ADC DRC Control Register
	JY6311_ADC_DRC_CTRL =
		0x30, /*!< ADC DRC Control Register                       */
	JY6311_ADC_PEAK_CTRL, /*!< ADC DRC Peak Filter Control Register           */
	JY6311_ADC_ATK_TIME, /*!< ADC DRC ATK/DCY Time Register                  */
	JY6311_ADC_DRC_THD1, /*!< ADC DRC Threshold Register 1                   */
	JY6311_ADC_DRC_THD2, /*!< ADC DRC Threshold Register 2                   */
	JY6311_ADC_DRC_THD3, /*!< ADC DRC Threshold Register 3                   */
	JY6311_ADC_DRC_THD4, /*!< ADC DRC Threshold Register 4                   */
	JY6311_ADC_DRC_SLP1, /*!< ADC DRC Slope Register 1                       */
	JY6311_ADC_DRC_SLP2, /*!< ADC DRC Slope Register 2                       */

	// DAC Digital control Register
	JY6311_DAC_DIG_CTRL =
		0x3A, /*!< DAC Digital Control Register                   */
	JY6311_DAC_DVC_CTRL, /*!< DAC Digital Volume Control Register            */
	JY6311_DAC_SMUTE, /*!< DAC Digital Soft-Mute Control Register         */
	JY6311_DAC_DMIX_CTRL, /*!< DAC Digital Mixer Control Register             */

	// DAC EQ Control Register
	JY6311_DAC_EQ_CTRL =
		0x40, /*!< DAC EQ Control Register                        */
	JY6311_DAC_EQ1_b0_H, /*!< DAC EQ Band1 Coefficient b0 Register 1         */
	JY6311_DAC_EQ1_b0_M, /*!< DAC EQ Band1 Coefficient b0 Register 2         */
	JY6311_DAC_EQ1_b0_L, /*!< DAC EQ Band1 Coefficient b0 Register 3         */
	JY6311_DAC_EQ1_b1_H, /*!< DAC EQ Band1 Coefficient b1 Register 1         */
	JY6311_DAC_EQ1_b1_M, /*!< DAC EQ Band1 Coefficient b1 Register 2         */
	JY6311_DAC_EQ1_b1_L, /*!< DAC EQ Band1 Coefficient b1 Register 3         */
	JY6311_DAC_EQ1_b2_H, /*!< DAC EQ Band1 Coefficient b2 Register 1         */
	JY6311_DAC_EQ1_b2_M, /*!< DAC EQ Band1 Coefficient b2 Register 2         */
	JY6311_DAC_EQ1_b2_L, /*!< DAC EQ Band1 Coefficient b2 Register 3         */
	JY6311_DAC_EQ1_a1_H, /*!< DAC EQ Band1 Coefficient a1 Register 1         */
	JY6311_DAC_EQ1_a1_M, /*!< DAC EQ Band1 Coefficient a1 Register 2         */
	JY6311_DAC_EQ1_a1_L, /*!< DAC EQ Band1 Coefficient a1 Register 3         */
	JY6311_DAC_EQ1_a2_H, /*!< DAC EQ Band1 Coefficient a2 Register 1         */
	JY6311_DAC_EQ1_a2_M, /*!< DAC EQ Band1 Coefficient a2 Register 2         */
	JY6311_DAC_EQ1_a2_L, /*!< DAC EQ Band1 Coefficient a2 Register 3         */
	JY6311_DAC_EQ2_b0_H =
		0x51, /*!< DAC EQ Band2 Coefficient b0 Register 1         */
	JY6311_DAC_EQ2_b0_M, /*!< DAC EQ Band2 Coefficient b0 Register 2         */
	JY6311_DAC_EQ2_b0_L, /*!< DAC EQ Band2 Coefficient b0 Register 3         */
	JY6311_DAC_EQ2_b1_H, /*!< DAC EQ Band2 Coefficient b1 Register 1         */
	JY6311_DAC_EQ2_b1_M, /*!< DAC EQ Band2 Coefficient b1 Register 2         */
	JY6311_DAC_EQ2_b1_L, /*!< DAC EQ Band2 Coefficient b1 Register 3         */
	JY6311_DAC_EQ2_b2_H, /*!< DAC EQ Band2 Coefficient b2 Register 1         */
	JY6311_DAC_EQ2_b2_M, /*!< DAC EQ Band2 Coefficient b2 Register 2         */
	JY6311_DAC_EQ2_b2_L, /*!< DAC EQ Band2 Coefficient b2 Register 3         */
	JY6311_DAC_EQ2_a1_H, /*!< DAC EQ Band2 Coefficient a1 Register 1         */
	JY6311_DAC_EQ2_a1_M, /*!< DAC EQ Band2 Coefficient a1 Register 2         */
	JY6311_DAC_EQ2_a1_L, /*!< DAC EQ Band2 Coefficient a1 Register 3         */
	JY6311_DAC_EQ2_a2_H, /*!< DAC EQ Band2 Coefficient a2 Register 1         */
	JY6311_DAC_EQ2_a2_M, /*!< DAC EQ Band2 Coefficient a2 Register 2         */
	JY6311_DAC_EQ2_a2_L, /*!< DAC EQ Band2 Coefficient a2 Register 3         */
	JY6311_DAC_EQ3_b0_H =
		0x61, /*!< DAC EQ Band3 Coefficient b0 Register 1         */
	JY6311_DAC_EQ3_b0_M, /*!< DAC EQ Band3 Coefficient b0 Register 2         */
	JY6311_DAC_EQ3_b0_L, /*!< DAC EQ Band3 Coefficient b0 Register 3         */
	JY6311_DAC_EQ3_b1_H, /*!< DAC EQ Band3 Coefficient b1 Register 1         */
	JY6311_DAC_EQ3_b1_M, /*!< DAC EQ Band3 Coefficient b1 Register 2         */
	JY6311_DAC_EQ3_b1_L, /*!< DAC EQ Band3 Coefficient b1 Register 3         */
	JY6311_DAC_EQ3_b2_H, /*!< DAC EQ Band3 Coefficient b2 Register 1         */
	JY6311_DAC_EQ3_b2_M, /*!< DAC EQ Band3 Coefficient b2 Register 2         */
	JY6311_DAC_EQ3_b2_L, /*!< DAC EQ Band3 Coefficient b2 Register 3         */
	JY6311_DAC_EQ3_a1_H, /*!< DAC EQ Band3 Coefficient a1 Register 1         */
	JY6311_DAC_EQ3_a1_M, /*!< DAC EQ Band3 Coefficient a1 Register 2         */
	JY6311_DAC_EQ3_a1_L, /*!< DAC EQ Band3 Coefficient a1 Register 3         */
	JY6311_DAC_EQ3_a2_H, /*!< DAC EQ Band3 Coefficient a2 Register 1         */
	JY6311_DAC_EQ3_a2_M, /*!< DAC EQ Band3 Coefficient a2 Register 2         */
	JY6311_DAC_EQ3_a2_L, /*!< DAC EQ Band3 Coefficient a2 Register 3         */

	// DAC DRC Control Register
	JY6311_DAC_DRC_CTRL =
		0x70, /*!< DAC DRC Control Register                       */
	JY6311_DAC_PEAK_CTRL, /*!< DAC DRC Peak Filter Control Register           */
	JY6311_DAC_ATK_TIME, /*!< DAC DRC ATK/DCY Time Register                  */
	JY6311_DAC_DRC_THD1, /*!< DAC DRC Threshold Register 1                   */
	JY6311_DAC_DRC_THD2, /*!< DAC DRC Threshold Register 2                   */
	JY6311_DAC_DRC_THD3, /*!< DAC DRC Threshold Register 3                   */
	JY6311_DAC_DRC_THD4, /*!< DAC DRC Threshold Register 4                   */
	JY6311_DAC_DRC_SLP1, /*!< DAC DRC Slope Register 1                       */
	JY6311_DAC_DRC_SLP2, /*!< DAC DRC Slope Register 2                       */

	// ADC Analog Control Register
	JY6311_ANA_ADC_CTRL1 =
		0x7A, /*!< ADC Analog Control Register 1                  */
	JY6311_ANA_ADC_CTRL2, /*!< ADC Analog Control Register 2                  */
	JY6311_ANA_ADC_CTRL3, /*!< ADC Analog Control Register 3                  */
	JY6311_ANA_ADC_TUNE1 =
		0x7E, /*!< ADC Analog Tuning Register 1                   */
	JY6311_ANA_ADC_TUNE2, /*!< ADC Analog Tuning Register 2                   */

	// DAC Analog Control Register
	JY6311_ANA_DAC_CTRL1 =
		0x80, /*!< DAC Analog Control Register 1                  */
	JY6311_ANA_DAC_CTRL2, /*!< DAC Analog Control Register 2                  */
	JY6311_ANA_DAC_CTRL =
		0x82, /*!< DAC Analog Control Register                    */
	JY6311_ANA_DAC_CTRL3 =
		0x83, /*!< DAC Analog Control Register 3                  */
	JY6311_ANA_DAC_TUNE1, /*!< DAC Analog Tuning Register 1                   */
	JY6311_ANA_DAC_TUNE2, /*!< DAC Analog Tuning Register 2                   */

	// Debug Register
	JY6311_ADDA_DEBUG =
		0xFA, /*!< ADDA Digital Debug Register                    */
	JY6311_CHIP_VER =
		0xFF, /*!< Chip version Register                          */

	// JY6311 Max Register
	JY6311_MAX_REG =
		JY6311_CHIP_VER, /*!< JY6311 Max Register                        */
} JY6311_RegETypeDef;

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Types_Group2 JY6311 Register Config Enum Definition
		* @brief    JY6311 Register Config Enum Definition
		* @{
		*/

/**
		* @brief JY6311 ALDO Output Voltage Definition
		*/
typedef enum {
	JY6311_ALDO_VOL_1V6 = 0, /*!< ALDO Output Voltage 1.6V       */
	JY6311_ALDO_VOL_1V65, /*!< ALDO Output Voltage 1.65V      */
	JY6311_ALDO_VOL_1V7, /*!< ALDO Output Voltage 1.7V       */
	JY6311_ALDO_VOL_1V75, /*!< ALDO Output Voltage 1.75V      */
	JY6311_ALDO_VOL_1V8, /*!< ALDO Output Voltage 1.8V       */
	JY6311_ALDO_VOL_1V85, /*!< ALDO Output Voltage 1.85V      */
	JY6311_ALDO_VOL_1V9, /*!< ALDO Output Voltage 1.9V       */
	JY6311_ALDO_VOL_1V95, /*!< ALDO Output Voltage 1.95V      */
} JY6311_ALDOVolETypeDef;

/**
		* @brief JY6311 Micbias chop frequency @6144kHz Definition
		*/
typedef enum {
	JY6311_MICBIAS_CHOP_FREQ_24KHz =
		0, /*!< Micbias chop frequency 24KHz   */
	JY6311_MICBIAS_CHOP_FREQ_48KHz, /*!< Micbias chop frequency 48KHz   */
	JY6311_MICBIAS_CHOP_FREQ_96KHz, /*!< Micbias chop frequency 96KHz   */
	JY6311_MICBIAS_CHOP_FREQ_192KHz, /*!< Micbias chop frequency 192KHz  */
	JY6311_MICBIAS_CHOP_FREQ_384KHz, /*!< Micbias chop frequency 384KHz  */
	JY6311_MICBIAS_CHOP_FREQ_768KHz, /*!< Micbias chop frequency 768KHz  */
	JY6311_MICBIAS_CHOP_FREQ_1536KHz, /*!< Micbias chop frequency 1536KHz */
	JY6311_MICBIAS_CHOP_FREQ_3072KHz, /*!< Micbias chop frequency 3072KHz */
} JY6311_MicbiasChopFreqETypeDef;

/**
		* @brief JY6311 PLL Charge pump bias current Definition
		*/
typedef enum {
	JY6311_PLL_CP_BIAS_CURR_1uA = 0, /*!< PLL Cp bias current 1uA        */
	JY6311_PLL_CP_BIAS_CURR_2uA, /*!< PLL Cp bias current 2uA        */
	JY6311_PLL_CP_BIAS_CURR_3uA, /*!< PLL Cp bias current 3uA        */
	JY6311_PLL_CP_BIAS_CURR_4uA, /*!< PLL Cp bias current 4uA        */
} JY6311_PLLCpBiasCurrETypeDef;

/**
		* @brief JY6311 Micbias output voltage Definition
		*/
typedef enum {
	JY6311_MICBIAS_VOL_1V8 = 0, /*!< Micbias output voltage 1.8V    */
	JY6311_MICBIAS_VOL_2V1, /*!< Micbias output voltage 2.1V    */
	JY6311_MICBIAS_VOL_2V3, /*!< Micbias output voltage 2.3V    */
	JY6311_MICBIAS_VOL_2V5, /*!< Micbias output voltage 2.5V    */
} JY6311_MicbiasVolETypeDef;

/**
		* @brief JY6311 PLL LDO Output Voltage Definition
		*/
typedef enum {
	JY6311_PLL_LDO_VOL_1V4 = 0, /*!< PLL LDO Output Voltage 1.4V    */
	JY6311_PLL_LDO_VOL_1V5, /*!< PLL LDO Output Voltage 1.5V    */
	JY6311_PLL_LDO_VOL_1V6, /*!< PLL LDO Output Voltage 1.6V    */
	JY6311_PLL_LDO_VOL_1V7, /*!< PLL LDO Output Voltage 1.7V    */
} JY6311_PLLLDOVolETypeDef;

/**
		* @brief JY6311 PLL Clock Source Definition
		*/
typedef enum {
	JY6311_PLLCLK_SRC_MCLK = 0, /*!< PLL Clock Source MCLK          */
	JY6311_PLLCLK_SRC_BCLK, /*!< PLL Clock Source BCLK          */
} JY6311_PLLCLKSrcETypeDef;

/**
		* @brief JY6311 System Clock Source Definition
		*/
typedef enum {
	JY6311_SYSCLK_SRC_MCLK = 0, /*!< System Clock Source MCLK       */
	JY6311_SYSCLK_SRC_BCLK, /*!< System Clock Source BCLK       */
	JY6311_SYSCLK_SRC_PLL, /*!< System Clock Source PLL        */
} JY6311_SysclkSrcETypeDef;

/**
		* @brief JY6311 ADC/DAC Sample Rate Definition
		*/
typedef enum {
	JY6311_ADDA_SR_8K = 0, /*!< ADC/DAC Sample Rate 8K         */
	JY6311_ADDA_SR_12K, /*!< ADC/DAC Sample Rate 12K        */
	JY6311_ADDA_SR_16K, /*!< ADC/DAC Sample Rate 16K        */
	JY6311_ADDA_SR_24K, /*!< ADC/DAC Sample Rate 24K        */
	JY6311_ADDA_SR_32K, /*!< ADC/DAC Sample Rate 32K        */
	JY6311_ADDA_SR_48K, /*!< ADC/DAC Sample Rate 48K        */
	JY6311_ADDA_SR_96K, /*!< ADC/DAC Sample Rate 96K        */
	JY6311_ADDA_SR_192K, /*!< ADC/DAC Sample Rate 192K       */

	JY6311_ADDA_SR_11025 = 1, /*!< ADC/DAC Sample Rate 11.025K    */
	JY6311_ADDA_SR_22050 = 3, /*!< ADC/DAC Sample Rate 22.05K     */
	JY6311_ADDA_SR_44100 = 5, /*!< ADC/DAC Sample Rate 44.1K      */
	JY6311_ADDA_SR_88200, /*!< ADC/DAC Sample Rate 88.2K      */
	JY6311_ADDA_SR_176400, /*!< ADC/DAC Sample Rate 176.4K     */
} JY6311_ADDA_SmpRateETypeDef;

/**
		* @brief JY6311 ADC/DAC Oversampling Ratio Definition
		*/
typedef enum {
	JY6311_ADDA_OSR_32 = 0, /*!< ADC/DAC OSR 32                 */
	JY6311_ADDA_OSR_64, /*!< ADC/DAC OSR 64                 */
	JY6311_ADDA_OSR_128, /*!< ADC/DAC OSR 128                */
	JY6311_ADDA_OSR_256, /*!< ADC/DAC OSR 256                */
} JY6311_ADDA_OSRETypeDef;

/**
		* @brief JY6311 ADC/DAC DCLK(Oversampling Clock) Divide Definition
		*/
typedef enum {
	JY6311_ADDA_DCLK_DIV_1 = 0, /*!< ADC/DAC DCLK divide 1          */
	JY6311_ADDA_DCLK_DIV_2, /*!< ADC/DAC DCLK divide 2          */
	JY6311_ADDA_DCLK_DIV_3, /*!< ADC/DAC DCLK divide 3          */
	JY6311_ADDA_DCLK_DIV_4, /*!< ADC/DAC DCLK divide 4          */
	JY6311_ADDA_DCLK_DIV_6, /*!< ADC/DAC DCLK divide 6          */
	JY6311_ADDA_DCLK_DIV_8, /*!< ADC/DAC DCLK divide 8          */
	JY6311_ADDA_DCLK_DIV_12, /*!< ADC/DAC DCLK divide 12         */
	JY6311_ADDA_DCLK_DIV_16, /*!< ADC/DAC DCLK divide 16         */
	JY6311_ADDA_DCLK_DIV_24, /*!< ADC/DAC DCLK divide 24         */
} JY6311_ADDA_DCLKDivETypeDef;

/**
		* @brief JY6311 MCLK IO Pin Function Definition
		*/
typedef enum {
	JY6311_MCLK_IO_PIN_FUNC_INPUT =
		0, /*!< Pin Func Input                 */
	JY6311_MCLK_IO_PIN_FUNC_OUTPUT_PDMCLK, /*!< Pin Func OUTPUT_PDMCLK         */
	JY6311_MCLK_IO_PIN_FUNC_OUTPUT_SYSCLK, /*!< Pin Func OUTPUT_SYSCLK         */
} JY6311_MclkIOPinFuncETypeDef;

/**
		* @brief JY6311 I2S Role Definition
		*/
typedef enum {
	JY6311_I2S_ROLE_SLAVE = 0, /*!< I2S Role Slave                 */
	JY6311_I2S_ROLE_MASTER, /*!< I2S Role Master                */
} JY6311_I2SRoleETypeDef;

/**
		* @brief JY6311 I2S BCLK Divide from SYSCLK Definition
		*/
typedef enum {
	JY6311_I2S_BCLK_DIV_1 = 0, /*!< I2S BCLK divide 1              */
	JY6311_I2S_BCLK_DIV_2, /*!< I2S BCLK divide 2              */
	JY6311_I2S_BCLK_DIV_3, /*!< I2S BCLK divide 3              */
	JY6311_I2S_BCLK_DIV_4, /*!< I2S BCLK divide 4              */
	JY6311_I2S_BCLK_DIV_6, /*!< I2S BCLK divide 6              */
	JY6311_I2S_BCLK_DIV_8, /*!< I2S BCLK divide 8              */
	JY6311_I2S_BCLK_DIV_12, /*!< I2S BCLK divide 12             */
	JY6311_I2S_BCLK_DIV_16, /*!< I2S BCLK divide 16             */
	JY6311_I2S_BCLK_DIV_24, /*!< I2S BCLK divide 24             */
} JY6311_I2S_BCLKDivETypeDef;

/**
		* @brief JY6311 I2S Format Definition
		*/
typedef enum {
	JY6311_I2S_FMT_I2S = 0, /*!< I2S Format I2S_Standard        */
	JY6311_I2S_FMT_LEFT_J, /*!< I2S Format Left-Justified      */
	JY6311_I2S_FMT_PCM_A, /*!< I2S Format PCM_A               */
	JY6311_I2S_FMT_PCM_B, /*!< I2S Format PCM_B               */
} JY6311_I2S_FmtETypeDef;

/**
		* @brief JY6311 I2S Word Length Definition
		*/
typedef enum {
	JY6311_I2S_WORD_LEN_16bit = 0, /*!< I2S Word Length 16bit          */
	JY6311_I2S_WORD_LEN_20bit, /*!< I2S Word Length 20bit          */
	JY6311_I2S_WORD_LEN_24bit, /*!< I2S Word Length 24bit          */
	JY6311_I2S_WORD_LEN_32bit, /*!< I2S Word Length 32bit          */
} JY6311_I2S_WordLenETypeDef;

/**
		* @brief JY6311 I2S Tx Slot Mapping Definition
		*/
typedef enum {
	JY6311_TX_SLOT_MAP_TXL = 0, /*!< I2S Tx Slot Map TXL            */
	JY6311_TX_SLOT_MAP_TXR, /*!< I2S Tx Slot Map TXR            */
} JY6311_I2S_TxSlotMapETypeDef;

/**
		* @brief JY6311 I2S Rx Channel Mapping Definition
		*/
typedef enum {
	JY6311_I2S_RX_CH_MAP_SLOT0 = 0, /*!< I2S Rx Channel Map Slot0       */
	JY6311_I2S_RX_CH_MAP_SLOT1, /*!< I2S Rx Channel Map Slot1       */
} JY6311_I2S_RxChMapETypeDef;

/**
		* @brief JY6311 I2S/I2C Pad Driver Level Definition
		*/
typedef enum {
	JY6311_PAD_DRV_LVL_0 = 0, /*!< Pad Driver Level 0             */
	JY6311_PAD_DRV_LVL_1, /*!< Pad Driver Level 1             */
	JY6311_PAD_DRV_LVL_2, /*!< Pad Driver Level 2             */
	JY6311_PAD_DRV_LVL_3, /*!< Pad Driver Level 3             */
} JY6311_PadDrvLvlETypeDef;

/**
		* @brief JY6311 ADC Delay Function Definition
		*/
typedef enum {
	JY6311_ADC_DELAY_FUNC_0ms = 0, /*!< ADC Delay Function 0ms         */
	JY6311_ADC_DELAY_FUNC_4ms, /*!< ADC Delay Function 4ms         */
	JY6311_ADC_DELAY_FUNC_8ms, /*!< ADC Delay Function 8ms         */
	JY6311_ADC_DELAY_FUNC_16ms, /*!< ADC Delay Function 16ms        */
} JY6311_ADCDelayFuncETypeDef;

/**
		* @brief JY6311 ADC HPF Coefficient Definition
		*/
typedef enum {
	JY6311_ADC_HPF_COFF_1Hz = 0, /*!< ADC HPF Coefficient 1Hz        */
	JY6311_ADC_HPF_COFF_10Hz, /*!< ADC HPF Coefficient 10Hz       */
	JY6311_ADC_HPF_COFF_20Hz, /*!< ADC HPF Coefficient 20Hz       */
	JY6311_ADC_HPF_COFF_70Hz, /*!< ADC HPF Coefficient 70Hz       */
	JY6311_ADC_HPF_COFF_200Hz, /*!< ADC HPF Coefficient 200Hz      */
} JY6311_ADC_HPFCoffETypeDef;

/**
		* @brief JY6311 ADC/DAC Soft Volume Ramp Rate Definition
		*/
typedef enum {
	JY6311_SOFT_VOL_RAMP_RATE_4RAMPCLK =
		0, /*!< Volume Ramp Rate 4RAMPCLK      */
	JY6311_SOFT_VOL_RAMP_RATE_8RAMPCLK, /*!< Volume Ramp Rate 8RAMPCLK      */
	JY6311_SOFT_VOL_RAMP_RATE_16RAMPCLK, /*!< Volume Ramp Rate 16RAMPCLK     */
	JY6311_SOFT_VOL_RAMP_RATE_32RAMPCLK, /*!< Volume Ramp Rate 32RAMPCLK     */
	JY6311_SOFT_VOL_RAMP_RATE_64RAMPCLK, /*!< Volume Ramp Rate 64RAMPCLK     */
	JY6311_SOFT_VOL_RAMP_RATE_128RAMPCLK, /*!< Volume Ramp Rate 128RAMPCLK    */
	JY6311_SOFT_VOL_RAMP_RATE_256RAMPCLK, /*!< Volume Ramp Rate 256RAMPCLK    */
	JY6311_SOFT_VOL_RAMP_RATE_512RAMPCLK, /*!< Volume Ramp Rate 512RAMPCLK    */
} JY6311_SoftVolRampRateETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC Smooth Filter Mode Definition
		*/
typedef enum {
	JY6311_DRC_SMOOTH_MODE_IMPROVED =
		0, /*!< DRC Smooth mode Improved       */
	JY6311_DRC_SMOOTH_MODE_TRADITIONAL, /*!< DRC Smooth mode Traditional    */
} JY6311_DRCSmoothModeETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC peak filter attack time Definition
		*/
typedef enum {
	JY6311_DRC_PEAK_ATK_TIME_1Ts = 0, /*!< peak attack time 1Ts           */
	JY6311_DRC_PEAK_ATK_TIME_2Ts, /*!< peak attack time 2Ts           */
	JY6311_DRC_PEAK_ATK_TIME_4Ts, /*!< peak attack time 4Ts           */
	JY6311_DRC_PEAK_ATK_TIME_8Ts, /*!< peak attack time 8Ts           */
	JY6311_DRC_PEAK_ATK_TIME_16Ts, /*!< peak attack time 16Ts          */
	JY6311_DRC_PEAK_ATK_TIME_32Ts, /*!< peak attack time 32Ts          */
	JY6311_DRC_PEAK_ATK_TIME_64Ts, /*!< peak attack time 64Ts          */
	JY6311_DRC_PEAK_ATK_TIME_128Ts, /*!< peak attack time 128Ts         */
	JY6311_DRC_PEAK_ATK_TIME_256Ts, /*!< peak attack time 256Ts         */
	JY6311_DRC_PEAK_ATK_TIME_1024Ts, /*!< peak attack time 1024Ts        */
} JY6311_DRCPeakAtkTimeETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC peak filter release time Definition
		*/
typedef enum {
	JY6311_DRC_PEAK_RLS_TIME_64Ts =
		0, /*!< peak release time 64Ts         */
	JY6311_DRC_PEAK_RLS_TIME_128Ts, /*!< peak release time 128Ts        */
	JY6311_DRC_PEAK_RLS_TIME_256Ts, /*!< peak release time 256Ts        */
	JY6311_DRC_PEAK_RLS_TIME_512Ts, /*!< peak release time 512Ts        */
	JY6311_DRC_PEAK_RLS_TIME_1024Ts, /*!< peak release time 1024Ts       */
	JY6311_DRC_PEAK_RLS_TIME_2048Ts, /*!< peak release time 2048Ts       */
	JY6311_DRC_PEAK_RLS_TIME_4096Ts, /*!< peak release time 4096Ts       */
	JY6311_DRC_PEAK_RLS_TIME_8192Ts, /*!< peak release time 8192Ts       */
	JY6311_DRC_PEAK_RLS_TIME_16384Ts, /*!< peak release time 16384Ts      */
	JY6311_DRC_PEAK_RLS_TIME_32768Ts, /*!< peak release time 32768Ts      */
} JY6311_DRCPeakRlsTimeETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC attack time Definition
		*/
typedef enum {
	JY6311_DRC_ATK_TIME_2Ts = 0, /*!< attack time 2Ts                */
	JY6311_DRC_ATK_TIME_4Ts, /*!< attack time 4Ts                */
	JY6311_DRC_ATK_TIME_8Ts, /*!< attack time 8Ts                */
	JY6311_DRC_ATK_TIME_16Ts, /*!< attack time 16Ts               */
	JY6311_DRC_ATK_TIME_32Ts, /*!< attack time 32Ts               */
	JY6311_DRC_ATK_TIME_64Ts, /*!< attack time 64Ts               */
	JY6311_DRC_ATK_TIME_128Ts, /*!< attack time 128Ts              */
	JY6311_DRC_ATK_TIME_256Ts, /*!< attack time 256Ts              */
	JY6311_DRC_ATK_TIME_512Ts, /*!< attack time 512Ts              */
	JY6311_DRC_ATK_TIME_1024Ts, /*!< attack time 1024Ts             */
	JY6311_DRC_ATK_TIME_2048Ts, /*!< attack time 2048Ts             */
	JY6311_DRC_ATK_TIME_4096Ts, /*!< attack time 4096Ts             */
} JY6311_DRCAtkTimeETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC decay time Definition
		*/
typedef enum {
	JY6311_DRC_DCY_TIME_64Ts = 0, /*!< decay time 64Ts                */
	JY6311_DRC_DCY_TIME_128Ts, /*!< decay time 128Ts               */
	JY6311_DRC_DCY_TIME_256Ts, /*!< decay time 256Ts               */
	JY6311_DRC_DCY_TIME_512Ts, /*!< decay time 512Ts               */
	JY6311_DRC_DCY_TIME_1024Ts, /*!< decay time 1024Ts              */
	JY6311_DRC_DCY_TIME_2048Ts, /*!< decay time 2048Ts              */
	JY6311_DRC_DCY_TIME_4096Ts, /*!< decay time 4096Ts              */
	JY6311_DRC_DCY_TIME_8192Ts, /*!< decay time 8192Ts              */
	JY6311_DRC_DCY_TIME_16384Ts, /*!< decay time 16384Ts             */
	JY6311_DRC_DCY_TIME_32768Ts, /*!< decay time 32768Ts             */
	JY6311_DRC_DCY_TIME_65536Ts, /*!< decay time 65536Ts             */
	JY6311_DRC_DCY_TIME_131072Ts, /*!< decay time 131072Ts            */
} JY6311_DRCDcyTimeETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC limiter slope Definition
		*/
typedef enum {
	JY6311_DRC_LMT_SLOPE_1_1 = 0, /*!< DRC limiter slope 1/1          */
	JY6311_DRC_LMT_SLOPE_1_2, /*!< DRC limiter slope 1/2          */
	JY6311_DRC_LMT_SLOPE_1_4, /*!< DRC limiter slope 1/4          */
	JY6311_DRC_LMT_SLOPE_1_8, /*!< DRC limiter slope 1/8          */
	JY6311_DRC_LMT_SLOPE_1_16, /*!< DRC limiter slope 1/16         */
	JY6311_DRC_LMT_SLOPE_1_32, /*!< DRC limiter slope 1/32         */
	JY6311_DRC_LMT_SLOPE_1_64, /*!< DRC limiter slope 1/64         */
	JY6311_DRC_LMT_SLOPE_0_1, /*!< DRC limiter slope 0/1          */
} JY6311_DRCLmtSlopeETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC compressor slope Definition
		*/
typedef enum {
	JY6311_DRC_CMP_SLOPE_1_1 = 0, /*!< DRC compressor slope 1/1       */
	JY6311_DRC_CMP_SLOPE_3_4, /*!< DRC compressor slope 3/4       */
	JY6311_DRC_CMP_SLOPE_1_2, /*!< DRC compressor slope 1/2       */
	JY6311_DRC_CMP_SLOPE_1_4, /*!< DRC compressor slope 1/4       */
	JY6311_DRC_CMP_SLOPE_1_8, /*!< DRC compressor slope 1/8       */
	JY6311_DRC_CMP_SLOPE_1_16, /*!< DRC compressor slope 1/16      */
	JY6311_DRC_CMP_SLOPE_1_32, /*!< DRC compressor slope 1/32      */
	JY6311_DRC_CMP_SLOPE_0_1, /*!< DRC compressor slope 0/1       */
} JY6311_DRCCmpSlopeETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC expander slope Definition
		*/
typedef enum {
	JY6311_DRC_EXP_SLOPE_1_1 = 0, /*!< DRC expander slope 1/1         */
	JY6311_DRC_EXP_SLOPE_2_1, /*!< DRC expander slope 2/1         */
	JY6311_DRC_EXP_SLOPE_4_1, /*!< DRC expander slope 4/1         */
	JY6311_DRC_EXP_SLOPE_8_1, /*!< DRC expander slope 8/1         */
} JY6311_DRCExpSlopeETypeDef;

/**
		* @brief JY6311 ADC/DAC DRC noise gate slope Definition
		*/
typedef enum {
	JY6311_DRC_NG_SLOPE_1_1 = 0, /*!< DRC noise gate slope 1/1       */
	JY6311_DRC_NG_SLOPE_2_1, /*!< DRC noise gate slope 2/1       */
	JY6311_DRC_NG_SLOPE_4_1, /*!< DRC noise gate slope 4/1       */
	JY6311_DRC_NG_SLOPE_8_1, /*!< DRC noise gate slope 8/1       */
} JY6311_DRCNgSlopeETypeDef;

/**
		* @brief JY6311 DAC Dither Amplitude Definition
		*/
typedef enum {
	JY6311_DAC_DITHER_AMP_1_8LSB = 0, /*!< DAC Dither Amplitude 1/8LSB    */
	JY6311_DAC_DITHER_AMP_2_8LSB, /*!< DAC Dither Amplitude 2/8LSB    */
	JY6311_DAC_DITHER_AMP_3_8LSB, /*!< DAC Dither Amplitude 3/8LSB    */
	JY6311_DAC_DITHER_AMP_4_8LSB, /*!< DAC Dither Amplitude 4/8LSB    */
} JY6311_DAC_DitherAmpETypeDef;

/**
		* @brief JY6311 ADC PGA Gain Definition
		*/
typedef enum {
	JY6311_ADC_PGA_GAIN_0dB = 0, /*!< ADC PGA Gain 0dB               */
	JY6311_ADC_PGA_GAIN_6dB = 2, /*!< ADC PGA Gain 6dB               */
	JY6311_ADC_PGA_GAIN_9dB, /*!< ADC PGA Gain 9dB               */
	JY6311_ADC_PGA_GAIN_12dB, /*!< ADC PGA Gain 12dB              */
	JY6311_ADC_PGA_GAIN_15dB, /*!< ADC PGA Gain 15dB              */
	JY6311_ADC_PGA_GAIN_18dB, /*!< ADC PGA Gain 18dB              */
	JY6311_ADC_PGA_GAIN_21dB, /*!< ADC PGA Gain 21dB              */
	JY6311_ADC_PGA_GAIN_24dB, /*!< ADC PGA Gain 24dB              */
	JY6311_ADC_PGA_GAIN_27dB, /*!< ADC PGA Gain 27dB              */
	JY6311_ADC_PGA_GAIN_30dB, /*!< ADC PGA Gain 30dB              */
	JY6311_ADC_PGA_GAIN_33dB, /*!< ADC PGA Gain 33dB              */
	JY6311_ADC_PGA_GAIN_36dB, /*!< ADC PGA Gain 36dB              */
	JY6311_ADC_PGA_GAIN_39dB, /*!< ADC PGA Gain 39dB              */
	JY6311_ADC_PGA_GAIN_42dB, /*!< ADC PGA Gain 42dB              */
} JY6311_ADC_PGAGainETypeDef;

/**
		* @brief JY6311 DAC Output Mode Definition
		*/
typedef enum {
	JY6311_DAC_OUT_MODE_SINGLE = 0, /*!< DAC Out Mode Single            */
	JY6311_DAC_OUT_MODE_DIFFERENTIAL, /*!< DAC Out Mode Differential      */
} JY6311_DAC_OutModeETypeDef;

/**
		* @brief JY6311 DAC Output charge time after ramp up Definition
		*/
typedef enum {
	JY6311_DAC_OUT_CHARGE_TIME_128ms =
		0, /*!< DAC Out charge time 128ms      */
	JY6311_DAC_OUT_CHARGE_TIME_256ms, /*!< DAC Out charge time 256ms      */
	JY6311_DAC_OUT_CHARGE_TIME_384ms, /*!< DAC Out charge time 384ms      */
	JY6311_DAC_OUT_CHARGE_TIME_512ms, /*!< DAC Out charge time 512ms      */
	JY6311_DAC_OUT_CHARGE_TIME_640ms, /*!< DAC Out charge time 640ms      */
	JY6311_DAC_OUT_CHARGE_TIME_768ms, /*!< DAC Out charge time 768ms      */
	JY6311_DAC_OUT_CHARGE_TIME_896ms, /*!< DAC Out charge time 896ms      */
	JY6311_DAC_OUT_CHARGE_TIME_1024ms, /*!< DAC Out charge time 1024ms     */
} JY6311_DAC_OutChargeTimeETypeDef;

/**
		* @brief JY6311 DAC Output ramp time Definition
		*/
typedef enum {
	JY6311_DAC_OUT_RAMP_TIME_256ms =
		0, /*!< DAC Out Ramp time 256ms        */
	JY6311_DAC_OUT_RAMP_TIME_512ms, /*!< DAC Out Ramp time 512ms        */
	JY6311_DAC_OUT_RAMP_TIME_768ms, /*!< DAC Out Ramp time 768ms        */
	JY6311_DAC_OUT_RAMP_TIME_1024ms, /*!< DAC Out Ramp time 1024ms       */
	JY6311_DAC_OUT_RAMP_TIME_1280ms, /*!< DAC Out Ramp time 1280ms       */
	JY6311_DAC_OUT_RAMP_TIME_1536ms, /*!< DAC Out Ramp time 1536ms       */
	JY6311_DAC_OUT_RAMP_TIME_1792ms, /*!< DAC Out Ramp time 1792ms       */
	JY6311_DAC_OUT_RAMP_TIME_2048ms, /*!< DAC Out Ramp time 2048ms       */
} JY6311_DAC_OutRampTimeETypeDef;

/**
		* @brief JY6311 DAC anti-pop resistor Definition
		*/
typedef enum {
	JY6311_DAC_ANTI_POP_RES_500ohm =
		0, /*!< anti-pop resistor 500ohm       */
	JY6311_DAC_ANTI_POP_RES_1000ohm, /*!< anti-pop resistor 1000ohm      */
	JY6311_DAC_ANTI_POP_RES_1500ohm, /*!< anti-pop resistor 1500ohm      */
	JY6311_DAC_ANTI_POP_RES_2000ohm, /*!< anti-pop resistor 2000ohm      */
} JY6311_DAC_AntiPopResETypeDef;

/**
		* @brief JY6311 ADC/DAC Debug Pattern Definition
		*/
typedef enum {
	JY6311_DBG_PAT_ZERO_DATA = 0, /*!< Debug Pattern Zero data        */
	JY6311_DBG_PAT_0dB_Sin = 3, /*!< Debug Pattern 0dB Sin          */

	// 22bit
	JY6311_DBG_PAT_0x296969 = 1, /*!< Debug Pattern 0x296969         */
	JY6311_DBG_PAT_0x048D15 = 2, /*!< Debug Pattern 0x048D15         */

	// 24bit
	JY6311_DBG_PAT_0xA5A5A5 = 1, /*!< Debug Pattern 0xA5A5A5         */
	JY6311_DBG_PAT_0x123454 = 2, /*!< Debug Pattern 0x123454         */

	// 20bit
	JY6311_DBG_PAT_0xA5A5A = 1, /*!< Debug Pattern 0xA5A5A          */
	JY6311_DBG_PAT_0x12345 = 2, /*!< Debug Pattern 0x12345          */

	// 16bit
	JY6311_DBG_PAT_0xA5A5 = 1, /*!< Debug Pattern 0xA5A5           */
	JY6311_DBG_PAT_0x1234 = 2, /*!< Debug Pattern 0x1234           */
} JY6311_DbgPatETypeDef;

/**
		* @}
		*/

/** @defgroup JY6311_Exported_Types_Group3 JY6311 User Common Types
		* @brief    JY6311 User Common Types
		* @{
		*/

/**
		* @brief JY6311 Status type definition
		*/
typedef enum {
	JY6311_OK = 0x00U, /*! JY6311 status OK                */
	JY6311_ERROR = 0x01U, /*! JY6311 status Error             */
	JY6311_BUSY = 0x02U, /*! JY6311 status Busy              */
	JY6311_TIMEOUT = 0x03U, /*! JY6311 status Timeout           */
	JY6311_FAILED = 0x04U, /*! JY6311 status Failed            */
	JY6311_INVALID = 0x05U, /*! JY6311 status Invalid           */
} JY6311_StatusETypeDef;

/**
		* @brief JY6311 Init Module definition
		*/
typedef enum {
	JY6311_INIT_MOD_NONE = 0, /*!< None       */
	JY6311_INIT_MOD_ADC = JY6311_BIT(0), /*!< ADC        */
	JY6311_INIT_MOD_DAC = JY6311_BIT(1), /*!< DAC        */
	JY6311_INIT_MOD_ADC_DAC = JY6311_BIT(0) |
		JY6311_BIT(1), /*!< ADC&DAC    */
} JY6311_InitModETypeDef;

/**
		* @brief JY6311 DAC Output Path Definition
		* @note  Headphone output path don't support 192K sample rate.
		*/
typedef enum {
	JY6311_DAC_OUT_PATH_HEADPHONE =
		0, /*!< DAC Output Path Headphone      */
	JY6311_DAC_OUT_PATH_LINEOUT, /*!< DAC Output Path Lineout        */
} JY6311_DAC_OutPathETypeDef;

/**
		* @brief JY6311 PDMCLK IO definition
		*/
typedef enum {
	JY6311_PDMCLK_IO_MCLK, /*!< PDMCLK IO select MCLK          */
	JY6311_PDMCLK_IO_DEV_ID, /*!< PDMCLK IO select DEV_ID        */
} JY6311_PDMClkIOETypeDef;

/**
		* @brief JY6311 External Clock Source definition
		*/
typedef enum {
	JY6311_EXT_CLK_SRC_MCLK = 0, /*!< External Clock Source MCLK     */
	JY6311_EXT_CLK_SRC_BCLK, /*!< External Clock Source BCLK     */
} JY6311_ExtClkSrcETypeDef;

/**
		* @brief JY6311 User sample rate definition
		*/
typedef enum {
	JY6311_USER_SR_NONE = 0, /*!< User sample rate None          */

	JY6311_USER_SR_8K = 8000, /*!< User sample rate 8000          */
	JY6311_USER_SR_16K = 16000, /*!< User sample rate 16000         */
	JY6311_USER_SR_32K = 32000, /*!< User sample rate 32000         */

	JY6311_USER_SR_12K = 12000, /*!< User sample rate 12000         */
	JY6311_USER_SR_24K = 24000, /*!< User sample rate 24000         */
	JY6311_USER_SR_48K = 48000, /*!< User sample rate 48000         */
	JY6311_USER_SR_96K = 96000, /*!< User sample rate 96000         */
	JY6311_USER_SR_192K = 192000, /*!< User sample rate 192000        */

	JY6311_USER_SR_11025 = 11025, /*!< User sample rate 11025         */
	JY6311_USER_SR_22050 = 22050, /*!< User sample rate 22050         */
	JY6311_USER_SR_44100 = 44100, /*!< User sample rate 44100         */
	JY6311_USER_SR_88200 = 88200, /*!< User sample rate 88200         */
	JY6311_USER_SR_176400 = 176400, /*!< User sample rate 176400        */
} JY6311_UserSmpRateETypeDef;

/**
		* @brief JY6311 ADC/DAC Work Mode definition
		*/
typedef enum {
	JY6311_ADDA_WORK_MODE_NORMAL = 0, /*!< Work Mode Normal               */
	JY6311_ADDA_WORK_MODE_DOUBLE_SPEED, /*!< Work Mode Double Speed         */
} JY6311_ADDA_WorkModeETypeDef;

/**
		* @brief JY6311 DAC output delay level definition
		* @note  The faster the delay of the DAC output, the louder the popping sound will be.
		*/
typedef enum {
	JY6311_DACOUT_DLY_LVL_FAST = 0, /*!< Delay level Fast               */
	JY6311_DACOUT_DLY_LVL_NORMAL, /*!< Delay level Normal             */
	JY6311_DACOUT_DLY_LVL_SLOW, /*!< Delay level Slow               */
	JY6311_DACOUT_DLY_LVL_SLOWEST, /*!< Delay level Slowest            */
	JY6311_DACOUT_DLY_LVL_NUMS, /*!< Delay level Numbers            */
} JY6311_DAC_OutDlyLvlETypeDef;

/**
		* @brief JY6311 I2S Config definition
		*/
typedef struct __JY6311_I2SCfgTypeDef {
	bool lrck_invert; /*!< LRCK invert flag               */
	bool bclk_invert; /*!< BCLK invert flag               */
	JY6311_I2SRoleETypeDef role; /*!< I2S role                       */
	JY6311_I2S_FmtETypeDef fmt; /*!< I2S format                     */
	//JY6311_I2S_WordLenETypeDef word_len;  /*!< I2S word length                */
} JY6311_I2SCfgTypeDef;

/**
		* @brief JY6311 SYSCLK Config definition
		* @note  i2s_lrck_period param means BCLK numbers in a LRCK period, which equal to slot_width * slot_nums,
		*        and only use in I2S master mode.When in I2S slave mode, please config it to 0.
		*/
typedef struct __JY6311_SysclkCfgTypeDef {
	uint32_t extclk_freq; /*!< External clock frequence   */
	JY6311_ExtClkSrcETypeDef extclk_src; /*!< External clock Source      */
	JY6311_UserSmpRateETypeDef
		play_smp_rate; /*!< Play sample rate           */
	JY6311_UserSmpRateETypeDef
		rec_smp_rate; /*!< Record sample rate         */
	JY6311_ADDA_WorkModeETypeDef work_mode; /*!< ADC/DAC work mode          */

	// Only use in I2S master mode
	uint16_t i2s_lrck_period; /*!< I2S LRCK Period            */
} JY6311_SysclkCfgTypeDef;

/**
		* @brief JY6311 PDM Config definition
		*/
typedef struct __JY6311_PDMCfgTypeDef {
	bool timing_invert; /*!< PDM timing invert flag         */
	JY6311_PDMClkIOETypeDef clk_io; /*!< PDMCLK IO, recommend DEVID     */
} JY6311_PDMCfgTypeDef;

/**
		* @brief JY6311 DTS config data definition
		*/
struct jy6311_data {
	// Common config params
	unsigned int dac_dig_vol; /*!< DAC digital volume             */
	unsigned int adc_pga_gain; /*!< ADC pga gain                   */
	unsigned int codec_id; /*!< Codec id, in [0, JY6311_CHIP_NUMS_MAX - 1] */
	unsigned int bus_chip_nums; /*!< Chips sharing the I2S bus      */
	unsigned int dacout_dly_lvl; /*!< DACOUT delay level             */
	JY6311_ExtClkSrcETypeDef
		extclk_src; /*!< External clock Source          */
	bool double_speed_en; /*!< ADDA CLK Double speed enable   */
	bool lineout_only_en; /*!< DAC output lineout only enable */

	// ADC PDM Interface config params
	bool adc_pdm_timing_invert; /*!< ADC PDM interface timing invert*/
	JY6311_PDMClkIOETypeDef
		adc_pdmclk_io; /*!< ADC PDMCLK IO select           */

	// ADC EQ/DRC config params
	bool adc_eq_en; /*!< ADC EQ Enable                  */
	bool adc_drc_en; /*!< ADC DRC Enable                 */
	/*!< ADC EQ Coefficient array      */
	int adc_eq_coff[JY6311_ADC_EQ_BAND_NUMS * JY6311_EQ_BAND_COFF_NUMS];
	int adc_drc_coff
		[JY6311_DRC_COFF_NUMS]; /*!< ADC DRC Coefficient array      */

	// DAC EQ/DRC config params
	bool dac_eq_en; /*!< DAC EQ Enable                  */
	bool dac_drc_en; /*!< DAC DRC Enable                 */
	/*!< DAC EQ Coefficient array      */
	int dac_eq_coff[JY6311_DAC_EQ_BAND_NUMS * JY6311_EQ_BAND_COFF_NUMS];
	int dac_drc_coff
		[JY6311_DRC_COFF_NUMS]; /*!< DAC DRC Coefficient array      */

	/*!< DAC EQ band numbers, judge from DAC EQ Coefficient array, don't need config in dts */
	int dac_eq_band_nums;
};

/**
		* @}
		*/

/**
		* @}
		*/

/* Exported Variables --------------------------------------------------------*/
/* Exported Functions --------------------------------------------------------*/

/**
		* @}
		*/

#endif /* _JY6311_H_ */

/************************* (C) COPYRIGHT Amplore *****END OF FILE***********/
