#!/bin/sh
# SPDX-License-Identifier: Apache-2.0
# Copyright (C) 2025-2026 ArtInChip.
#
# dump_common.sh - shared library for the "dump_<module>" register inspection
#                  tools.  These tools read live SoC IP registers through the
#                  user-space `devmem` applet and decode them, so field/display
#                  state can be analysed on a running Linux without stopping it.
#
# This file is SOURCED by each dump_<module> script; it is not run directly.
# Written for POSIX sh / busybox ash (no arrays, no [[ ]], no $RANDOM).
#
# ---------------------------------------------------------------------------
# Module contract
# ---------------------------------------------------------------------------
# A module script (e.g. dump_de) does:
#
#   . dump_common.sh                       # source this library
#   DUMP_MODULE="Human readable name"      # shown in the banner
#   DUMP_DEFAULT_BASE=0x18A00000           # fallback base address
#   DUMP_NODE="de@"                        # devicetree node prefix for autodetect
#   DUMP_CLK_REG=0x180208C0                # OPTIONAL: CMU clock-gate reg of the IP
#                                          #   ("" / "-" = always on). When set,
#                                          #   dc_main skips the whole register dump
#                                          #   if the clock is off -- reading a gated
#                                          #   IP can stall the bus.
#   DUMP_CMU_BASE=0x18020000               # OPTIONAL: CMU base, to auto-detect the
#                                          #   CMU V1/V2 enable-bit layout. Both come
#                                          #   from the SoC's module.csv (CLK_REG col
#                                          #   of the module row + Base of CMU row).
#
#   dc_enum FMT "0=ARGB8888;14=RGB565"     # define named enum tables
#
#   module_select_variant() { ... }        # OPTIONAL: pick a per-chip register
#                                          #   map from $DC_NODE_COMPAT / $DC_SOC
#   module_overview()   { ... }            # OPTIONAL: compact summary section
#   module_dump() {                        # REQUIRED: dump every section
#       dc_section TOP   0x00000 dump_section_TOP
#       dc_section DISP0 0x10000 dump_section_DISP 0
#       ...
#   }
#   dump_section_TOP() {
#       b=$((BASE_I + 0x0))
#       dc_regs "$b" <<MAP
#       @reg 0x000 DE_CTRL
#       @fld 0 0 DE_EN onoff
#       @fld 8 9 DISPLAY_MODE enum:DISPMODE
#       @reg 0x00C COMP_OUTPUT_SIZE wh
#       MAP
#   }
#   dc_main "$@"
#
# ---------------------------------------------------------------------------
# dc_regs map syntax (fed on stdin, usually a here-doc)
# ---------------------------------------------------------------------------
#   @reg <off> <NAME> [<special>] [verbose]
#        special: (none)=hex | wh | whr | xy | dec | addr40=<o0>,<o1>,<o2>
#          wh    : value is (h-1)<<16|(w-1)      -> prints WxH
#          whr   : value is h<<16|w (no -1)      -> prints WxH
#          xy    : value is y<<16|x              -> prints (x,y)
#          dec   : also print decimal
#          addr40: this reg holds 3 high bytes; combine each with the low
#                  32-bit reg at relative offsets o0/o1/o2 (used for the DE
#                  multi-plane 40-bit buffer addresses).
#        NOTE: the special keywords above (wh/whr/xy/dec/addr40) are exactly
#              what you type on the @reg line; dc_regs routes them internally to
#              the fmt_* helper functions (fmt_wh/fmt_whr/fmt_xy/fmt_addr40).
#              Do NOT write the fmt_ prefix in the map (dec/hex/onoff/enum have
#              no fmt_* counterpart, so the keyword set stays deliberately short).
#        verbose: only shown with -v
#   @fld <lo> <hi> <NAME> [<dec>] [verbose]
#        dec: (none)=dec | hex | onoff | +1 | enum:<NAME-or-inline>
#   '#' starts a comment line; blank lines ignored.
#
# After every @reg the raw integer is cached in shell var V_<NAME> so a module
# can compute derived values (e.g. total H = active + porch + sync) in code.

