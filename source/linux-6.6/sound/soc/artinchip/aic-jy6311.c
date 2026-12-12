// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (c) 2025-2026 ArtInChip Inc.
 *
 * Machine driver for boards using the Amplore JY6311 codec.
 *
 * The codec is I2C controlled and exposes one DAI per chip carrying both
 * playback and capture, so a chip maps to exactly one DAI link. Several
 * chips can be stacked on one card; each one is identified by the
 * "codec-id" property of its own DT node and must use a unique value.
 */

#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/gpio/consumer.h>
#include <linux/delay.h>
#include <sound/core.h>
#include <sound/jack.h>
#include <sound/pcm.h>
#include <sound/pcm_params.h>
#include <sound/soc.h>

#define MCLK_FREQ_12288000	12288000
#define MCLK_FREQ_11289600	11289600

/*
 * The codec driver already prefixes every widget and control it registers
 * with "C<codec-id>" (see the CREAT_DAPM_CONTROL() macros in jy6311.c), so
 * this driver must not set codec_conf.name_prefix: the names would end up
 * prefixed twice. Hence the codec side of the routes below carries the
 * codec-id and the card side carries the link index.
 *
 * Keep this in sync with JY6311_CHIP_NUMS_MAX in the codec header: codec-id
 * indexes the codec's per-instance DAI and component arrays directly, so a
 * value past the end reads off them.
 */
#define JY6311_MAX_CODEC_ID	3

struct jy6311_route_tpl {
	const char *sink;
	bool sink_is_codec;	/* true: substitute codec-id, false: link index */
	const char *source;
	bool source_is_codec;
};

static const struct jy6311_route_tpl jy6311_codec_route[] = {
	/* Lineout is differential and normally feeds the speaker PA */
	{ "Speaker%d", false, "C%d LOUTP", true },
	{ "Speaker%d", false, "C%d LOUTN", true },
	/* Headphone output is single ended */
	{ "Headphone%d", false, "C%d HPOUTP", true },
	{ "Headphone%d", false, "C%d HPOUTN", true },
	/* On board microphone; MICBIAS is handled inside the codec */
	{ "C%d MIC1P", true, "MIC%d", false },
	{ "C%d MIC1N", true, "MIC%d", false },
};

struct aic_jy6311_priv {
	struct snd_soc_card card;
	int num_links;
	unsigned int *codec_ids;	/* codec-id of the codec on each link */
	struct snd_soc_dai_link *dai_links;
	struct snd_soc_dai_link_component *codecs;
	struct snd_soc_dai_link_component *cpus;
	struct snd_soc_dai_link_component *platforms;
	struct snd_soc_dapm_widget *widgets;
	struct snd_soc_dapm_route *routes;
	struct snd_soc_dapm_route *active_routes;
	int num_routes;
	unsigned int *current_fmts;	/* per-link DAI format, with fixed bits */
	struct snd_kcontrol_new *fmt_ctls;
	struct gpio_desc *pa_gpio;
	atomic_t pa_refcount;
};

static int aic_jy6311_spk_event(struct snd_soc_dapm_widget *w,
				struct snd_kcontrol *k, int event)
{
	struct snd_soc_card *card = w->dapm->card;
	struct aic_jy6311_priv *priv;

	if (!card)
		return 0;

	priv = snd_soc_card_get_drvdata(card);
	if (!priv || !priv->pa_gpio)
		return 0;

	if (SND_SOC_DAPM_EVENT_ON(event)) {
		if (atomic_inc_return(&priv->pa_refcount) == 1) {
			msleep(20); /* anti-pop delay before PA enable */
			gpiod_set_value(priv->pa_gpio, 1);
			msleep(100); /* PA stabilization time */
		}
	} else if (SND_SOC_DAPM_EVENT_OFF(event)) {
		if (atomic_dec_return(&priv->pa_refcount) == 0)
			gpiod_set_value(priv->pa_gpio, 0);
	}

	return 0;
}

