// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) 2025-2026 Artinchip Inc.
 *
 * Minimal machine driver for I2S/SAI hardware loopback testing.
 * Pairs the CPU DAI with snd-soc-dummy codec — no external codec needed.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <sound/core.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

static int aic_dummy_hw_params(struct snd_pcm_substream *substream,
			       struct snd_pcm_hw_params *params)
{
	struct snd_soc_pcm_runtime *rtd = asoc_substream_to_rtd(substream);
	struct snd_soc_dai *cpu_dai = asoc_rtd_to_cpu(rtd, 0);
	unsigned int rate = params_rate(params);
	u32 mclk;
	int ret;

	switch (rate) {
	case 176400:
	case 88200:
	case 44100:
	case 22050:
	case 11025:
		mclk = 22579200;
		break;
	case 384000:
	case 192000:
	case 128000:
	case 96000:
	case 64000:
	case 48000:
	case 32000:
	case 24000:
	case 16000:
	case 12000:
	case 8000:
	default:
		mclk = 24576000;
		break;
	}

	ret = snd_soc_dai_set_sysclk(cpu_dai, 0, mclk, 0);
	if (ret) {
		dev_err(cpu_dai->dev, "Failed to set CPU DAI sysclk to %u\n", mclk);
		return ret;
	}

	return 0;
}

static const struct snd_soc_ops aic_dummy_ops = {
	.hw_params = aic_dummy_hw_params,
};

SND_SOC_DAILINK_DEFS(aic_dummy,
	DAILINK_COMP_ARRAY(COMP_EMPTY()),
	DAILINK_COMP_ARRAY(COMP_DUMMY()),
	DAILINK_COMP_ARRAY(COMP_EMPTY()));

static struct snd_soc_dai_link aic_dummy_dai_link = {
	.name = "aic_dummy",
	.stream_name = "aic_dummy PCM",
	/* CBP_CFP from codec-dummy perspective: the ASoC core flips it
	 * to CBC_CFC for the CPU DAI, which aic_i2s_set_fmt/aic_sai_set_fmt
	 * interpret as CPU master mode. See snd_soc_runtime_set_dai_fmt().
	 */
	.dai_fmt = SND_SOC_DAI_FORMAT_I2S |
		   SND_SOC_DAIFMT_CBP_CFP |
		   SND_SOC_DAIFMT_NB_NF,
	.ops = &aic_dummy_ops,
	SND_SOC_DAILINK_REG(aic_dummy),
};

static struct snd_soc_card aic_dummy_card = {
	.name = "aic_dummy",
	.owner = THIS_MODULE,
	.dai_link = &aic_dummy_dai_link,
	.num_links = 1,
};

/* Parse the CPU DAI, either SAI or I2S */
static int aic_dummy_parse_cpu(struct device *dev)
{
	struct device_node *np = dev->of_node;

	aic_dummy_dai_link.cpus->of_node =
		of_parse_phandle(np, "aic,sai-controller", 0);
	if (!aic_dummy_dai_link.cpus->of_node)
		aic_dummy_dai_link.cpus->of_node =
			of_parse_phandle(np, "aic,i2s-controller", 0);
	if (!aic_dummy_dai_link.cpus->of_node) {
		dev_err(dev, "'aic,sai-controller'/'aic,i2s-controller' missing or invalid\n");
		return -EINVAL;
	}

	return 0;
}

static int aic_dummy_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	int ret;

	aic_dummy_card.dev = dev;

	ret = aic_dummy_parse_cpu(dev);
	if (ret)
		return ret;

	aic_dummy_dai_link.platforms->of_node =
		aic_dummy_dai_link.cpus->of_node;

	ret = snd_soc_register_card(&aic_dummy_card);
	if (ret) {
		dev_err(dev, "Sound card register failed: %d\n", ret);
		of_node_put(aic_dummy_dai_link.cpus->of_node);
		aic_dummy_dai_link.cpus->of_node = NULL;
		return ret;
	}

	dev_info(dev, "aic_dummy sound card registered\n");
	return 0;
}

static int aic_dummy_remove(struct platform_device *pdev)
{
	snd_soc_unregister_card(&aic_dummy_card);
	if (aic_dummy_dai_link.cpus->of_node) {
		of_node_put(aic_dummy_dai_link.cpus->of_node);
		aic_dummy_dai_link.cpus->of_node = NULL;
	}
	return 0;
}

static const struct of_device_id aic_dummy_dt_ids[] = {
	{ .compatible = "artinchip,aic-sai-loopback" },
	{ .compatible = "artinchip,aic-i2s-loopback" },
	{ /* sentinel */ }
};

static struct platform_driver aic_dummy_driver = {
	.driver = {
		.name = "aic-dummy",
		.of_match_table = aic_dummy_dt_ids,
	},
	.probe = aic_dummy_probe,
	.remove = aic_dummy_remove,
};

module_platform_driver(aic_dummy_driver);

MODULE_AUTHOR("yiguan.xu <yiguan.xu@artinchip.com>");
MODULE_DESCRIPTION("I2S/SAI hardware loopback machine driver");
MODULE_LICENSE("GPL");