# ---------------------------------------------------------------------------
# Colored output helpers
# ---------------------------------------------------------------------------
C_RST=""; C_HDR=""; C_SUB=""; C_KEY=""; C_OK=""; C_WARN=""; C_ERR=""

dc_color_init()
{
	[ "$NOCOLOR" = "1" ] && return 0
	[ -t 1 ] || return 0   # color only on a terminal; captured/redirected output stays plain
	C_RST=$(printf '\033[0m')
	C_HDR=$(printf '\033[1;36m')
	C_SUB=$(printf '\033[1;34m')
	C_KEY=$(printf '\033[0;36m')
	C_OK=$(printf '\033[1;32m')
	C_WARN=$(printf '\033[1;33m')
	C_ERR=$(printf '\033[1;31m')
}

# NOTE: color vars are passed as ARGUMENTS (never embedded in the format string)
# so a format can never begin with '-' (dash printf would treat it as an option).
pr_info() { printf '%s[info]%s %s\n' "$C_OK" "$C_RST" "$1"; }
pr_warn() { printf '%s[warn]%s %s\n' "$C_WARN" "$C_RST" "$1"; }
pr_err()  { printf '%s[err]%s %s\n' "$C_ERR" "$C_RST" "$1" >&2; }
pr_hdr()  { printf '\n%s===== %s =====%s\n' "$C_HDR" "$1" "$C_RST"; }
pr_sub()  { printf '%s--- %s ---%s\n' "$C_SUB" "$1" "$C_RST"; }
pr_kv()   { printf '  %s%-22s%s: %s\n' "$C_KEY" "$1" "$C_RST" "$2"; }

# ---------------------------------------------------------------------------
# Register access
# ---------------------------------------------------------------------------
REG_HEX=""; REG_INT=0; RD_ERR=0

# readl <addr> -> sets REG_HEX (string), REG_INT (int), RD_ERR (0/1)
readl()
{
	REG_HEX=$(devmem "$1" 32 2>/dev/null)
	RD_ERR=0
	case "$REG_HEX" in
	0x*|0X*) REG_INT=$((REG_HEX)) ;;
	*) REG_HEX="--------"; REG_INT=0; RD_ERR=1 ;;
	esac
}

# regaddr <base_int> <off> -> prints 0x%08x
regaddr() { printf "0x%08x" $(($1 + $2)); }

# ---------------------------------------------------------------------------
# Decode helpers
# ---------------------------------------------------------------------------
# gf <val> <hi> <lo> -> integer field value
gf()
{
	_w=$(( $2 - $3 + 1 ))
	echo $(( ($1 >> $3) & ((1 << _w) - 1) ))
}

# fmt_wh    <val>      -> "WxH"      : packed (h-1)<<16 | (w-1), 13-bit each (adds the +1 back)
fmt_wh()   { printf "%dx%d" $(( ($1 & 0x1fff) + 1 )) $(( (($1 >> 16) & 0x1fff) + 1 )); }
# fmt_whr   <val>      -> "WxH"      : packed h<<16 | w, 16-bit each, taken raw (no +1)
fmt_whr()  { printf "%dx%d" $(( $1 & 0xffff )) $(( ($1 >> 16) & 0xffff )); }
# fmt_xy    <val>      -> "(x,y)"    : packed y<<16 | x, 13-bit each
fmt_xy()   { printf "(%d,%d)" $(( $1 & 0x1fff )) $(( ($1 >> 16) & 0x1fff )); }
# fmt_onoff <0|1>      -> "off"|"on" : render a single control bit as a switch label
fmt_onoff() { [ "$1" -eq 0 ] && echo "off" || echo "on"; }
# fmt_addr40 <hi> <lo> -> "0x%02x%08x": rebuild a 40-bit address from a high byte + low word
fmt_addr40() { printf "0x%02x%08x" $(( $1 & 0xff )) $(( $2 & 0xffffffff )); }

# dc_enum <NAME> <table>   table form: "v=text;v=text"
dc_enum() { eval "ENUM_$1='$2'"; }