/*
 * Apply the link format to both ends of the DAI link.
 *
 * The ArtInChip CPU DAI drivers invert the ASoC clock provider convention:
 * aic_sai_set_fmt()/aic_i2s_set_fmt() map SND_SOC_DAIFMT_CBC_CFC to "CPU is
 * master", while the codec drivers follow the generic convention where the
 * value describes the device it is passed to.
 *
 * The core flips the value for the CPU end (snd_soc_runtime_set_dai_fmt()),
 * so with a link format of CBC_CFC the SAI would be asked for CBP_CFP and
 * both ends would end up driving BCLK/LRCK at the same time -- which is
 * audible as completely garbled audio, not just as a pitch error.
 *
 * Handing the unflipped format to both DAIs restores the complementary
 * roles: CBC_CFC makes the JY6311 a consumer and the SAI a provider.
 */
static int aic_jy6311_apply_fmt(struct snd_soc_dai *codec_dai,
				struct snd_soc_dai *cpu_dai, unsigned int fmt)
{
	int ret;

	ret = snd_soc_dai_set_fmt(codec_dai, fmt);
	if (ret) {
		dev_err(codec_dai->dev, "Failed to set codec dai format\n");
		return ret;
	}

	ret = snd_soc_dai_set_fmt(cpu_dai, fmt);
	if (ret) {
		dev_err(cpu_dai->dev, "Failed to set cpu dai format\n");
		return ret;
	}

	return 0;
}

static int aic_jy6311_hw_params(struct snd_pcm_substream *substream,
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
		mclk = MCLK_FREQ_11289600;
		break;
	case 96000:
	case 48000:
	case 32000:
	case 24000:
	case 16000:
	case 12000:
	case 8000:
		mclk = MCLK_FREQ_12288000;
		break;
	default:
		dev_err(rtd->dev, "Unsupported sample rate: %u\n", rate);
		return -EINVAL;
	}

	/*
	 * Re-apply the link format on every stream.
	 *
	 * Besides making the codec and the SAI take complementary clock roles
	 * again (see aic_jy6311_apply_fmt()), this is also what arms the codec:
	 * jy6311_set_dai_fmt() calls jy6311_i2s_cfg(), which ends with
	 * __JY6311_I2S_Global_En(). The codec's own hw_params() leaves that
	 * call commented out while shutdown() disables the block once the last
	 * stream stops, and the ASoC core applies dai_fmt only when the card is
	 * instantiated -- so without this every stream after the first one
	 * would come out silent.
	 */
	ret = aic_jy6311_apply_fmt(codec_dai, cpu_dai, rtd->dai_link->dai_fmt);
	if (ret)
		return ret;

	ret = snd_soc_dai_set_sysclk(cpu_dai, 0, mclk, 0);
	if (ret) {
		dev_err(cpu_dai->dev, "Failed to set sysclk to %u.%03uMHz\n",
			mclk / 1000000, mclk / 1000 % 1000);
		return ret;
	}

	/*
	 * The codec only latches the frequency here; its PLL is programmed
	 * later from jy6311_hw_params(). Both MCLK families are present in
	 * the codec PLL table.
	 */
	ret = snd_soc_dai_set_sysclk(codec_dai, 0, mclk, 0);
	if (ret) {
		dev_err(codec_dai->dev, "Failed to set sysclk to %u.%03uMHz\n",
			mclk / 1000000, mclk / 1000 % 1000);
		return ret;
	}

	/*
	 * Mandatory. The codec picks the I2S word length from slot_width and
	 * computes its LRCK period as "slots * slot_width", rejecting a zero
	 * slot width outright. The CPU DAI computes LRCK_PERIOD as
	 * "channels * physical width", so mirror that expression here or the
	 * two sides disagree on the frame length.
	 */
	ret = snd_soc_dai_set_tdm_slot(codec_dai, 0, 0,
				       params_channels(params),
				       params_physical_width(params));
	if (ret) {
		dev_err(codec_dai->dev, "Failed to set tdm slot\n");
		return ret;
	}

	return 0;
}

