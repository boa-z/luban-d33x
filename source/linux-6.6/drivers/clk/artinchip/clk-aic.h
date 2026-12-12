// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2023-2025, ArtInChip Technology Co., Ltd
 */
#ifndef __MACH_AIC_CLK_H
#define __MACH_AIC_CLK_H

#include <linux/spinlock.h>
#include <linux/clk-provider.h>

#define CLK_NULL_REG		(0xFFFF)

/* Define types of pll */
enum aic_pll_type {
	AIC_PLL_INT,	/* integer pll */
	AIC_PLL_FRA,	/* fractional pll */
	AIC_PLL_SDM,    /* spread spectrum pll */
};

struct pll_clk_cfg {
	u32 id;
	enum aic_pll_type type;
	const char *name;
	const char * const *parent_names;
	int num_parents;
	u32 offset_gen;
	u32 offset_fra;
	u32 offset_sdm;
	unsigned long min_rate;
	unsigned long max_rate;
	unsigned long flags;
	struct clk_hw *(*func)(void __iomem *base,
			       const struct pll_clk_cfg *cfg);
};

struct pll_vco {
	unsigned long vco_min;
	unsigned long vco_max;
	const char *name;
};

enum aic_fixed_parent_type {
	AIC_FPCLK_NORMAL,
	AIC_FPCLK_FIXED_FACTOR,
};

/*
 * table_gates is designed for compatible with multiple gates.
 * For example, some modules have three gate bits, some have two,
 * and others have only one gate bit.
 * When you define an gate array of module, you must define it in
 * the order of enable sequence of the gates!
 */
struct fixed_parent_clk_cfg {
	u32 id;
	u16 type;
	unsigned int fact_mult;
	unsigned int fact_div;
	const char *name;
	const char * const *parent_names;
	int num_parents;
	u32 offset_reg;
	u8 div_bit;
	u8 div_width;
	s8 *table_gates;
	u8 num_gates;
	unsigned long flags;
	struct clk_hw *(*func)(void __iomem *base,
			       const struct fixed_parent_clk_cfg *cfg);
};

/*
 * This structure is designed for compatible with multiple parent clock.
 * For example, CPU has three parent clocks: CLK_24M, PLL_INT0, PLL_INT1,
 * with corresponding frequency division coefficients of 1, (DIV + 1), 2, respectively.
 * If shift < 0, wd.div represents the frequency division.
 * If shift >= 0, wd.width represents the width of frequency division in register.
 */
struct multi_parent_div {
	s16 shift;
	union {
		u16 width;
		u16 div;
	} wd;
};

/*
 * table_gates is designed for compatible with multiple gates.
 * For example, some modules have three gate bits, some have two,
 * and others have only one gate bit.
 * When you define an gate array of module, you must define it in
 * the order of enable sequence of the gates!
 */
struct multi_parent_clk_cfg {
	u32 id;
	const char *name;
	const char * const *parent_names;
	int num_parents;
	u32 offset_reg;
	s8 *table_gates;
	u8 num_gates;
	u8 mux_bit;
	u8 mux_width;
	struct multi_parent_div *table_div;
	u8 num_div;
	unsigned long flags;
	struct clk_hw *(*func)(void __iomem *base,
			       const struct multi_parent_clk_cfg *cfg);
};

/*
 * Second-level mux entry: one value of the main mux field is further
 * split by another register field, e.g. cpu_src SEL=1 selects dpll0 or
 * pll_int0 through DBG_CPU.CPU_CLK_SRC_SEL.
 */
struct mux2_sel {
	u8 sel;		/* value of the main mux field */
	s8 sub;		/* value of the second-level field, < 0 to skip */
};

struct auth_clk_cfg {
	u32 id;
	const char *name;
	const char * const *parent_names;
	int num_parents;
	u32 offset_reg;
	u32 offset_wr_auth_reg;
	u32 key_code;
	u8 key_bit;
	u8 key_width;
	u8 wr_auth_bit;
	s8 *table_gates;
	u8 num_gates;
	s8 mux_bit;
	u8 mux_width;
	struct multi_parent_div *table_div;
	u8 num_div;
	/* Second-level mux, NULL when the main mux field is the parent index */
	u32 offset_sub_reg;
	s8 sub_mux_bit;
	const struct mux2_sel *mux2;
	u8 num_mux2;
	unsigned long flags;
	struct clk_hw *(*func)(void __iomem *base,
			       const struct auth_clk_cfg *cfg);
};