# enum_get <enum:NAME|inline-table> <value> -> text (fallback: value)
enum_get()
{
	_t=$1; _val=$2
	case "$_t" in
	enum:*) _t=${_t#enum:} ;;
	esac
	case "$_t" in
	*"="*) : ;;                              # inline table
	*)     eval "_t=\${ENUM_$_t:-}" ;;        # named table
	esac
	_save=$IFS
	IFS=';'
	set -- $_t
	IFS=$_save
	_res=$_val
	for _p in "$@"; do
		if [ "${_p%%=*}" = "$_val" ]; then
			_res=${_p#*=}
			break
		fi
	done
	echo "$_res"
}

# ---------------------------------------------------------------------------
# dc_regs - declarative register/field dumper (map read from stdin)
#   dc_regs <base_int_for_this_section>
# ---------------------------------------------------------------------------
dc_regs()
{
	_blk=$(($1))
	_skip=0
	while read -r _tag _a _b _c _d _e; do
		case "$_tag" in
		''|'#'*) continue ;;
		'@reg')
			_off=$_a; _name=$_b; _spec=$_c; _vf=$_d
			# allow "verbose" in the special slot: @reg <off> <NAME> verbose
			[ "$_spec" = "verbose" ] && { _vf=verbose; _spec=""; }
			if [ "$_vf" = "verbose" ] && [ "$VERBOSE" != "1" ]; then
				_skip=1; continue
			fi
			if [ -n "$RFILTER" ]; then
				case "$(printf '%s' "$_name" | tr 'A-Z' 'a-z')" in
				*"$RFILTER_L"*) : ;;
				*) _skip=1; continue ;;
				esac
			fi
			_skip=0
			_addr=$(regaddr "$_blk" "$_off")
			readl "$_addr"
			CURVAL=$REG_INT
			eval "V_$_name=\$REG_INT"
			if [ "$RAW" = "1" ]; then
				printf "  %-26s %-6s %-10s = %s\n" \
					"$_name" "$_off" "$_addr" "$REG_HEX"
				case "$_spec" in
				addr40=*)
					_o=${_spec#addr40=}; _sv=$IFS; IFS=','
					set -- $_o; IFS=$_sv
					for _lo in "$@"; do
						_la=$(regaddr "$_blk" "$_lo")
						readl "$_la"
						printf "  %-26s %-6s %-10s = %s\n" \
							"  (low)" "$_lo" "$_la" "$REG_HEX"
					done
					;;
				esac
				continue
			fi
			case "$_spec" in
			addr40=*)
				pr_kv "$_name" "$REG_HEX"
				_o=${_spec#addr40=}; _sv=$IFS; IFS=','
				set -- $_o; IFS=$_sv
				_i=0
				for _lo in "$@"; do
					_hb=$(gf "$CURVAL" $((8*_i+7)) $((8*_i)))
					readl "$(regaddr "$_blk" "$_lo")"
					pr_kv "$(printf '  -> plane[%d]' "$_i")" \
						"$(fmt_addr40 "$_hb" "$REG_INT")"
					_i=$((_i+1))
				done
				;;
			*)
				if [ "$RD_ERR" = "1" ]; then
					pr_kv "$_name" "$REG_HEX"; _skip=1; continue
				fi
				case "$_spec" in
				wh)  pr_kv "$_name" "$REG_HEX  ($(fmt_wh "$CURVAL"))" ;;
				whr) pr_kv "$_name" "$REG_HEX  ($(fmt_whr "$CURVAL"))" ;;
				xy)  pr_kv "$_name" "$REG_HEX  $(fmt_xy "$CURVAL")" ;;
				dec) pr_kv "$_name" "$REG_HEX  ($CURVAL)" ;;
				*)   pr_kv "$_name" "$REG_HEX" ;;
				esac
				;;
			esac
			;;
		'@fld')
			[ "$_skip" = "1" ] && continue
			[ "$RAW" = "1" ] && continue
			_lo=$_a; _hi=$_b; _fn=$_c; _dec=$_d; _fvf=$_e
			# allow "verbose" in the decoder slot: @fld <lo> <hi> <NAME> verbose
			[ "$_dec" = "verbose" ] && { _fvf=verbose; _dec=""; }
			if [ "$_fvf" = "verbose" ] && [ "$VERBOSE" != "1" ]; then
				continue
			fi
			_fv=$(gf "$CURVAL" "$_hi" "$_lo")
			case "$_dec" in
			''|dec)  _out=$_fv ;;
			hex)     _out=$(printf '0x%x' "$_fv") ;;
			onoff)   _out=$(fmt_onoff "$_fv") ;;
			+1)      _out=$((_fv + 1)) ;;
			enum:*)  _out=$(enum_get "$_dec" "$_fv") ;;
			*)       _out=$_fv ;;
			esac
			pr_kv "    $_fn" "$_out"
			;;
		esac
	done
}