static const struct snd_soc_ops aic_jy6311_snd_ops = {
	.hw_params = aic_jy6311_hw_params,
};

/*
 * DAI format strings exposed by the "DAI Format <n>" mixer controls.
 * SND_SOC_DAI_FORMAT_RIGHT_J is deliberately absent: the codec rejects it
 * with -EINVAL in jy6311_set_dai_fmt().
 */
static const char *const dai_format_texts[] = {
	"I2S", "Left_J", "DSP_A", "DSP_B",
};

static const unsigned int dai_format_values[] = {
	SND_SOC_DAI_FORMAT_I2S,	    SND_SOC_DAI_FORMAT_LEFT_J,
	SND_SOC_DAI_FORMAT_DSP_A,   SND_SOC_DAI_FORMAT_DSP_B,
};

static int dai_format_get(struct snd_kcontrol *kcontrol,
			  struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_card *card = snd_kcontrol_chip(kcontrol);
	struct aic_jy6311_priv *priv = snd_soc_card_get_drvdata(card);
	unsigned int link_idx = kcontrol->id.index;
	unsigned int fmt;
	int i;

	ucontrol->value.enumerated.item[0] = 0;

	if (link_idx >= (unsigned int)priv->num_links)
		return 0;

	fmt = priv->current_fmts[link_idx] & SND_SOC_DAIFMT_FORMAT_MASK;
	for (i = 0; i < ARRAY_SIZE(dai_format_values); i++) {
		if (dai_format_values[i] == fmt) {
			ucontrol->value.enumerated.item[0] = i;
			break;
		}
	}

	return 0;
}

static int dai_format_put(struct snd_kcontrol *kcontrol,
			  struct snd_ctl_elem_value *ucontrol)
{
	struct snd_soc_card *card = snd_kcontrol_chip(kcontrol);
	struct aic_jy6311_priv *priv = snd_soc_card_get_drvdata(card);
	unsigned int link_idx = kcontrol->id.index;
	unsigned int idx = ucontrol->value.enumerated.item[0];
	unsigned int fmt;
	struct snd_soc_pcm_runtime *rtd;

	if (link_idx >= (unsigned int)priv->num_links ||
	    idx >= ARRAY_SIZE(dai_format_values))
		return -EINVAL;

	/* Keep the clock provider and polarity bits untouched */
	fmt = priv->current_fmts[link_idx] & ~SND_SOC_DAIFMT_FORMAT_MASK;

	priv->current_fmts[link_idx] = dai_format_values[idx] | fmt;
	priv->dai_links[link_idx].dai_fmt = priv->current_fmts[link_idx];

	/* Card not instantiated yet: the value takes effect at next probe */
	rtd = snd_soc_get_pcm_runtime(card, &priv->dai_links[link_idx]);
	if (!rtd)
		return 0;

	/* Not snd_soc_runtime_set_dai_fmt(): see aic_jy6311_apply_fmt() */
	return aic_jy6311_apply_fmt(asoc_rtd_to_codec(rtd, 0),
				    asoc_rtd_to_cpu(rtd, 0),
				    priv->current_fmts[link_idx]);
}

static SOC_ENUM_SINGLE_EXT_DECL(dai_format_enum, dai_format_texts);

static bool aic_jy6311_has_widget(struct snd_soc_card *card, const char *name)
{
	struct snd_soc_dapm_widget *w;

	for_each_card_widgets(card, w)
		if (!strncmp(w->name, name, strlen(name) + 1))
			return true;

	return false;
}

