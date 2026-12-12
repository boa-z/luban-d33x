// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) 2020-2026 ArtInChip Inc.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/delay.h>
#include <sound/core.h>
#include <sound/jack.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include "../codecs/sgtl5000.h"

static int aic_sgtl5000_hw_params(struct snd_pcm_substream *substream,
				struct snd_pcm_hw_params *params)
{
	struct snd_soc_pcm_runtime *rtd = asoc_substream_to_rtd(substream);
	struct snd_soc_dai *codec_dai = asoc_rtd_to_codec(rtd, 0);
	struct snd_soc_dai *cpu_dai = asoc_rtd_to_cpu(rtd, 0);
	unsigned int rate = params_rate(params);
	u32 mclk;
	int ret;

	/* sgtl5000 does not support 512*rate when in 96000 fs */
	switch (rate) {
	case 96000:
		mclk = 256 * rate;
		break;
	default:
		mclk = 512 * rate;
		break;
	}

	/* Set SGTL5000's SYSCLK (provided by SAIF MCLK) */
	ret = snd_soc_dai_set_sysclk(codec_dai, 0, mclk, 0);
	if (ret) {
		dev_err(codec_dai->dev, "Failed to set sysclk to %u.%03uMHz\n",
			mclk / 1000000, mclk / 1000 % 1000);
		return ret;
	}

	/* The SAIF MCLK should be the same as SGTL5000_SYSCLK */
	ret = snd_soc_dai_set_sysclk(cpu_dai, 0, mclk, 0);
	if (ret) {
		dev_err(cpu_dai->dev, "Failed to set sysclk to %u.%03uMHz\n",
			mclk / 1000000, mclk / 1000 % 1000);
		return ret;
	}

	return 0;
}

static const struct snd_soc_ops aic_sgtl5000_snd_ops = {
	.hw_params = aic_sgtl5000_hw_params,
};

SND_SOC_DAILINK_DEFS(aic_sgtl5000,
	DAILINK_COMP_ARRAY(COMP_EMPTY()),
	DAILINK_COMP_ARRAY(COMP_CODEC(NULL, "sgtl5000")),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

static struct snd_soc_dai_link aic_sgtl5000_dai = {
	.name = "aic_sgtl5000",
	.stream_name = "aic_sgtl5000 PCM",

	.dai_fmt = SND_SOC_DAI_FORMAT_I2S |
			SND_SOC_DAIFMT_CBP_CFP |
			SND_SOC_DAIFMT_NB_NF,
	.ops = &aic_sgtl5000_snd_ops,
	SND_SOC_DAILINK_REG(aic_sgtl5000),
};

static struct snd_soc_card aic_sgtl5000 = {
	.name = "aic_sgtl5000",
	.owner = THIS_MODULE,
	.dai_link = &aic_sgtl5000_dai,
	.num_links = 1,
};

static int aic_sgtl5000_probe(struct platform_device *pdev)
{
	int ret;
	struct gpio_desc *gpiod_pa;
	struct device_node *np = pdev->dev.of_node;

	aic_sgtl5000.dev = &pdev->dev;

	aic_sgtl5000_dai.codecs->of_node = of_parse_phandle(np, "aic,codec-chip", 0);
	if (!aic_sgtl5000_dai.codecs->of_node) {
		dev_err(&pdev->dev,
			"Property 'aic,codec-chip' missing or invalid\n");
		return -EINVAL;
	}

	aic_sgtl5000_dai.cpus->of_node = of_parse_phandle(np, "aic,i2s-controller", 0);
	if (!aic_sgtl5000_dai.cpus->of_node) {
		dev_err(&pdev->dev,
			"Property 'aic,i2s-controller' missing or invalid\n");
		ret = -EINVAL;
		goto put_codec_of_node;
	}

	aic_sgtl5000_dai.platforms->of_node = aic_sgtl5000_dai.cpus->of_node;

	ret = snd_soc_register_card(&aic_sgtl5000);
	if (ret) {
		dev_err(&pdev->dev, "Sound card register failed %d\n", ret);
		goto put_cpu_of_node;
	}

	gpiod_pa = devm_gpiod_get(&pdev->dev, "pa", GPIOD_OUT_HIGH);
	if (IS_ERR(gpiod_pa))
		dev_warn(&pdev->dev, "Missing PA(Power Amplifier) gpio pin\n");

	return ret;

put_cpu_of_node:
	of_node_put(aic_sgtl5000_dai.cpus->of_node);
	aic_sgtl5000_dai.cpus->of_node = NULL;
put_codec_of_node:
	of_node_put(aic_sgtl5000_dai.codecs->of_node);
	aic_sgtl5000_dai.codecs->of_node = NULL;

	return ret;
}

static int aic_sgtl5000_remove(struct platform_device *pdev)
{
	snd_soc_unregister_card(&aic_sgtl5000);
	return 0;
}

static const struct of_device_id aic_sgtl5000_dt_ids[] = {
	{.compatible = "artinchip,aic-sgtl5000",},
	{/* sentinel */}
};

static struct platform_driver aic_sgtl5000_driver = {
	.driver = {
		.name = "aic_sgtl5000-audio",
		.of_match_table = aic_sgtl5000_dt_ids,
	},
	.probe = aic_sgtl5000_probe,
	.remove = aic_sgtl5000_remove,
};

module_platform_driver(aic_sgtl5000_driver);

MODULE_AUTHOR("hjh <jiehua.huang@artinchip.com>");
MODULE_DESCRIPTION("ALSA SoC driver for aic");
MODULE_LICENSE("GPL");