# ---------------------------------------------------------------------------
# dc_regs_table - columnar comparison of ONE register/field map across bases.
#   dc_regs_table <label:base> [<label:base> ...]   (map on stdin, same DSL)
#     <label> = column heading (e.g. CH0); <base> = arithmetic value
#     (decimal or 0x..) of that column's block base, fed to regaddr per @reg.
#   Prints one row per @reg (raw hex in each column) and one indented row per
#   @fld (decoded value in each column), so a multi-channel / replicated IP
#   (e.g. LVDS-RX CH0/CH1) reads side-by-side instead of one block per channel.
#   Honors -v (verbose), -k (RFILTER) and -r (RAW) like dc_regs. It introduces
#   no extra read side-effects: each base is read once per register, exactly as
#   the separate per-channel tables would. No difference highlighting.
# ---------------------------------------------------------------------------
dc_regs_table()
{
	# These locals are assigned indirectly via `eval "<name>=..."` (POSIX sh
	# has no arrays, so per-column values live in generated names like
	# CMP_BASE_1, CV_2). Pre-declare them so static analysers don't flag a
	# read-before-assignment that the eval above actually satisfies.
	_l=""; _v=""; _cb=""; _cv=""
	_nc=0
	while [ $# -gt 0 ]; do
		_nc=$((_nc + 1))
		eval "CMP_LBL_$_nc=\${1%%:*}"
		eval "CMP_BASE_$_nc=\$(( \${1#*:} ))"
		shift
	done
	[ "$_nc" -gt 0 ] || return 0

	# row format: one name column + one value column per channel
	_fmt="  %-24s"
	_i=1
	while [ "$_i" -le "$_nc" ]; do _fmt="$_fmt  %-15s"; _i=$((_i + 1)); done

	if [ "$RAW" != "1" ]; then
		set -- "REGISTER"
		_i=1
		while [ "$_i" -le "$_nc" ]; do
			eval "_l=\$CMP_LBL_$_i"; set -- "$@" "$_l"; _i=$((_i + 1))
		done
		printf "$_fmt\n" "$@"
	fi

	_skip=0
	while read -r _tag _a _b _c _d _e; do
		case "$_tag" in
		''|'#'*) continue ;;
		'@reg')
			_off=$_a; _name=$_b; _spec=$_c; _vf=$_d
			[ "$_spec" = "verbose" ] && { _vf=verbose; _spec=""; }
			if [ "$_vf" = "verbose" ] && [ "$VERBOSE" != "1" ]; then
				_skip=1; continue
			fi
			if [ -n "$RFILTER" ]; then
				case "$(printf '%s' "$_name" | tr 'A-Z' 'a-z')" in
				*"$RFILTER_L"*) : ;;
				*) _skip=1; continue ;;
				esac
			fi
			_skip=0
			_i=1
			while [ "$_i" -le "$_nc" ]; do
				eval "_cb=\$CMP_BASE_$_i"
				readl "$(regaddr "$_cb" "$_off")"
				if [ "$RD_ERR" = "1" ]; then
					eval "CHV_$_i=--------"; eval "CV_$_i=0"
				else
					eval "CHV_$_i=\$REG_HEX"; eval "CV_$_i=\$REG_INT"
				fi
				_i=$((_i + 1))
			done
			set -- "$_name"
			_i=1
			while [ "$_i" -le "$_nc" ]; do
				eval "_v=\$CHV_$_i"; set -- "$@" "$_v"; _i=$((_i + 1))
			done
			printf "$_fmt\n" "$@"
			;;
		'@fld')
			[ "$_skip" = "1" ] && continue
			[ "$RAW" = "1" ] && continue
			_lo=$_a; _hi=$_b; _fn=$_c; _dec=$_d; _fvf=$_e
			[ "$_dec" = "verbose" ] && { _fvf=verbose; _dec=""; }
			if [ "$_fvf" = "verbose" ] && [ "$VERBOSE" != "1" ]; then
				continue
			fi
			set -- "    $_fn"
			_i=1
			while [ "$_i" -le "$_nc" ]; do
				eval "_cv=\$CV_$_i"
				_fv=$(gf "$_cv" "$_hi" "$_lo")
				case "$_dec" in
				''|dec) _out=$_fv ;;
				hex)     _out=$(printf '0x%x' "$_fv") ;;
				onoff)   _out=$(fmt_onoff "$_fv") ;;
				+1)      _out=$((_fv + 1)) ;;
				enum:*)  _out=$(enum_get "$_dec" "$_fv") ;;
				*)       _out=$_fv ;;
				esac
				set -- "$@" "$_out"
				_i=$((_i + 1))
			done
			printf "$_fmt\n" "$@"
			;;
		esac
	done
}