static int aic_jy6311_late_probe(struct snd_soc_card *card)
{
	struct aic_jy6311_priv *priv = snd_soc_card_get_drvdata(card);
	int i, n = 0;

	/*
	 * All components are probed by now, so their widgets are visible in
	 * card->widgets. Skip routes whose endpoints are missing rather than
	 * letting snd_soc_dapm_add_routes() fail the whole card: a codec
	 * driver that renames its widgets should cost a DAPM path and a
	 * warning, not the sound card.
	 */
	for (i = 0; i < priv->num_routes; i++) {
		if (!aic_jy6311_has_widget(card, priv->routes[i].sink) ||
		    !aic_jy6311_has_widget(card, priv->routes[i].source)) {
			dev_warn(card->dev, "route %s -> %s skipped, widget missing\n",
				 priv->routes[i].source, priv->routes[i].sink);
			continue;
		}
		priv->active_routes[n++] = priv->routes[i];
	}

	/* Anything failing here is a real error, let the card probe fail */
	return snd_soc_dapm_add_routes(&card->dapm, priv->active_routes, n);
}

static int aic_jy6311_build_routes(struct device *dev,
				   struct aic_jy6311_priv *priv)
{
	const int tpl_count = ARRAY_SIZE(jy6311_codec_route);
	int total = priv->num_links * tpl_count;
	struct snd_soc_dapm_route *routes;
	const struct jy6311_route_tpl *tpl;
	int i, j, k;

	routes = devm_kcalloc(dev, total, sizeof(*routes), GFP_KERNEL);
	if (!routes)
		return -ENOMEM;

	for (i = 0; i < priv->num_links; i++) {
		for (j = 0; j < tpl_count; j++) {
			tpl = &jy6311_codec_route[j];
			k = i * tpl_count + j;
			routes[k].sink = devm_kasprintf(
				dev, GFP_KERNEL, tpl->sink,
				tpl->sink_is_codec ? priv->codec_ids[i] : i);
			routes[k].source = devm_kasprintf(
				dev, GFP_KERNEL, tpl->source,
				tpl->source_is_codec ? priv->codec_ids[i] : i);
			if (!routes[k].sink || !routes[k].source)
				return -ENOMEM;
		}
	}

	priv->routes = routes;
	priv->num_routes = total;

	return 0;
}

/*
 * The codec only offers codec-master (chip 0 only) or codec-slave, so read
 * the standard clock provider properties and fall back to codec-master,
 * which is what the other ArtInChip machine drivers use. Returns the clock
 * provider plus polarity bits, and consumes the parsed phandles.
 */
static unsigned int aic_jy6311_link_fmt(struct device_node *codec_np,
					struct device_node *cpu_np,
					struct device_node *bitclk_np,
					struct device_node *frame_np)
{
	if (bitclk_np && frame_np && bitclk_np == frame_np) {
		if (bitclk_np == codec_np)
			return SND_SOC_DAIFMT_CBP_CFP | SND_SOC_DAIFMT_NB_NF;
		if (bitclk_np == cpu_np)
			return SND_SOC_DAIFMT_CBC_CFC | SND_SOC_DAIFMT_NB_NF;
	}

	/*
	 * Absent or ambiguous: default to the CPU driving BCLK/LRCK. This is
	 * the configuration the ES8388 cards on this platform use, and it does
	 * not depend on the codec deriving its own clocks from MCLK.
	 */
	return SND_SOC_DAIFMT_CBC_CFC | SND_SOC_DAIFMT_NB_NF;
}

