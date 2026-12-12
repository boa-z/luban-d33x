// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) 2025-2026 Artinchip Inc.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/gpio/consumer.h>
#include <linux/delay.h>
#include <sound/core.h>
#include <sound/jack.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>
#include "../codecs/es8328.h"

#define MCLK_FREQ_12288 12288000
#define MCLK_FREQ_11289 11289600

/* Per-codec DAPM route template (without prefix) */
static const struct snd_soc_dapm_route codec_route[] = {
	{ "Speaker%d", NULL, "c%d LOUT1" },
	{ "Speaker%d", NULL, "c%d ROUT1" },
	{ "c%d LINPUT1", NULL, "c%d Mic Bias" },
	{ "c%d RINPUT1", NULL, "c%d Mic Bias" },
	{ "c%d LINPUT2", NULL, "c%d Mic Bias" },
	{ "c%d RINPUT2", NULL, "c%d Mic Bias" },
};

struct aic_es8388_priv {
	struct snd_soc_card card;
	int num_links;
	struct snd_soc_dai_link *dai_links;
	struct snd_soc_dai_link_component *codecs;
	struct snd_soc_dai_link_component *cpus;
	struct snd_soc_dai_link_component *platforms;
	struct snd_soc_codec_conf *codec_confs;
	struct snd_soc_dapm_widget *widgets;
	struct snd_soc_dapm_route *routes;
};

static struct gpio_desc *g_shared_gpiod_pa;
static atomic_t pa_refcount = ATOMIC_INIT(0);

static int aic_es8388_spk_event(struct snd_soc_dapm_widget *w,
				struct snd_kcontrol *k, int event)
{
	if (IS_ERR_OR_NULL(g_shared_gpiod_pa))
		return 0;

	if (SND_SOC_DAPM_EVENT_ON(event)) {
		if (atomic_inc_return(&pa_refcount) == 1) {
			msleep(20); /* anti-pop delay before PA enable */
			gpiod_set_value(g_shared_gpiod_pa, 1);
			msleep(100); /* PA stabilization time */
		}
	} else if (SND_SOC_DAPM_EVENT_OFF(event)) {
		if (atomic_dec_return(&pa_refcount) == 0)
			gpiod_set_value(g_shared_gpiod_pa, 0);
	}

	return 0;
}

static int aic_es8388_hw_params(struct snd_pcm_substream *substream,
				struct snd_pcm_hw_params *params)
{
	struct snd_soc_pcm_runtime *rtd = asoc_substream_to_rtd(substream);
	struct snd_soc_dai *codec_dai = asoc_rtd_to_codec(rtd, 0);
	struct snd_soc_dai *cpu_dai = asoc_rtd_to_cpu(rtd, 0);
	unsigned int rate = params_rate(params);
	u32 mclk;
	int ret;

	switch (rate) {
	case 88200:
	case 44100:
	case 22050:
	case 11025:
	case 8018:
		mclk = MCLK_FREQ_11289;
		break;
	case 96000:
	case 48000:
	case 32000:
	case 24000:
	case 16000:
	case 12000:
	case 8000:
	default:
		mclk = MCLK_FREQ_12288;
		break;
	}

	ret = snd_soc_dai_set_sysclk(codec_dai, 0, mclk, 0);
	if (ret) {
		dev_err(codec_dai->dev, "Failed to set sysclk to %u.%03uMHz\n",
			mclk / 1000000, mclk / 1000 % 1000);
		return ret;
	}

	ret = snd_soc_dai_set_sysclk(cpu_dai, 0, mclk, 0);
	if (ret) {
		dev_err(cpu_dai->dev, "Failed to set sysclk to %u.%03uMHz\n",
			mclk / 1000000, mclk / 1000 % 1000);
		return ret;
	}

	return 0;
}

static const struct snd_soc_ops aic_es8388_snd_ops = {
	.hw_params = aic_es8388_hw_params,
};