# ---------------------------------------------------------------------------
# dc_section <name> <base_off_display> <cmd> [args...]
#   Honors the -b section filter, prints the section header, then runs cmd.
# ---------------------------------------------------------------------------
dc_section()
{
	_sn=$1; _so=$2; shift 2
	if [ "${DC_LIST_SECTIONS:-0}" = 1 ]; then
		DC_SECTIONS="$DC_SECTIONS $_sn"; return 0
	fi
	if [ -n "$SFILTER" ]; then
		case "$(printf '%s' "$_sn" | tr 'A-Z' 'a-z')" in
		*"$SFILTER_L"*) : ;;
		*) return 0 ;;
		esac
	fi
	# Optional module hook: sets DC_SECTION_STATE (e.g. " (on)") for the
	# heading and DC_SECTION_SKIP=1 to print the heading only. Raw mode always
	# dumps every section; -k keeps them too (the filter may target them).
	DC_SECTION_STATE=""; DC_SECTION_SKIP=0
	if [ "$RAW" = "1" ]; then
		pr_sub "$(printf '%s  (base + %s)' "$_sn" "$_so")"
	else
		if [ -z "$RFILTER" ] && \
		   command -v module_section_state >/dev/null 2>&1; then
			module_section_state "$_sn"
		fi
		pr_hdr "$(printf '%s%s  (base + %s)' \
			"$_sn" "$DC_SECTION_STATE" "$_so")"
	fi
	[ "$DC_SECTION_SKIP" = "1" ] && return 0
	"$@"
}

# ---------------------------------------------------------------------------
# dc_collect_sections -> this module's section names, space-separated.
#   Dry-runs module_dump() with dc_section in record-only mode: no devmem, no
#   DT, so `dump_x -h` can advertise the valid -b targets even on the host.
#   Empty for modules without module_dump. Called via $(...) so any globals
#   module_dump touches stay isolated in the subshell.
# ---------------------------------------------------------------------------
dc_collect_sections()
{
	command -v module_dump >/dev/null 2>&1 || return 0
	DC_SECTIONS=""
	DC_LIST_SECTIONS=1
	BASE=${BASE:-$DUMP_DEFAULT_BASE}
	BASE_I=${BASE_I:-$((DUMP_DEFAULT_BASE))}
	VERBOSE=${VERBOSE:-0}; RAW=${RAW:-0}; SFILTER=""
	{ module_dump >/dev/null 2>&1; }
	DC_LIST_SECTIONS=0
	printf '%s' "$DC_SECTIONS"
}