static int aic_jy6311_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct device_node *bitclk_np = NULL, *frame_np = NULL;
	struct device_node *codec_np, *cpu_np;
	struct aic_jy6311_priv *priv;
	u32 codec_id, used_codec_ids = 0;
	int num_links, i, j, ret;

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
	priv->widgets = devm_kcalloc(dev, num_links, sizeof(*priv->widgets),
				     GFP_KERNEL);
	priv->codec_ids = devm_kcalloc(dev, num_links, sizeof(*priv->codec_ids),
				       GFP_KERNEL);
	priv->current_fmts = devm_kcalloc(dev, num_links,
					  sizeof(*priv->current_fmts), GFP_KERNEL);
	priv->fmt_ctls = devm_kcalloc(dev, num_links, sizeof(*priv->fmt_ctls),
				      GFP_KERNEL);
	if (!priv->dai_links || !priv->codecs || !priv->cpus ||
	    !priv->platforms || !priv->widgets || !priv->codec_ids ||
	    !priv->current_fmts || !priv->fmt_ctls)
		return -ENOMEM;

	snd_soc_daifmt_parse_clock_provider_raw(np, NULL, &bitclk_np,
						&frame_np);

	/* PA GPIO: shared between all codec instances of this card */
	priv->pa_gpio = devm_gpiod_get_optional(dev, "pa", GPIOD_OUT_LOW);
	if (IS_ERR(priv->pa_gpio)) {
		ret = dev_err_probe(dev, PTR_ERR(priv->pa_gpio),
				    "Failed to get PA gpio\n");
		goto err_put_fmt_nodes;
	}
	atomic_set(&priv->pa_refcount, 0);

	/* Build per-codec widgets, routes, dai_link */
	for (i = 0; i < num_links; i++) {
		codec_np = of_parse_phandle(np, "aic,codec-chip", i);
		if (!codec_np) {
			dev_err(dev, "Property 'aic,codec-chip[%d]' missing\n",
				i);
			ret = -EINVAL;
			goto err_put_nodes;
		}

		/* One link per codec, a codec must not be claimed twice */
		for (j = 0; j < i; j++) {
			if (priv->codecs[j].of_node != codec_np)
				continue;
			dev_err(dev, "'aic,codec-chip[%d]' is a duplicate\n", i);
			of_node_put(codec_np);
			ret = -EINVAL;
			goto err_put_nodes;
		}

		priv->codecs[i].of_node = codec_np;

		/*
		 * The codec driver indexes its component and DAI template
		 * arrays with "codec-id" and names the DAI
		 * "jy6311-codec<codec-id>", so the value has to be unique per
		 * chip on the card and stay below JY6311_CHIP_NUMS_MAX in the
		 * codec header.
		 */
		ret = of_property_read_u32(codec_np, "codec-id", &codec_id);
		if (ret) {
			dev_err(dev, "'aic,codec-chip[%d]' has no 'codec-id'\n",
				i);
			ret = -EINVAL;
			goto err_put_nodes;
		}
		if (codec_id > JY6311_MAX_CODEC_ID) {
			dev_err(dev, "'codec-id' %u out of range (max %d)\n",
				codec_id, JY6311_MAX_CODEC_ID);
			ret = -EINVAL;
			goto err_put_nodes;
		}
		if (used_codec_ids & BIT(codec_id)) {
			dev_err(dev, "'codec-id' %u used by more than one codec\n",
				codec_id);
			ret = -EINVAL;
			goto err_put_nodes;
		}
		used_codec_ids |= BIT(codec_id);
		priv->codec_ids[i] = codec_id;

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
			aic_jy6311_spk_event);
		if (!priv->widgets[i].name) {
			ret = -ENOMEM;
			goto err_put_nodes;
		}

		/* DAI link */
		priv->dai_links[i].name =
			devm_kasprintf(dev, GFP_KERNEL, "aic_jy6311_%d", i);
		priv->dai_links[i].stream_name =
			devm_kasprintf(dev, GFP_KERNEL, "aic_jy6311 PCM %d", i);
		if (!priv->dai_links[i].name || !priv->dai_links[i].stream_name) {
			ret = -ENOMEM;
			goto err_put_nodes;
		}

		priv->current_fmts[i] = SND_SOC_DAI_FORMAT_I2S |
					aic_jy6311_link_fmt(codec_np, cpu_np,
							    bitclk_np, frame_np);
		priv->dai_links[i].dai_fmt = priv->current_fmts[i];
		priv->dai_links[i].ops = &aic_jy6311_snd_ops;

		priv->dai_links[i].cpus = &priv->cpus[i];
		priv->dai_links[i].num_cpus = 1;

		priv->codecs[i].dai_name =
			devm_kasprintf(dev, GFP_KERNEL, "jy6311-codec%u",
				       codec_id);
		if (!priv->codecs[i].dai_name) {
			ret = -ENOMEM;
			goto err_put_nodes;
		}
		priv->dai_links[i].codecs = &priv->codecs[i];
		priv->dai_links[i].num_codecs = 1;

		priv->platforms[i].of_node = cpu_np;
		priv->dai_links[i].platforms = &priv->platforms[i];
		priv->dai_links[i].num_platforms = 1;
	}

	of_node_put(bitclk_np);
	of_node_put(frame_np);
	bitclk_np = frame_np = NULL;

	/* Build prefixed DAPM routes */
	ret = aic_jy6311_build_routes(dev, priv);
	if (ret)
		goto err_put_nodes;

	priv->active_routes = devm_kcalloc(dev, priv->num_routes,
					   sizeof(*priv->active_routes),
					   GFP_KERNEL);
	if (!priv->active_routes) {
		ret = -ENOMEM;
		goto err_put_nodes;
	}

	/* One "DAI Format <n>" control per DAI link */
	for (i = 0; i < num_links; i++) {
		priv->fmt_ctls[i] = (struct snd_kcontrol_new)SOC_ENUM_EXT(
			"DAI Format", dai_format_enum, dai_format_get,
			dai_format_put);
		priv->fmt_ctls[i].name = devm_kasprintf(dev, GFP_KERNEL,
							"DAI Format %d", i);
		if (!priv->fmt_ctls[i].name) {
			ret = -ENOMEM;
			goto err_put_nodes;
		}
		/* Recovered by the handlers without parsing the name */
		priv->fmt_ctls[i].index = i;
	}

	/* Setup card. No codec_conf: the codec prefixes its own widgets */
	priv->card.name = "aic_jy6311";
	priv->card.owner = THIS_MODULE;
	priv->card.dev = dev;
	priv->card.dai_link = priv->dai_links;
	priv->card.num_links = num_links;
	priv->card.dapm_widgets = priv->widgets;
	priv->card.num_dapm_widgets = num_links;
	priv->card.controls = priv->fmt_ctls;
	priv->card.num_controls = num_links;
	priv->card.late_probe = aic_jy6311_late_probe;

	snd_soc_card_set_drvdata(&priv->card, priv);
	platform_set_drvdata(pdev, priv);

	ret = snd_soc_register_card(&priv->card);
	if (ret) {
		dev_err_probe(dev, ret, "Sound card register failed\n");
		goto err_put_nodes;
	}

	dev_info(dev, "Registered %d dai_link(s)\n", num_links);
	return 0;