struct disp_clk_cfg {
	u32 id;
	const char *name;
	const char * const *parent_names;
	int num_parents;
	u32 offset_reg;
	u8 divn_bit;
	u8 divn_width;
	u8 divm_bit;
	u8 divm_width;
	u8 divl_bit;
	u8 divl_width;
	s8 pix_divsel_bit;
	u8 pix_divsel_width;
	unsigned long flags;
	struct clk_hw *(*func)(void __iomem *base,
				   const struct disp_clk_cfg *cfg);
};

struct dpll_clk_cfg {
	u32 id;
	const char *name;
	const char * const *parent_names;
	u32 offset_cfg0;
	unsigned long flags;
	struct clk_hw *(*func)(void __iomem *base, const struct dpll_clk_cfg *cfg);

};


/**
 * aic_clk_hw_fixed - register a fixed rate clock to artchip clock framework
 * @name: name of this clock
 * @rate: rate of this clock
 */
static inline struct clk_hw *aic_clk_hw_fixed(const char *name, int rate)
{
	return clk_hw_register_fixed_rate(NULL, name, NULL, 0, rate);
}

static inline struct clk_hw *aic_clk_hw_fixed_factor(const char *name,
						     const char *parent_name,
						     unsigned int mult,
						     unsigned int div)
{
	return clk_hw_register_fixed_factor(NULL, name, parent_name, 0, mult,
					    div);
}


/**
 * aic_clk_hw_pll - register a pll to artinchip clock framework
 * @base: register base address
 * @cfg: clock's configuration parameters
 */
struct clk_hw *aic_clk_hw_pll(void __iomem *base,
			      const struct pll_clk_cfg *cfg);

/**
 * aic_clk_hw_fixed_parent - register a fixed parent module's clock to
 *                      artinchip clock framework
 * @base: register base address
 * @cfg: clock's configuration parameters
 */
struct clk_hw *aic_clk_hw_fixed_parent(void __iomem *base,
				       const struct fixed_parent_clk_cfg *cfg);

/**
 * aic_clk_hw_multi_parent - register a multi-parent module's clock to
 *                      artinchip clock framework
 * @base: register base address
 * @cfg: clock's configuration parameters
 */
struct clk_hw *aic_clk_hw_multi_parent(void __iomem *base,
				       const struct multi_parent_clk_cfg *cfg);

/**
 * aic_clk_hw_auth - register a clock which should authorize to
 *                      artinchip clock framework
 * @base: register base address
 * @cfg: clock's configuration parameters
 */
struct clk_hw *aic_clk_hw_auth(void __iomem *base,
			       const struct auth_clk_cfg *cfg);

/**
 * aic_clk_hw_disp - register a display module's clock to
 *                      artinchip clock framework
 * @base: register base address
 * @cfg: clock's configuration parameters
 */
struct clk_hw *aic_clk_hw_disp(void __iomem *base,
				const struct disp_clk_cfg *cfg);

struct clk_hw *aic_clk_hw_dpll(void __iomem *base,
				const struct dpll_clk_cfg *cfg);

struct clk_hw *__aic_clk_sp_out_hw_composite(const char *name,
					const char * const *parent_names,
					int num_parents, void __iomem *reg,
					u32 composite_flags,
					unsigned long flags);
/* For PLL clock */
#define PLL(_id, _type, _name, _parent, _gen, _fra, _sdm, _flag)	\
{						\
	.id           =	_id,			\
	.type	      =	_type,			\
	.name	      =	_name,			\
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_gen   =	_gen,			\
	.offset_fra   =	_fra,			\
	.offset_sdm   =	_sdm,			\
	.flags	      =	_flag,			\
	.func	      =	aic_clk_hw_pll,		\
}

#define PLL_INT(_id, _name, _parent, _gen, _flag)			\
		PLL(_id, AIC_PLL_INT, _name, _parent, _gen, 0, 0, _flag)