# ---------------------------------------------------------------------------
# Devicetree introspection
# ---------------------------------------------------------------------------
# dc_dt_prop <node_dir> <prop> -> first string of a NUL-separated DT property
#   Implemented with the `read` builtin so it works on busybox builds where the
#   `head` applet is disabled (our defconfigs do not enable head/tail).
dc_dt_prop()
{
	[ -r "$1/$2" ] || return 0
	tr '\0' '\n' < "$1/$2" 2>/dev/null | { IFS= read -r _p || [ -n "$_p" ] && printf '%s\n' "$_p"; }
}

# dc_detect_node <node_prefix_lowercase> <default_hex>
#   Locates the module's DT node and exports, for the module + banner:
#     DC_SOC          SoC identity (first string of the root "compatible")
#     DC_NODE_NAME    e.g. de@98a00000   (empty if not found)
#     DC_NODE_DIR     absolute path of the node under /sys/firmware/devicetree
#     DC_NODE_COMPAT  the node's "compatible" (authoritative IP-version key)
#     BASE            register base:  -a override > -c instance node > first-match
#                     node "@<hex>" > default (see dc_main; -c picks the Nth DT
#                     instance of the module's name stem, its base from "@<hex>")
#   A module reads DC_NODE_COMPAT in its module_select_variant() hook to pick
#   the correct register map for the running chip.
#   Test hooks: DC_DT_SOC (soc dir), DC_ROOT_DT (dt root).
# ---------------------------------------------------------------------------
dc_detect_node()
{
	_np=$1; _def=$2
	_socdir=${DC_DT_SOC:-/sys/firmware/devicetree/base/soc}
	_rootdt=${DC_ROOT_DT:-/sys/firmware/devicetree/base}

	DC_SOC=$(dc_dt_prop "$_rootdt" compatible)

	DC_NODE_NAME=""; DC_NODE_DIR=""; DC_NODE_COMPAT=""; DC_CH_COUNT=0
	if [ -d "$_socdir" ]; then
		if [ -n "$CHANNEL" ]; then
			# -c <n>: pick the <n>-th (0-based) DT instance of this module. The name
			# stem is DUMP_NODE minus its trailing '@' and instance digits ("dsi_rx0@"
			# -> "dsi_rx", "de@" -> "de"); instances are taken in glob (name-sorted)
			# order, so channel 0/1/.. map to the lowest-named node. The chosen node's
			# base is still read from its own "@<hex>" below -- reaching instance #1
			# never needs a hand-typed address. Nodes whose suffix between stem and '@'
			# is not all digits (e.g. "dsi_rx_phy@") are skipped.
			_stem=${_np%@*}
			while : ; do
				case "$_stem" in
				*[0-9]) _stem=${_stem%[0-9]} ;;
				*) break ;;
				esac
			done
			_stem=$(printf '%s' "$_stem" | tr 'A-Z' 'a-z')
			_i=0
			for _d in "$_socdir"/"$_stem"*; do
				[ -d "$_d" ] || continue
				_e=${_d##*/}
				_lc=$(printf '%s' "$_e" | tr 'A-Z' 'a-z')
				case "$_lc" in *"@"*) : ;; *) continue ;; esac
				_head=${_lc%%@*}
				case "$_head" in "$_stem"*) : ;; *) continue ;; esac
				case "${_head#"$_stem"}" in
				*[!0-9]*) continue ;;
				esac
				if [ "$_i" -eq "$CHANNEL" ]; then
					DC_NODE_NAME=$_e; DC_NODE_DIR=$_d; break
				fi
				_i=$((_i + 1))
			done
			DC_CH_COUNT=$_i
		else
			for _d in "$_socdir"/*; do
				[ -d "$_d" ] || continue
				_e=${_d##*/}
				case "$(printf '%s' "$_e" | tr 'A-Z' 'a-z')" in
				"${_np}"*) DC_NODE_NAME=$_e; DC_NODE_DIR=$_d; break ;;
				esac
			done
		fi
	fi
	[ -n "$DC_NODE_DIR" ] && \
		DC_NODE_COMPAT=$(dc_dt_prop "$DC_NODE_DIR" compatible)

	if [ -n "$BASE_OVERRIDE" ]; then
		BASE=$BASE_OVERRIDE
	else
		BASE=$_def
		if [ -n "$DC_NODE_NAME" ]; then
			_h=${DC_NODE_NAME#*@}
			case "$_h" in
			''|*@*) : ;;
			*) BASE=$(printf '0x%s' "$_h") ;;
			esac
		fi
	fi
}