static int aic_es8388_late_probe(struct snd_soc_card *card)
{
	struct aic_es8388_priv *priv = snd_soc_card_get_drvdata(card);

	return snd_soc_dapm_add_routes(&card->dapm, priv->routes,
				       priv->num_links *
					       ARRAY_SIZE(codec_route));
}

static int aic_es8388_build_routes(struct device *dev,
				   struct aic_es8388_priv *priv)
{
	const int tpl_count = ARRAY_SIZE(codec_route);
	int total = priv->num_links * tpl_count;
	struct snd_soc_dapm_route *routes;
	int i, j, k;

	routes = devm_kcalloc(dev, total, sizeof(*routes), GFP_KERNEL);
	if (!routes)
		return -ENOMEM;

	for (i = 0; i < priv->num_links; i++) {
		for (j = 0; j < tpl_count; j++) {
			k = i * tpl_count + j;
			routes[k].sink = devm_kasprintf(
				dev, GFP_KERNEL, codec_route[j].sink, i, i);
			routes[k].source = devm_kasprintf(
				dev, GFP_KERNEL, codec_route[j].source, i, i);
			if (!routes[k].sink || !routes[k].source)
				return -ENOMEM;
		}
	}

	priv->routes = routes;
	return 0;
}

static int aic_es8388_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct device_node *codec_np, *cpu_np;
	struct aic_es8388_priv *priv;
	int num_links, i, ret;

	/* Determine link count from DT */
	num_links = of_count_phandle_with_args(np, "aic,codec-chip", NULL);
	if (num_links <= 0) {
		dev_err(dev, "No 'aic,codec-chip' phandles found\n");
		return -EINVAL;
	}

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->num_links = num_links;

	/* Allocate arrays */
	priv->dai_links = devm_kcalloc(dev, num_links, sizeof(*priv->dai_links),
				       GFP_KERNEL);
	priv->codecs =
		devm_kcalloc(dev, num_links, sizeof(*priv->codecs), GFP_KERNEL);
	priv->cpus =
		devm_kcalloc(dev, num_links, sizeof(*priv->cpus), GFP_KERNEL);
	priv->platforms = devm_kcalloc(dev, num_links, sizeof(*priv->platforms),
				       GFP_KERNEL);
	priv->codec_confs = devm_kcalloc(
		dev, num_links, sizeof(*priv->codec_confs), GFP_KERNEL);
	priv->widgets = devm_kcalloc(dev, num_links, sizeof(*priv->widgets),
				     GFP_KERNEL);
	if (!priv->dai_links || !priv->codecs || !priv->cpus ||
	    !priv->platforms || !priv->codec_confs || !priv->widgets)
		return -ENOMEM;

	/* PA GPIO: shared between all codec instances */
	g_shared_gpiod_pa = devm_gpiod_get_optional(dev, "pa", GPIOD_OUT_LOW);
	if (IS_ERR(g_shared_gpiod_pa))
		return dev_err_probe(dev, PTR_ERR(g_shared_gpiod_pa),
				     "Failed to get PA gpio\n");

	/* Build per-codec widgets, routes, codec_conf, dai_link */
	for (i = 0; i < num_links; i++) {
		codec_np = of_parse_phandle(np, "aic,codec-chip", i);
		if (!codec_np) {
			dev_err(dev, "Property 'aic,codec-chip[%d]' missing\n",
				i);
			ret = -EINVAL;
			goto err_put_nodes;
		}
		priv->codecs[i].of_node = codec_np;

		cpu_np = of_parse_phandle(np, "aic,i2s-controller", i);
		if (!cpu_np) {
			dev_err(dev,
				"Property 'aic,i2s-controller[%d]' missing\n",
				i);
			ret = -EINVAL;
			goto err_put_nodes;
		}
		priv->cpus[i].of_node = cpu_np;

		/* Speaker widget per codec */
		priv->widgets[i] = (struct snd_soc_dapm_widget)SND_SOC_DAPM_SPK(
			devm_kasprintf(dev, GFP_KERNEL, "Speaker%d", i),
			aic_es8388_spk_event);

		/* Codec conf: name_prefix "c0", "c1", ... */
		priv->codec_confs[i].dlc.of_node = codec_np;
		priv->codec_confs[i].name_prefix =
			devm_kasprintf(dev, GFP_KERNEL, "c%d", i);

		/* DAI link */
		priv->dai_links[i].name =
			devm_kasprintf(dev, GFP_KERNEL, "aic_es8388_%d", i);
		priv->dai_links[i].stream_name =
			devm_kasprintf(dev, GFP_KERNEL, "aic_es8388 PCM %d", i);
		priv->dai_links[i].dai_fmt = SND_SOC_DAI_FORMAT_I2S |
					     SND_SOC_DAIFMT_CBP_CFP |
					     SND_SOC_DAIFMT_NB_NF;
		priv->dai_links[i].ops = &aic_es8388_snd_ops;

		priv->dai_links[i].cpus = &priv->cpus[i];
		priv->dai_links[i].num_cpus = 1;

		priv->codecs[i].dai_name = "es8328-hifi-analog";
		priv->dai_links[i].codecs = &priv->codecs[i];
		priv->dai_links[i].num_codecs = 1;

		priv->platforms[i].of_node = cpu_np;
		priv->dai_links[i].platforms = &priv->platforms[i];
		priv->dai_links[i].num_platforms = 1;
	}

	/* Build prefixed DAPM routes */
	ret = aic_es8388_build_routes(dev, priv);
	if (ret)
		goto err_put_nodes;

	/* Setup card */
	priv->card.name = "aic_es8388";
	priv->card.owner = THIS_MODULE;
	priv->card.dev = dev;
	priv->card.dai_link = priv->dai_links;
	priv->card.num_links = num_links;
	priv->card.codec_conf = priv->codec_confs;
	priv->card.num_configs = num_links;
	priv->card.dapm_widgets = priv->widgets;
	priv->card.num_dapm_widgets = num_links;
	priv->card.late_probe = aic_es8388_late_probe;

	snd_soc_card_set_drvdata(&priv->card, priv);

	ret = snd_soc_register_card(&priv->card);
	if (ret) {
		dev_err(dev, "Sound card register failed %d\n", ret);
		goto err_put_nodes;
	}

	dev_info(dev, "Registered %d dai_link(s)\n", num_links);
	return 0;