#define PLL_FRA(_id, _name, _parent, _gen, _fra, _sdm, _flag)		\
		PLL(_id, AIC_PLL_FRA, _name, _parent, _gen, _fra, _sdm, _flag)
#define PLL_SDM(_id, _name, _parent, _gen, _fra, _sdm, _flag)		\
		PLL(_id, AIC_PLL_SDM, _name, _parent, _gen, _fra, _sdm, _flag)

#define PLL_SDM_VIDEO(_id, _name, _parent, _gen, _fra, _sdm, _flag,	\
		_min_rate, _max_rate)					\
{						\
	.id	      =	_id,			\
	.type	      =	AIC_PLL_SDM,		\
	.name	      =	_name,			\
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_gen   =	_gen,			\
	.offset_fra   =	_fra,			\
	.offset_sdm   =	_sdm,			\
	.flags	      =	_flag,			\
	.min_rate     =	_min_rate,		\
	.max_rate     =	_max_rate,		\
	.func	      =	aic_clk_hw_pll,		\
}

/* For clocks fixed parent */
#define FPCLK(_id, _name, _parent, _reg, _table_gates, _div, _width)	\
{						\
	.id	      =	_id,			\
	.type	      =	AIC_FPCLK_NORMAL,	\
	.fact_mult    =	0,			\
	.fact_div     =	0,			\
	.name	      =	_name,			\
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.div_bit      =	_div,			\
	.div_width    =	_width,			\
	.func	      =	aic_clk_hw_fixed_parent, \
	.flags		  = 0,\
}

#define FPCLK_FLAGS(_id, _name, _parent, _reg, _table_gates, _div, _width, _flags)	\
{						\
	.id	      =	_id,			\
	.type	      =	AIC_FPCLK_NORMAL,	\
	.fact_mult    =	0,			\
	.fact_div     =	0,			\
	.name	      =	_name,			\
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.div_bit      =	_div,			\
	.div_width    =	_width,			\
	.func	      =	aic_clk_hw_fixed_parent, \
	.flags		  = _flags,\
}

#define FPCLK_IGNORE_UNUSED(_id, _name, _parent, _reg, _table_gates, _div, _width)	\
{						\
	.id	      =	_id,			\
	.type	      =	AIC_FPCLK_NORMAL,	\
	.fact_mult    =	0,			\
	.fact_div     =	0,			\
	.name	      =	_name,			\
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.div_bit      =	_div,			\
	.div_width    =	_width,			\
	.func	      =	aic_clk_hw_fixed_parent, \
	.flags		  = CLK_IGNORE_UNUSED,\
}

/* For clocks fixed parent, fixed factor */
#define FPCLK_FIXED_FACTOR(_id, _name, _parent, _reg, _table_gates, _mult, _div)\
{						\
	.id	      =	_id,			\
	.type	      =	AIC_FPCLK_FIXED_FACTOR,	\
	.fact_mult    =	_mult,			\
	.fact_div     =	_div,			\
	.name	      =	_name,			\
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.func	      = aic_clk_hw_fixed_parent, \
}

/* For clocks that has multi-parent source */
#define MPCLK(_id, _name, _parent, _reg, _table_gates, _mux, _muxw, _table_div)\
{						\
	.id	      =	_id,			\
	.name	      =	_name,			\
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.mux_bit      =	_mux,			\
	.mux_width    =	_muxw,	        \
	.table_div    = _table_div,		\
	.num_div      = ARRAY_SIZE(_table_div),	 \
	.flags		  = 0,				\
	.func	      =	aic_clk_hw_multi_parent, \
}

#define MPCLK_FLAGS(_id, _name, _parent, _reg, _table_gates, _mux, _muxw, _table_div, _flags)\
{						\
	.id	      =	_id,			\
	.name	      =	_name,			\
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.mux_bit      =	_mux,			\
	.mux_width    =	_muxw,	        \
	.table_div    = _table_div,		\
	.num_div      = ARRAY_SIZE(_table_div),	 \
	.flags		  = _flags,				\
	.func	      =	aic_clk_hw_multi_parent, \
}