err_put_nodes:
	of_node_put(bitclk_np);
	of_node_put(frame_np);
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

err_put_fmt_nodes:
	of_node_put(bitclk_np);
	of_node_put(frame_np);

	return ret;
}

static int aic_jy6311_remove(struct platform_device *pdev)
{
	struct aic_jy6311_priv *priv = platform_get_drvdata(pdev);
	int i;

	snd_soc_unregister_card(&priv->card);

	/* Leave the PA off and the refcount clean for the next probe */
	if (priv->pa_gpio) {
		gpiod_set_value(priv->pa_gpio, 0);
		atomic_set(&priv->pa_refcount, 0);
	}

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

static const struct of_device_id aic_jy6311_dt_ids[] = {
	{
		.compatible = "artinchip,aic-jy6311",
	},
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, aic_jy6311_dt_ids);

static struct platform_driver aic_jy6311_driver = {
	.driver = {
		.name = "aic_jy6311-audio",
		.of_match_table = aic_jy6311_dt_ids,
	},
	.probe = aic_jy6311_probe,
	.remove = aic_jy6311_remove,
};

module_platform_driver(aic_jy6311_driver);

MODULE_AUTHOR("ArtInChip");
MODULE_DESCRIPTION("ALSA SoC machine driver for ArtInChip boards using JY6311");
MODULE_LICENSE("GPL");