# ---------------------------------------------------------------------------
# CMU clock-gate check (bus-hang guard)
# ---------------------------------------------------------------------------
# Reading the registers of an IP whose CMU clock is gated can stall the bus on
# some modules, so dc_main probes the clock first and skips the dump when it is
# off. Mirrors scan_module's clk_is_enable()/parse_clk_status(), but in POSIX
# arithmetic (scan_module uses non-POSIX ${var:off:len} substrings).
#
# The module declares DUMP_CLK_REG (absolute CMU gate reg; "" or "-" = always
# on -> no check) and DUMP_CMU_BASE (CMU base; version reg at +0xFFC picks the
# V1/V2 enable-bit layout). Enable signature: high nibble in {1,3} OR the other
# tested nibble == 1, where the nibbles are bits[15:12]/[11:8] for CMU V1 and
# bits[19:16]/[27:24] for V2.
#
# Sets DC_CLK_REG, DC_CLK_VAL, DC_CMU_VER (V1|V2) and DC_CLK_STATE
# (None | Enabled | Disabled | Unknown). Reads CMU registers only (always-on).
dc_clock_probe()
{
	DC_CLK_REG=""; DC_CLK_VAL=""; DC_CMU_VER=""; DC_CLK_STATE="None"
	case "${DUMP_CLK_REG:-}" in
	''|-) return 0 ;;
	esac
	DC_CLK_REG=$DUMP_CLK_REG

	_cmu=${DUMP_CMU_BASE:-}
	if [ -n "$_cmu" ]; then
		readl "$(regaddr "$_cmu" 0xFFC)"
		if [ "$RD_ERR" = "0" ]; then
			_nib=$(( (REG_INT >> 8) & 0xf ))
			if [ "$_nib" = "1" ] || [ "$_nib" = "2" ]; then
				DC_CMU_VER=V1
			else
				DC_CMU_VER=V2
			fi
		fi
	fi
	[ -n "$DC_CMU_VER" ] || DC_CMU_VER=V2

	readl "$DC_CLK_REG"
	DC_CLK_VAL=$REG_HEX
	if [ "$RD_ERR" = "1" ]; then
		DC_CLK_STATE=Unknown
		return 0
	fi
	_v=$REG_INT
	if [ "$DC_CMU_VER" = "V1" ]; then
		_hi=$(( (_v >> 12) & 0xf )); _lo=$(( (_v >> 8) & 0xf ))
	else
		_hi=$(( (_v >> 16) & 0xf )); _lo=$(( (_v >> 24) & 0xf ))
	fi
	if [ "$_hi" = "1" ] || [ "$_hi" = "3" ] || [ "$_lo" = "1" ]; then
		DC_CLK_STATE=Enabled
	else
		DC_CLK_STATE=Disabled
	fi
}

# ---------------------------------------------------------------------------
# Usage / CLI
# ---------------------------------------------------------------------------
dc_usage()
{
	cat <<EOF
Usage: $DUMP_PROG [options]

Decode live registers of $DUMP_MODULE via devmem.

Options:
  -b <section> only sections whose name contains <section> (see the Sections list below)
  -c <channel> channel/instance index: pick the <n>-th DT node of this module
  -a <addr>    register base address (a=address; default: devicetree auto-detect)
  -k <keyword> only registers whose name contains <keyword>
  -r           raw: addr/name/value only, no field decode
  -v           verbose: include reserved/debug registers & fields
  -h           show this help
EOF
	command -v module_usage >/dev/null 2>&1 && module_usage
	_secs=$(dc_collect_sections)
	if [ -n "$_secs" ]; then
		printf '\nSections (valid -b targets):\n\t'
		for _s in $_secs; do printf ' %s' "$_s"; done
		printf '\n'
	fi
}