/* For auth clocks */
#define AUTHCLK(_id, _name, _parent, _reg, _wr_auth_reg, _key_code, _key, _keyw, _wr_auth_bit,\
				_table_gates, _mux, _muxw, _table_div)\
{						\
	.id	      =	_id,			\
	.name         =	_name,	                \
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.offset_wr_auth_reg = _wr_auth_reg,\
	.key_code	  = _key_code,		\
	.key_bit      = _key,			\
	.key_width    = _keyw,			\
	.wr_auth_bit  = _wr_auth_bit,	\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.mux_bit      =	_mux,			\
	.mux_width    =	_muxw,			\
	.table_div    = _table_div,		\
	.num_div      = ARRAY_SIZE(_table_div),	 \
	.flags	      =	0,			\
	.func         =	aic_clk_hw_auth,		\
}

#define AUTHCLK_FLAGS(_id, _name, _parent, _reg, _wr_auth_reg, _key_code, _key, _keyw, _wr_auth_bit,\
				_table_gates, _mux, _muxw, _table_div, _flags)\
{						\
	.id	      =	_id,			\
	.name         =	_name,	                \
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.offset_wr_auth_reg = _wr_auth_reg,\
	.key_code	  = _key_code,		\
	.key_bit      = _key,			\
	.key_width    = _keyw,			\
	.wr_auth_bit  = _wr_auth_bit,	\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.mux_bit      =	_mux,			\
	.mux_width    =	_muxw,			\
	.table_div    = _table_div,		\
	.num_div      = ARRAY_SIZE(_table_div),	 \
	.flags	      =	_flags,			\
	.func         =	aic_clk_hw_auth,		\
}

/* Auth clock whose parent list spans a second-level mux */
#define AUTHCLK_MUX2(_id, _name, _parent, _reg, _wr_auth_reg, _key_code, _key, _keyw, _wr_auth_bit,\
				_table_gates, _mux, _muxw, _table_div,	\
				_sub_reg, _sub_bit, _mux2)		\
{						\
	.id	      =	_id,			\
	.name         =	_name,	                \
	.parent_names =	_parent,		\
	.num_parents  =	ARRAY_SIZE(_parent),	\
	.offset_reg   =	_reg,			\
	.offset_wr_auth_reg = _wr_auth_reg,\
	.key_code	  = _key_code,		\
	.key_bit      = _key,			\
	.key_width    = _keyw,			\
	.wr_auth_bit  = _wr_auth_bit,	\
	.table_gates  = _table_gates,	\
	.num_gates    = ARRAY_SIZE(_table_gates),\
	.mux_bit      =	_mux,			\
	.mux_width    =	_muxw,			\
	.table_div    = _table_div,		\
	.num_div      = ARRAY_SIZE(_table_div),	 \
	.offset_sub_reg = _sub_reg,		\
	.sub_mux_bit  =	_sub_bit,		\
	.mux2         =	_mux2,			\
	.num_mux2     =	ARRAY_SIZE(_mux2),	\
	.flags	      =	0,			\
	.func         =	aic_clk_hw_auth,		\
}

/* For display clock */
#define DISPCLK(_id, _name, _parent, _reg, _divn, _nwidth, \
		_divm, _mwidth, _divl, _lwidth, _pix_divsel,\
		_pix_divsel_width, _flag)\
{						\
	.id           = _id,			\
	.name         = _name,			\
	.parent_names = _parent,		\
	.num_parents  = ARRAY_SIZE(_parent),	\
	.offset_reg   = _reg,			\
	.divn_bit     = _divn,			\
	.divn_width   = _nwidth,		\
	.divm_bit     = _divm,			\
	.divm_width   = _mwidth,		\
	.divl_bit     = _divl,			\
	.divl_width   = _lwidth,		\
	.pix_divsel_bit = _pix_divsel,		\
	.pix_divsel_width = _pix_divsel_width,	\
	.flags        = _flag,			\
	.func         = aic_clk_hw_disp,	\
}

#define DPLL(_id, _name, _parent, _cfg0_reg, _flag)	\
{							\
	.id		= _id,				\
	.name		= _name,			\
	.parent_names	= _parent,			\
	.offset_cfg0	= _cfg0_reg,			\
	.flags		= _flag,			\
	.func		= aic_clk_hw_dpll,		\
}

#endif	/* __MACH_AIC_CLK_H */