err_put_nodes:
	for (i = 0; i < num_links; i++) {
		if (priv->codecs[i].of_node) {
			of_node_put(priv->codecs[i].of_node);
			priv->codecs[i].of_node = NULL;
		}
		if (priv->cpus[i].of_node) {
			of_node_put(priv->cpus[i].of_node);
			priv->cpus[i].of_node = NULL;
		}
	}
	return ret;
}

static int aic_es8388_remove(struct platform_device *pdev)
{
	struct aic_es8388_priv *priv = platform_get_drvdata(pdev);
	int i;

	snd_soc_unregister_card(&priv->card);

	for (i = 0; i < priv->num_links; i++) {
		if (priv->codecs[i].of_node) {
			of_node_put(priv->codecs[i].of_node);
			priv->codecs[i].of_node = NULL;
		}
		if (priv->cpus[i].of_node) {
			of_node_put(priv->cpus[i].of_node);
			priv->cpus[i].of_node = NULL;
		}
	}

	return 0;
}

static const struct of_device_id aic_es8388_dt_ids[] = {
	{
		.compatible = "artinchip,aic-es8388",
	},
	{ /* sentinel */ }
};

static struct platform_driver aic_es8388_driver = {
	.driver = {
		.name = "aic_es8388-audio",
		.of_match_table = aic_es8388_dt_ids,
	},
	.probe = aic_es8388_probe,
	.remove = aic_es8388_remove,
};

module_platform_driver(aic_es8388_driver);

MODULE_AUTHOR("hjh <jiehua.huang@artinchip.com>");
MODULE_DESCRIPTION("ALSA SoC driver for aic");
MODULE_LICENSE("GPL");