dc_main()
{
	DUMP_PROG=$(basename "$0")
	NOCOLOR=0; VERBOSE=0; RAW=0; ALL=0
	SFILTER=""; RFILTER=""; BASE_OVERRIDE=""; CHANNEL=""
	while [ $# -gt 0 ]; do
		case "$1" in
		-a) BASE_OVERRIDE=$2; shift 2 ;;
		-c) CHANNEL=$2; shift 2 ;;
		-b) SFILTER=$2; shift 2 ;;
		-k) RFILTER=$2; shift 2 ;;
		-r) RAW=1; shift ;;
		-v) VERBOSE=1; shift ;;
		-A|--all) ALL=1; shift ;;
		-h) dc_usage; exit 0 ;;
		*)  printf '%s\n' "Unknown option: $1" >&2; dc_usage; exit 1 ;;
		esac
	done
	if [ -n "$CHANNEL" ]; then
		case "$CHANNEL" in
		*[!0-9]*) pr_err "-c: channel must be a non-negative integer, got '$CHANNEL'"; exit 1 ;;
		esac
	fi
	dc_color_init
	SFILTER_L=$(printf '%s' "$SFILTER" | tr 'A-Z' 'a-z')
	RFILTER_L=$(printf '%s' "$RFILTER" | tr 'A-Z' 'a-z')

	dc_detect_node "$DUMP_NODE" "$DUMP_DEFAULT_BASE"
	if [ -n "$CHANNEL" ] && [ -z "$DC_NODE_NAME" ] && [ -z "$BASE_OVERRIDE" ]; then
		if [ "$DC_CH_COUNT" -gt 0 ]; then
			pr_err "no instance #$CHANNEL (this module has $DC_CH_COUNT node(s): -c 0..$((DC_CH_COUNT - 1)))"
		else
			pr_err "no matching instance node in DT for -c $CHANNEL"
		fi
		exit 1
	fi
	case "$BASE" in
	0x*|0X*) BASE_I=$((BASE)) ;;
	*) pr_err "invalid base '$BASE'"; exit 1 ;;
	esac

	if ! command -v devmem >/dev/null 2>&1; then
		pr_err "'devmem' not found (enable CONFIG_DEVMEM + busybox devmem)"
		exit 1
	fi

	# Probe the module's CMU clock gate (CMU regs are always-on). Done before
	# any module-register access so a gated IP is never read (bus-hang guard).
	dc_clock_probe

	# Let the module pick the register-map variant for this chip before the
	# banner, so the banner shows the resolved name (may exit if unknown).
	# NOTE: this hook must key off $DC_NODE_COMPAT (devicetree), NOT read module
	# registers -- it runs before the clock gate is honored below.
	command -v module_select_variant >/dev/null 2>&1 && module_select_variant

	pr_hdr "$DUMP_MODULE register state  @ $BASE"
	pr_kv "Time" "$(date 2>/dev/null)"
	[ -n "$DC_SOC" ] && pr_kv "SoC" "$DC_SOC"
	if [ -n "$DC_NODE_NAME" ]; then
		pr_kv "DT node" "$DC_NODE_NAME"
		[ -n "$DC_NODE_COMPAT" ] && pr_kv "compatible" "$DC_NODE_COMPAT"
	else
		pr_warn "no ${DUMP_NODE}* node in DT; using base $BASE (override with -a)"
	fi
	[ -n "$DC_CLK_REG" ] && \
		pr_kv "Module clock" "$DC_CLK_STATE  ($DC_CLK_REG: $DC_CLK_VAL)"

	# Never touch a gated/unknown-clock IP: reading it can stall the bus.
	if [ "$DC_CLK_STATE" = "Disabled" ] || [ "$DC_CLK_STATE" = "Unknown" ]; then
		pr_warn "module clock ${DC_CLK_STATE}; skipping register dump (bus-hang guard)"
		pr_warn "enable the module clock first, then re-run"
		exit 0
	fi

	if [ "$RAW" != "1" ] && [ -z "$SFILTER" ] && \
	   command -v module_overview >/dev/null 2>&1; then
		module_overview
	fi

	module_dump
}
