#!/bin/sh
################################################################################
# SPDX-License-Identifier: Apache-2.0
#
# Copyright (C) 2026 ArtInChip.
#
# Integration test for MPP video decoders (MPEG1/2/4, H264, MJPEG) and
# audio decoders (AAC, APE, FLAC, MP3, OPUS, VORBIS).
#
# Modes:
#   itest_decode.sh base [stress]
#       Functional test with reference frame comparison.
#       Input : $BASE_DIR/{MPEG1,MPEG2,MPEG4,H264,MJPEG}/ raw streams
#       Refs  : $BASE_DIR/{rotation_*,mirror_*}/*.yuv
#       16 flag combinations (-r 0/90/180/270 x mirror none/h/v/h+v) are
#       mapped onto the 8 unique reference sets.
#
#       Pictures (pic_test -t, same scenario mapping as streams):
#       Input : $BASE_DIR/{PIC-JPEG,PIC-PNG}/*.jpg|*.jpeg|*.png
#       Refs  : $BASE_DIR/{rotation_*,mirror_*}/ (*.yuv for JPEG,
#               rotation_0/*.rgb for PNG; the PNG decoder has no rotator,
#               so PIC-PNG always runs 0|none)
#
#   itest_decode.sh audio [stress]    (alias: aud)
#       Audio playback test (audio_player_demo -t), no PCM comparison.
#       Input : $BASE_DIR/{AUD-AAC,AUD-APE,AUD-FLAC,AUD-MP3,AUD-OPUS,AUD-VORBIS}/
#       Real-time playback; use RUN_TIMEOUT to bound each directory.
#
#   itest_decode.sh perf [stress]     (alias: perl)
#       Performance test without reference comparison.
#       Input : $PERF_DIR/{MPEG1,MPEG2,MPEG4,H264,MJPEG}/
#       Runs only 0|none by default; PERF_SCENARIOS takes "rot|mirror"
#       items or "all".  PERF_RUNS repeats each case.
#       Report: one table; with several scenarios names are tagged
#       "name[rot|mirror]".
#
#   itest_decode.sh mem [dir] [stress]
#       Decoder memory test; runs "mpp_test -i FILE" per stream and reports
#       the peak MPP heap.  Input: $MEM_DIR (default /mnt/sdcard/mem), or the
#       directory given on the command line.  MEM_SCENARIOS selects the
#       rotation/mirror cases.
#
#   itest_decode.sh leak [loop] [stress]
#       Runs "mpp_test -i FILE -l LOOP" per stream and fails when the MPP
#       heap after the last destroy grows more than LEAK_KB over the first.
#       Input : $LEAK_DIR (default /mnt/sdcard/leak), a codec dir or one
#       stream file.  LEAK_SCENARIOS selects the rotation/mirror cases.
#
#   itest_decode.sh stop
#       Ask a running stress test to stop after the current mpp_test run.
#
# Stress: append "stress" (or STRESS=1). The whole pass repeats until stop.
#
# Rotation/mirror mapping knobs (printed in the report):
#   REF_ROT_DIR=ccw|cw    direction used by gen_decoded_yuv.sh (default ccw)
#   TEST_ROT_DIR=cw|ccw   direction of mpp_test -r (default ccw; a manual
#                         "-r 270 + rotation_270" match shows the board and
#                         the reference generator use the same direction)
#   MIRROR_ORDER=mirror_first|rotate_first
#                         decoder order relative to the reference generator.
#                         The reference generator now applies mirror first,
#                         and the decoders do the same, so the default
#                         mirror_first uses the same-order mapping.
#   If only 90/270 cases fail:      flip TEST_ROT_DIR
#   If only rotation+mirror fail:   flip MIRROR_ORDER
#   If refs were made with ROTATION_DIR=cw: set REF_ROT_DIR=cw
#
# If the tree uses a combined MPEG12 dir instead of MPEG1/MPEG2:
#   CODEC_DIRS="MPEG12 MPEG4 H264 MJPEG" itest_decode.sh base
#
# Environment:
#   MPP_TEST, PIC_TEST, AUDIO_PLAYER, BASE_DIR, PERF_DIR, CODEC_DIRS,
#   AUDIO_DIRS, PIC_DIRS, RUN_TIMEOUT, ITEST_COMMON
#   TOL=              mpp_test -e for every codec (empty: MPEG1/2/4/12
#                     use 4, H264/MJPEG keep the mpp_test default of 1).
#                     It is also the default PIC_TOL for pictures.
#   PIC_DIRS=         picture dirs (default PIC-JPEG PIC-PNG)
#   PIC_SCENARIOS=    picture scenarios "rot|mirror" (default: as streams)
#   PIC_TOL=          pic_test -e (default: TOL, else pic_test default 1)
#   PIC_FMT_JPEG=     pic_test -f for JPEG (empty: decoder default)
#   PIC_FMT_PNG=      pic_test -f for PNG (default RGB888)
#   PERF_SCENARIOS=   perf scenarios, space-separated "rot|mirror" items or
#                     "all" for every combination (default: 0|none)
#   PERF_RUNS=        repeat count per perf case (default: 1)
#   MEM_DIR=          memory test input dir (default: /mnt/sdcard/mem)
#   MEM_SCENARIOS=    memory scenarios "rot|mirror" list or "all" (default: 0|none)
#   LEAK_DIR=         leak test input: codec dir or a single stream file
#                     (default: /mnt/sdcard/leak)
#   LEAK_SCENARIOS=   leak scenarios "rot|mirror" list or "all" (default: 0|none)
#   LEAK_LOOP=        mpp_test -l loop count (default: 1000, arg overrides)
#   LEAK_KB=          max allowed MPP heap growth over the loop (default: 64)
#   RSS_LEAK_KB=      max allowed process RSS growth over the loop (default: 1024)
#   LEAK_WARMUP=      warm-up iterations skipped by the growth window (default: 100)
#   LOG_DIR=/mnt/sdcard/log        persistent logs/reports
#   RUN_ROOT=$LOG_DIR/itest_decode per-run result.txt/run.log
#   WORK_ROOT=/tmp/itest_decode    temporary parse files (not logs)
#
################################################################################

MOD_NAME=decoder

MPP_TEST=${MPP_TEST:-mpp_test}
PIC_TEST=${PIC_TEST:-pic_test}
AUDIO_PLAYER=${AUDIO_PLAYER:-audio_player_demo}
BASE_DIR=${BASE_DIR:-/mnt/sdcard/base}
PERF_DIR=${PERF_DIR:-}
MEM_DIR=${MEM_DIR:-/mnt/sdcard/mem}
MEM_SCENARIOS=${MEM_SCENARIOS:-"0|none"}
LEAK_DIR=${LEAK_DIR:-}
LEAK_SCENARIOS=${LEAK_SCENARIOS:-"0|none"}
LEAK_LOOP=${LEAK_LOOP:-1000}
LEAK_KB=${LEAK_KB:-64}
RSS_LEAK_KB=${RSS_LEAK_KB:-1024}
LEAK_WARMUP=${LEAK_WARMUP:-100}
LEAK_MULTI_SCEN=0
CODEC_DIRS=${CODEC_DIRS:-"MPEG1 MPEG2 MPEG4 H264 MJPEG"}
AUDIO_DIRS=${AUDIO_DIRS:-"AUD-AAC AUD-APE AUD-FLAC AUD-MP3 AUD-OPUS AUD-VORBIS"}
PIC_DIRS=${PIC_DIRS:-"PIC-JPEG PIC-PNG"}
# PIC_TOL overrides; otherwise TOL (if given) applies to pictures as well.
PIC_TOL=${PIC_TOL:-${TOL:-}}
PIC_FMT_PNG=${PIC_FMT_PNG:-RGB888}
PERF_SCENARIOS=${PERF_SCENARIOS:-"0|none"}
PERF_RUNS=${PERF_RUNS:-1}
PERF_MULTI_SCEN=0
PERF_CONSOLE_NAMEW=52
PERF_REPORT_NAMEW=50
REF_ROT_DIR=${REF_ROT_DIR:-ccw}
TEST_ROT_DIR=${TEST_ROT_DIR:-ccw}
MIRROR_ORDER=${MIRROR_ORDER:-mirror_first}
TOL=${TOL:-}
RUN_TIMEOUT=${RUN_TIMEOUT:-0}
STRESS=${STRESS:-0}
LOG_DIR=${LOG_DIR:-/mnt/sdcard/log}
RUN_ROOT=${RUN_ROOT:-$LOG_DIR/itest_decode}
WORK_ROOT=${WORK_ROOT:-/tmp/itest_decode}
STOP_FLAG=${STOP_FLAG:-$LOG_DIR/itest_decode.stop}
ITEST_COMMON=${ITEST_COMMON:-/usr/local/bin/itest_common.sh}

usage()
{
	cat <<USAGE
Usage:
  itest_decode.sh base [stress]     functional test + YUV compare
  itest_decode.sh audio [stress]    audio playback test (alias: aud)
  itest_decode.sh perf [stress]     performance test (alias: perl)
  itest_decode.sh mem [dir] [stress]
                                    decoder memory test
  itest_decode.sh leak [loop] [stress]
                                    memory leak test
  itest_decode.sh stop              stop a running stress test

Environment:
  MPP_TEST=$MPP_TEST  PIC_TEST=$PIC_TEST  AUDIO_PLAYER=$AUDIO_PLAYER
  BASE_DIR=$BASE_DIR  PERF_DIR=${PERF_DIR:-auto}  MEM_DIR=$MEM_DIR
  MEM_SCENARIOS="${MEM_SCENARIOS:-0|none}" ("rot|mirror" list or "all")
  LEAK_DIR=${LEAK_DIR:-/mnt/sdcard/leak}  LEAK_LOOP=$LEAK_LOOP  LEAK_KB=$LEAK_KB
  RSS_LEAK_KB=$RSS_LEAK_KB  LEAK_WARMUP=$LEAK_WARMUP
  LEAK_SCENARIOS="${LEAK_SCENARIOS:-0|none}" ("rot|mirror" list or "all")
  CODEC_DIRS="$CODEC_DIRS"
  AUDIO_DIRS="$AUDIO_DIRS"
  PIC_DIRS="$PIC_DIRS"  PIC_SCENARIOS="${PIC_SCENARIOS:-same as streams}"
  PIC_TOL=${PIC_TOL:-${TOL:-default}}  PIC_FMT_JPEG=${PIC_FMT_JPEG:-default}
  PIC_FMT_PNG=${PIC_FMT_PNG:-default}
  PERF_SCENARIOS="${PERF_SCENARIOS:-0|none}" ("rot|mirror" list or "all")
  PERF_RUNS=${PERF_RUNS:-1}
  TEST_ROT_DIR=$TEST_ROT_DIR  REF_ROT_DIR=$REF_ROT_DIR
  MIRROR_ORDER=$MIRROR_ORDER
  TOL=${TOL:-default}
  RUN_TIMEOUT=$RUN_TIMEOUT
  LOG_DIR=$LOG_DIR  RUN_ROOT=$RUN_ROOT  WORK_ROOT=$WORK_ROOT
USAGE
}

# ---------------------------------------------------------------- stop ----
case "${1:-}" in
	stop)
		touch "$STOP_FLAG" 2>/dev/null || {
			echo "ERROR: cannot create $STOP_FLAG"
			exit 1
		}
		echo "Stop requested for itest_decode."
		echo "The running test will stop after the current mpp_test run."
		exit 0
		;;
esac

MODE=""
MEM_ARG=""
LEAK_LOOP_ARG=""
for arg in "$@"; do
	case "$arg" in
		base|audio|aud|perf|perl|mem|leak) MODE=$arg ;;
		stress)                   STRESS=1 ;;
		-l|--loop)                ;;
		-h|--help)                usage; exit 0 ;;
		*[!0-9]*)                 MEM_ARG=$arg ;;
		*)                        LEAK_LOOP_ARG=$arg ;;
	esac
done

[ -n "$MODE" ] || { usage; exit 1; }
[ "$MODE" = "perl" ] && MODE=perf
[ "$MODE" = "aud" ] && MODE=audio

if [ -n "$MEM_ARG" ]; then
	[ "$MODE" = "mem" ] || {
		echo "ERROR: unexpected argument '$MEM_ARG'"
		exit 1
	}
	MEM_DIR=$MEM_ARG
fi

if [ -n "$LEAK_LOOP_ARG" ]; then
	[ "$MODE" = "leak" ] || {
		echo "ERROR: loop count is only valid with the leak command"
		exit 1
	}
	LEAK_LOOP=$LEAK_LOOP_ARG
fi

if [ "$MODE" = "leak" ]; then
	case "$LEAK_LOOP" in
		''|*[!0-9]*) echo "ERROR: bad loop count '$LEAK_LOOP'"; exit 1 ;;
	esac
	[ "$LEAK_LOOP" -ge 2 ] || {
		echo "ERROR: loop count must be >= 2"
		exit 1
	}
	case "$LEAK_KB" in
		''|*[!0-9]*) echo "ERROR: bad LEAK_KB '$LEAK_KB'"; exit 1 ;;
	esac
	case "$RSS_LEAK_KB" in
		''|*[!0-9]*) echo "ERROR: bad RSS_LEAK_KB '$RSS_LEAK_KB'"; exit 1 ;;
	esac
	case "$LEAK_WARMUP" in
		''|*[!0-9]*) echo "ERROR: bad LEAK_WARMUP '$LEAK_WARMUP'"; exit 1 ;;
	esac
	[ "$LEAK_WARMUP" -ge 1 ] || {
		echo "ERROR: LEAK_WARMUP must be >= 1"
		exit 1
	}
fi

# A stale flag from an earlier "stop" must not abort this run.
rm -f "$STOP_FLAG"

case "$TEST_ROT_DIR" in cw|ccw) ;; *) echo "ERROR: TEST_ROT_DIR must be cw/ccw"; exit 1 ;; esac
case "$REF_ROT_DIR"  in cw|ccw) ;; *) echo "ERROR: REF_ROT_DIR must be cw/ccw"; exit 1 ;; esac
case "$MIRROR_ORDER" in mirror_first|rotate_first) ;; *) echo "ERROR: MIRROR_ORDER must be mirror_first/rotate_first"; exit 1 ;; esac

if [ "$MODE" = "perf" ] && [ -z "$PERF_DIR" ]; then
	for d in /mnt/sdcard/perf /mnt/sdcard/perl; do
		if [ -d "$d" ]; then PERF_DIR=$d; break; fi
	done
	[ -n "$PERF_DIR" ] || PERF_DIR=/mnt/sdcard/perf
fi

[ "$MODE" = "leak" ] && [ -z "$LEAK_DIR" ] && LEAK_DIR=/mnt/sdcard/leak

if [ "$MODE" = "perf" ]; then
	TEST_ROOT=$PERF_DIR
elif [ "$MODE" = "mem" ]; then
	TEST_ROOT=$MEM_DIR
elif [ "$MODE" = "leak" ]; then
	TEST_ROOT=$LEAK_DIR
else
	TEST_ROOT=$BASE_DIR
fi

mkdir -p "$LOG_DIR" "$RUN_ROOT" "$WORK_ROOT" 2>/dev/null || {
	echo "ERROR: cannot create $LOG_DIR / $RUN_ROOT / $WORK_ROOT"
	exit 1
}

. "$ITEST_COMMON"
itest_begin

stop_requested()
{
	[ -f "$STOP_FLAG" ]
}

fatal()
{
	pr_err "$*"
	itest_end
	exit 1
}

if [ "$MODE" = "audio" ]; then
	cmd_is_exist "$AUDIO_PLAYER" || fatal "audio_player_demo not found"
else
	cmd_is_exist "$MPP_TEST" || fatal "mpp_test not found"
fi
if [ "$MODE" = "mem" ] || [ "$MODE" = "leak" ]; then
	[ -e "$TEST_ROOT" ] || fatal "input not found: $TEST_ROOT"
else
	folder_is_exist "$TEST_ROOT" || fatal "input directory not found: $TEST_ROOT"
fi

trap 'rm -f "$STOP_FLAG"' EXIT
trap 'exit 130' INT TERM

BASE_TSV="$RUN_ROOT/base.tsv"
PERF_TSV="$RUN_ROOT/perf.tsv"
MEM_TSV="$RUN_ROOT/mem.tsv"
LEAK_TSV="$RUN_ROOT/leak.tsv"
AUDIO_TSV="$RUN_ROOT/audio.tsv"
REPORT_FILE="$RUN_ROOT/report.txt"
: > "$BASE_TSV"
: > "$PERF_TSV"
: > "$MEM_TSV"
: > "$LEAK_TSV"
: > "$AUDIO_TSV"
: > "$REPORT_FILE"

ABORT=0
ITERATIONS=0

TIMEOUT_CMD=""
if [ "$RUN_TIMEOUT" -gt 0 ] 2>/dev/null && command -v timeout >/dev/null 2>&1; then
	TIMEOUT_CMD="timeout $RUN_TIMEOUT"
fi

# ------------------------------------------------------- ref mapping ----
# Transforms are named after the reference generator
# (rotation_0/90/180/270, mirror_h/v, rotation_90/270_mirror_h).
# The reference generator applies mirror first, then rotation.
# The tables cover:
#   same/opposite test-vs-reference rotation direction,
#   MIRROR_ORDER=mirror_first (same order, RF tables) or
#   MIRROR_ORDER=rotate_first (opposite order, MF tables).
MAP_SAME_RF="0|none=rotation_0
0|h=mirror_h
0|v=mirror_v
0|hv=rotation_180
90|none=rotation_90
90|h=rotation_90_mirror_h
90|v=rotation_270_mirror_h
90|hv=rotation_270
180|none=rotation_180
180|h=mirror_v
180|v=mirror_h
180|hv=rotation_0
270|none=rotation_270
270|h=rotation_270_mirror_h
270|v=rotation_90_mirror_h
270|hv=rotation_90"

MAP_SAME_MF="0|none=rotation_0
0|h=mirror_h
0|v=mirror_v
0|hv=rotation_180
90|none=rotation_90
90|h=rotation_270_mirror_h
90|v=rotation_90_mirror_h
90|hv=rotation_270
180|none=rotation_180
180|h=mirror_v
180|v=mirror_h
180|hv=rotation_0
270|none=rotation_270
270|h=rotation_90_mirror_h
270|v=rotation_270_mirror_h
270|hv=rotation_90"

MAP_OPP_RF="0|none=rotation_0
0|h=mirror_h
0|v=mirror_v
0|hv=rotation_180
90|none=rotation_270
90|h=rotation_270_mirror_h
90|v=rotation_90_mirror_h
90|hv=rotation_90
180|none=rotation_180
180|h=mirror_v
180|v=mirror_h
180|hv=rotation_0
270|none=rotation_90
270|h=rotation_90_mirror_h
270|v=rotation_270_mirror_h
270|hv=rotation_270"

MAP_OPP_MF="0|none=rotation_0
0|h=mirror_h
0|v=mirror_v
0|hv=rotation_180
90|none=rotation_270
90|h=rotation_90_mirror_h
90|v=rotation_270_mirror_h
90|hv=rotation_90
180|none=rotation_180
180|h=mirror_v
180|v=mirror_h
180|hv=rotation_0
270|none=rotation_90
270|h=rotation_270_mirror_h
270|v=rotation_90_mirror_h
270|hv=rotation_270"

lookup_map()
{
	local table="$1"
	local key="$2"
	local item

	for item in $table; do
		case "$item" in
			"$key="*) echo "${item#*=}"; return 0 ;;
		esac
	done
	return 1
}

map_ref_dir()
{
	local rot=$1
	local mir=$2
	local table

	if [ "$TEST_ROT_DIR" = "$REF_ROT_DIR" ]; then
		if [ "$MIRROR_ORDER" = "mirror_first" ]; then
			table=$MAP_SAME_RF
		else
			table=$MAP_SAME_MF
		fi
	else
		if [ "$MIRROR_ORDER" = "mirror_first" ]; then
			table=$MAP_OPP_RF
		else
			table=$MAP_OPP_MF
		fi
	fi

	lookup_map "$table" "$rot|$mir"
}

mirror_opts()
{
	case "$1" in
		h)  echo "-p h" ;;
		v)  echo "-p v" ;;
		hv) echo "-p h -p v" ;;
		*)  echo "" ;;
	esac
}

# Shell globs only: the BusyBox find on some boards lacks
# -maxdepth / -print -quit / \( \) grouping.
list_files()
{
	local dir="$1" exts="$2"
	local f lower ext

	for f in "$dir"/*; do
		[ -e "$f" ] || [ -L "$f" ] || continue
		[ -f "$f" ] || [ -L "$f" ] || continue
		lower=$(basename "$f" | tr 'A-Z' 'a-z')
		ext=${lower##*.}
		[ "$ext" = "$lower" ] && continue
		case " $exts " in *" $ext "*) printf '%s\n' "$f" ;; esac
	done
}

list_stream_files() { list_files "$1" "m1v m2v m4v h264 264 mjpeg"; }
list_picture_files() { list_files "$1" "jpg jpeg png"; }

dir_has_streams()
{
	local f

	for f in "$1"/*; do
		[ -f "$f" ] || [ -L "$f" ] || continue
		return 0
	done
	return 1
}

# --------------------------------------------------------- base test ----
# One result row per file; $7 is an optional "seen" file to skip.
append_rows()
{
	local src="$1" list="$2" codec="$3" scen="$4"
	local st="$5" det="$6" seen="${7:-}"
	local f b

	"$list" "$src" > "$WORK_ROOT/files.$$"
	while IFS= read -r f; do
		b=$(basename "$f")
		if [ -n "$seen" ] && grep -Fqx "$b" "$seen" 2>/dev/null; then
			continue
		fi
		printf "      %-4s %-52s %s\n" "$st" "$b" "$det"
		printf '%s|%s|%s|%s|%s\n' "$codec" "$b" "$scen" "$st" "$det" >> "$BASE_TSV"
	done < "$WORK_ROOT/files.$$"
	rm -f "$WORK_ROOT/files.$$"
}

append_skip_rows()
{
	append_rows "$1" list_stream_files "$2" "$3" SKIP "reference missing"
}

parse_base_result()
{
	local result=$1
	local src=$2
	local codec=$3
	local scen=$4
	local seen="$WORK_ROOT/seen.$$"
	local line full b st det

	: > "$seen"
	echo "    per-stream results:"

	if [ -f "$result" ]; then
		while IFS= read -r line; do
			case "$line" in
				*": pass ("*)
					st=PASS; det=${line#*: pass } ;;
				*": fail ("*)
					st=FAIL; det=${line#*: fail } ;;
				*": not compare data"*)
					st=SKIP; det="no reference" ;;
				*)
					continue ;;
			esac
			full=${line%%:*}
			b=$(basename "$full")
			echo "$b" >> "$seen"
			printf "      %-4s %-52s %s\n" "$st" "$b" "$det"
			printf '%s|%s|%s|%s|%s\n' "$codec" "$b" "$scen" "$st" "$det" >> "$BASE_TSV"
		done < "$result"
	else
		pr_warn "    result.txt missing (decoder crashed?)"
	fi

	append_rows "$src" list_stream_files "$codec" "$scen" FAIL "no result" "$seen"
	rm -f "$seen"
}

run_base_one()
{
	local codec=$1
	local rot=$2
	local mir=$3
	local src="$BASE_DIR/$codec"
	local tdir="$src/"
	local refdir refpath run_dir tol mopt label cmd

	[ -d "$src" ] || return 0
	dir_has_streams "$src" || return 0
	stop_requested && { ABORT=1; return 1; }

	refdir=$(map_ref_dir "$rot" "$mir")
	[ -n "$refdir" ] || { pr_warn "no reference mapping for -r $rot $mir"; return 0; }
	refpath="$BASE_DIR/$refdir"
	# Some board mpp_test builds do not insert the '/' themselves; keep it
	# explicit so "-y .../rotation_270/" always resolves the .yuv files.
	refpath="${refpath%/}/"
	label="base $codec r${rot} m${mir} -> $refdir"

	if [ ! -d "$refpath" ]; then
		pr_warn "$label: reference dir missing: $refpath"
		append_skip_rows "$src" "$codec" "r${rot}_m${mir}"
		return 0
	fi

	run_dir="$RUN_ROOT/run_${codec}_${rot}_${mir}"
	rm -rf "$run_dir"
	mkdir -p "$run_dir" || return 0

	tol=""
	case "$codec" in
		MPEG1|MPEG2|MPEG4|MPEG12) tol="${TOL:-4}" ;;
		H264|MJPEG)               tol="${TOL:-}" ;;
	esac
	if [ -n "$tol" ]; then
		tol="-e $tol"
	fi
	mopt=$(mirror_opts "$mir")

	itestsuite_setup "$label"
	# mpp_test's read_dir() concatenates path + name without a separator
	cmd="cd '$run_dir' && $TIMEOUT_CMD '$MPP_TEST' -t '$tdir' -c $tol -y '$refpath' -r $rot $mopt > run.log 2>&1"
	itestcase_run "$cmd"
	itestcase_assert_ok "mpp_test failed: $label"

	parse_base_result "$run_dir/result.txt" "$src" "$codec" "r${rot}_m${mir}"
	return 0
}

# All 16 rotation/mirror combinations; streams and pictures share it.
SCENARIOS_ALL="0|none
90|none
180|none
270|none
0|h
0|v
0|hv
90|h
90|v
90|hv
180|h
180|v
180|hv
270|h
270|v
270|hv"

# PERF_SCENARIOS accepts a whitespace-separated "rot|mirror" list or "all".
# Only multi-scenario runs tag stream names with their scenario.
# Validate and normalize a "rot|mirror" list (or "all"); sets SCEN_LIST
# and SCEN_COUNT.
normalize_scenarios()
{
	local list=$1 label=$2 scen rot mir norm count

	case "$list" in
		all|ALL|All) list=$SCENARIOS_ALL ;;
	esac

	norm=""
	count=0
	for scen in $list; do
		rot=${scen%%|*}
		mir=${scen#*|}
		case "$rot" in
			0|90|180|270) ;;
			*) echo "ERROR: bad $label item '$scen' (rot must be 0/90/180/270)"
			   exit 1 ;;
		esac
		case "$mir" in
			none|h|v|hv) ;;
			*) echo "ERROR: bad $label item '$scen' (mirror must be none/h/v/hv)"
			   exit 1 ;;
		esac
		norm="$norm${norm:+ }$scen"
		count=$((count + 1))
	done
	[ "$count" -gt 0 ] || {
		echo "ERROR: $label is empty"
		exit 1
	}

	SCEN_LIST=$norm
	SCEN_COUNT=$count
}

expand_perf_scenarios()
{
	normalize_scenarios "$PERF_SCENARIOS" PERF_SCENARIOS
	PERF_SCENARIOS=$SCEN_LIST
	if [ "$SCEN_COUNT" -gt 1 ]; then
		PERF_MULTI_SCEN=1
		PERF_CONSOLE_NAMEW=60
		PERF_REPORT_NAMEW=58
	else
		PERF_MULTI_SCEN=0
		PERF_CONSOLE_NAMEW=52
		PERF_REPORT_NAMEW=50
	fi
}

expand_mem_scenarios()
{
	normalize_scenarios "$MEM_SCENARIOS" MEM_SCENARIOS
	MEM_SCENARIOS=$SCEN_LIST
}

expand_leak_scenarios()
{
	normalize_scenarios "$LEAK_SCENARIOS" LEAK_SCENARIOS
	LEAK_SCENARIOS=$SCEN_LIST
	LEAK_MULTI_SCEN=0
	[ "$SCEN_COUNT" -gt 1 ] && LEAK_MULTI_SCEN=1
}

[ "$MODE" = "perf" ] && expand_perf_scenarios
[ "$MODE" = "mem" ] && expand_mem_scenarios
[ "$MODE" = "leak" ] && expand_leak_scenarios

# Tag a stream name with its "rot|mirror" when several scenarios run.
tagged_name()
{
	if [ "$3" = "1" ]; then
		printf '%s[%s]' "$1" "$2"
	else
		printf '%s' "$1"
	fi
}

run_base_all()
{
	local rot mir codec scen

	ABORT=0
	for scen in $SCENARIOS_ALL; do
		rot=${scen%%|*}
		mir=${scen#*|}
		[ -z "$rot" ] && continue
		stop_requested && { ABORT=1; break; }
		for codec in $CODEC_DIRS; do
			run_base_one "$codec" "$rot" "$mir"
			if [ "$ABORT" = "1" ]; then break; fi
		done
		[ "$ABORT" = "1" ] && break
	done
}

# ------------------------------------------------------ picture test ----
# pic_test -t prints one line per picture, e.g.
#   [  1/ 27] name.png  1080x1920  YUV420P  stride=1088 compare OK
# Pictures reuse the stream scenario mapping; PIC-PNG has no rotator and
# always runs 0|none.

# pic_test mirror: -l 1/2/3 (mpp_test uses -p).
pic_mirror_opts()
{
	case "$1" in
		h)  echo "-l 1" ;;
		v)  echo "-l 2" ;;
		hv) echo "-l 3" ;;
		*)  echo "" ;;
	esac
}

parse_pic_result()
{
	local log="$1" src="$2" codec="$3" scen="$4"
	local line rest name st det
	local seen="$WORK_ROOT/pic_seen.$$"

	: > "$seen"
	echo "    per-picture results:"
	[ -f "$log" ] && grep '^\[' "$log" 2>/dev/null | while IFS= read -r line; do
		case "$line" in
			*" compare OK")       st=PASS; det="match" ;;
			*" FAIL (compare)")   st=FAIL; det="compare" ;;
			*" FAIL")             st=FAIL; det="decode" ;;
			*) continue ;;
		esac
		rest=${line#*] }
		name=${rest%% *}
		[ -n "$name" ] || continue
		echo "$name" >> "$seen"
		printf "      %-4s %-52s %s\n" "$st" "$name" "$det"
		printf '%s|%s|%s|%s|%s\n' "$codec" "$name" "$scen" "$st" "$det" >> "$BASE_TSV"
	done

	# A crashed or unsupported file leaves no per-picture line.
	append_rows "$src" list_picture_files "$codec" "$scen" FAIL "no result" "$seen"
	rm -f "$seen"
}

run_pic_one()
{
	local codec="$1" rot="$2" mir="$3"
	local src="$BASE_DIR/$codec"
	local scen="r${rot}_m${mir}"
	local refdir refpath run_dir fmt tol mopt label cmd

	[ -d "$src" ] || return 0
	stop_requested && { ABORT=1; return 1; }

	cmd_is_exist "$PIC_TEST" || { pr_warn "pic_test not found, skip $codec"; return 0; }

	refdir=$(map_ref_dir "$rot" "$mir")
	[ -n "$refdir" ] || { pr_warn "no reference mapping for -r $rot $mir"; return 0; }
	refpath="$BASE_DIR/$refdir/"
	if [ ! -d "$refpath" ]; then
		pr_warn "pic $codec $scen: reference dir missing: $refpath"
		append_rows "$src" list_picture_files "$codec" "$scen" SKIP "reference missing"
		return 0
	fi

	run_dir="$RUN_ROOT/pic_${codec}_${rot}_${mir}"
	rm -rf "$run_dir"
	mkdir -p "$run_dir" || return 0

	fmt=""
	case "$codec" in
		PIC-JPEG) [ -n "$PIC_FMT_JPEG" ] && fmt="-f $PIC_FMT_JPEG" ;;
		PIC-PNG)  [ -n "$PIC_FMT_PNG" ]  && fmt="-f $PIC_FMT_PNG" ;;
	esac
	tol=""
	[ -n "$PIC_TOL" ] && tol="-e $PIC_TOL"
	mopt=$(pic_mirror_opts "$mir")

	label="base $codec r${rot} m${mir} -> $refdir"
	itestsuite_setup "$label"
	cmd="cd '$run_dir' && $TIMEOUT_CMD '$PIC_TEST' -t '$src/' -c -y '$refpath' -r $rot $mopt $fmt $tol > run.log 2>&1"
	itestcase_run "$cmd"
	itestcase_assert_ok "pic_test failed: $label"

	parse_pic_result "$run_dir/run.log" "$src" "$codec" "$scen"
}

run_pic_all()
{
	local codec scen rot mir

	for codec in $PIC_DIRS; do
		stop_requested && { ABORT=1; break; }
		for scen in ${PIC_SCENARIOS:-$SCENARIOS_ALL}; do
			rot=${scen%%|*}
			mir=${scen#*|}
			[ -n "$rot" ] || continue
			# PNG has no rotator: run only 0|none.
			if [ "$codec" = "PIC-PNG" ] &&
			   { [ "$rot" != "0" ] || [ "$mir" != "none" ]; }; then
				continue
			fi
			run_pic_one "$codec" "$rot" "$mir"
			[ "$ABORT" = "1" ] && break
		done
		[ "$ABORT" = "1" ] && break
	done
}

# --------------------------------------------------------- perf test ----
parse_perf_result()
{
	local log=$1
	local src=$2
	local codec=$3
	local scen=$4
	local scen_key="${scen%%|*}/${scen#*|}"
	local line name disp frames fps sec dec avg dec_s b f
	local namew=$PERF_CONSOLE_NAMEW
	local seen="$WORK_ROOT/perf_seen.$$"

	: > "$seen"
	echo "    per-stream decode speed:"

	if [ -f "$log" ]; then
		sed -n '/per-file average decode speed:/,/^result:/p' "$log" | \
		while IFS= read -r line; do
			case "$line" in
				*" frames "*" fps "*) ;;
				*) continue ;;
			esac

			name=$(printf '%s\n' "$line" | sed -n 's/^  \(.*\)  *[0-9][0-9]* frames .*/\1/p')
			frames=$(printf '%s\n' "$line" | sed -n 's/.* \([0-9][0-9]*\) frames .*/\1/p')
			fps=$(printf '%s\n' "$line" | sed -n 's/.* frames  *\([0-9.][0-9.]*\) fps .*/\1/p')
			sec=$(printf '%s\n' "$line" | sed -n 's/.* fps  *\([0-9.][0-9.]*\) s .*/\1/p')
			dec=$(printf '%s\n' "$line" | sed -n 's/.* s  *\([0-9.][0-9.]*\) ms .*/\1/p')
			name=$(printf '%s' "$name" | sed 's/ *$//')
			[ -n "$dec" ] || dec=-1

			[ -z "$name" ] && continue
			[ -z "$frames" ] && continue
			[ -z "$fps" ] && continue
			[ -z "$sec" ] && continue

			avg=$(awk -v f="$frames" -v s="$sec" \
				'BEGIN { if (f + 0 > 0) printf "%.3f", s * 1000 / f; else print "n/a" }')
			dec_s=$dec
			[ "$dec" = "-1" ] && dec_s="n/a"
			disp=$(tagged_name "$name" "$scen" "$PERF_MULTI_SCEN")
			printf "      %-*s %7s frames %9s fps %10s ms/frame %10s dec-ms\n" \
				"$namew" "$disp" "$frames" "$fps" "$avg" "$dec_s"
			printf '%s|%s|%s|%s|%s|%s|%s\n' \
				"$codec" "$name" "$scen_key" "$frames" "$fps" "$sec" \
				"$dec" >> "$PERF_TSV"
			echo "$name" >> "$seen"
		done
	else
		pr_warn "    run.log missing"
	fi

	list_stream_files "$src" > "$WORK_ROOT/files.$$"
	while IFS= read -r f; do
		b=$(basename "$f")
		if ! grep -Fqx "$b" "$seen" 2>/dev/null; then
			disp=$(tagged_name "$b" "$scen" "$PERF_MULTI_SCEN")
			printf "      %-*s %7s frames %9s fps %10s ms/frame %10s dec-ms\n" \
				"$namew" "$disp" "0" "n/a" "n/a" "n/a"
			printf '%s|%s|%s|%s|%s|%s|%s\n' \
				"$codec" "$b" "$scen_key" "0" "0" "0" "-1" >> "$PERF_TSV"
		fi
	done < "$WORK_ROOT/files.$$"
	rm -f "$WORK_ROOT/files.$$" "$seen"
}

run_perf_one()
{
	local codec=$1
	local rot=$2
	local mir=$3
	local run=$4
	local src="$TEST_ROOT/$codec"
	local tdir="$src/"
	local run_dir mopt label cmd

	[ -d "$src" ] || return 0
	dir_has_streams "$src" || return 0
	stop_requested && { ABORT=1; return 1; }

	run_dir="$RUN_ROOT/perf_${codec}_${rot}_${mir}_r${run}"
	rm -rf "$run_dir"
	mkdir -p "$run_dir" || return 0

	mopt=$(mirror_opts "$mir")
	label="perf $codec r${rot} m${mir} run ${run}/${PERF_RUNS}"

	itestsuite_setup "$label"
	# mpp_test's read_dir() concatenates path + name without a separator
	cmd="cd '$run_dir' && $TIMEOUT_CMD '$MPP_TEST' -t '$tdir' -r $rot $mopt > run.log 2>&1"
	itestcase_run "$cmd"
	itestcase_assert_ok "mpp_test failed: $label"

	parse_perf_result "$run_dir/run.log" "$src" "$codec" "$rot|$mir"
	return 0
}

# The MPP heap counters live in debugfs; mount it once so mem stats have
# data.  Not fatal: the report then shows n/a.
mpp_heap_probe()
{
	[ -r /sys/kernel/debug/mpp/used ] && return 0
	mkdir -p /sys/kernel/debug 2>/dev/null
	mount -t debugfs none /sys/kernel/debug 2>/dev/null
	[ -r /sys/kernel/debug/mpp/used ] && return 0

	pr_warn "MPP heap debugfs not available, memory stats will be n/a"
	return 1
}

run_perf_all()
{
	local rot mir codec scen run

	ABORT=0
	for scen in $PERF_SCENARIOS; do
		rot=${scen%%|*}
		mir=${scen#*|}
		[ -n "$rot" ] || continue
		stop_requested && { ABORT=1; break; }
		for codec in $CODEC_DIRS; do
			run=1
			while [ "$run" -le "$PERF_RUNS" ]; do
				run_perf_one "$codec" "$rot" "$mir" "$run"
				[ "$ABORT" = "1" ] && break
				run=$((run + 1))
			done
			[ "$ABORT" = "1" ] && break
		done
		[ "$ABORT" = "1" ] && break
	done
}

# ---------------------------------------------------------- mem test ----
mem_codec_for()
{
	case "$1" in
		*.h264|*.264)         echo H264 ;;
		*.jpg|*.jpeg|*.mjpeg) echo MJPEG ;;
		*.png)                echo PNG ;;
		*.m1v)                echo MPEG1 ;;
		*.m2v)                echo MPEG2 ;;
		*.m4v|*.mp4v)         echo MPEG4 ;;
		*)                    echo FILE ;;
	esac
}

mem_collect_targets()
{
	local codec src file

	if [ -f "$TEST_ROOT" ]; then
		printf '%s|%s\n' "$(mem_codec_for "$TEST_ROOT")" "$TEST_ROOT"
		return
	fi
	if dir_has_streams "$TEST_ROOT"; then
		list_stream_files "$TEST_ROOT" | while IFS= read -r file; do
			printf '%s|%s\n' "$(mem_codec_for "$file")" "$file"
		done
		return
	fi
	for codec in $CODEC_DIRS; do
		src="$TEST_ROOT/$codec"
		[ -d "$src" ] || continue
		list_stream_files "$src" | while IFS= read -r file; do
			printf '%s|%s\n' "$codec" "$file"
		done
	done
}

mem_run_one()
{
	local codec=$1 file=$2 rot=$3 mir=$4
	local b mopt peak_kb run_dir label cmd

	b=$(basename "$file")
	run_dir="$RUN_ROOT/mem_${codec}_${rot}_${mir}_${b}"
	rm -rf "$run_dir"
	mkdir -p "$run_dir" || return 0

	mopt=$(mirror_opts "$mir")
	label="mem $codec $b r${rot} m${mir}"
	cmd="cd '$run_dir' && MPP_TEST_STATS=1 $TIMEOUT_CMD '$MPP_TEST' -i '$file' -r $rot $mopt > run.log 2>&1"
	itestsuite_setup "$label"
	itestcase_run "$cmd"
	itestcase_assert_ok "mpp_test failed: $label"

	peak_kb=$(awk -F'|' -v name="$b" '
		$1 == "STAT" && $2 == name { peak = $4 }
		END { print (peak == "" ? -1 : peak) }' "$run_dir/run.log" 2>/dev/null)
	[ -n "$peak_kb" ] || peak_kb=-1

	if [ "$peak_kb" -ge 0 ]; then
		printf "      %-6s %-50s %3s|%-6s %8.2f MB\n" \
			"$codec" "$b" "$rot" "$mir" \
			"$(awk -v k="$peak_kb" 'BEGIN { printf "%.2f", k / 1024 }')"
	else
		printf "      %-6s %-50s %3s|%-6s %8s MB\n" \
			"$codec" "$b" "$rot" "$mir" "n/a"
	fi
	printf '%s|%s|%s|%s|%s\n' \
		"$codec" "$b" "$rot" "$mir" "$peak_kb" >> "$MEM_TSV"
}

run_mem_all()
{
	local codec file scen rot mir

	ABORT=0
	mpp_heap_probe
	mem_collect_targets > "$WORK_ROOT/mem_targets.$$"
	while IFS='|' read -r codec file; do
		[ -n "$codec" ] || continue
		stop_requested && { ABORT=1; break; }
		for scen in $MEM_SCENARIOS; do
			rot=${scen%%|*}
			mir=${scen#*|}
			mem_run_one "$codec" "$file" "$rot" "$mir"
			[ "$ABORT" = "1" ] && break
		done
		[ "$ABORT" = "1" ] && break
	done < "$WORK_ROOT/mem_targets.$$"
	rm -f "$WORK_ROOT/mem_targets.$$"
}

# --------------------------------------------------------- leak test ----
# $1 log, $2 stream, $3 scenario "rot|mirror", $4 mpp_test exit status
leak_check()
{
	local log=$1 name=$2 scen=$3 rc=$4
	local scen_key="${scen%%|*}/${scen#*|}"
	local stats iters start last growth retain
	local rss_start rss_last rss_growth rss_retain hwm
	local result old_ifs disp
	local start_d last_d growth_d retain_d
	local rss_start_d rss_last_d rss_growth_d rss_retain_d hwm_d

	stats=$(awk -F'|' -v name="$name" -v warmup="$LEAK_WARMUP" '
		$1 == "STAT" && $2 == name && $5 >= 0 {
			n++
			if (n == 1) {
				base = $3
				rss_base = $6
			}
			end[n] = $5
			rss[n] = $7
			hwm = $8
		}
		END {
			if (n == 0) {
				print "0|-1|-1|-1|-1|-1|-1|-1|-1|-1"
			} else {
				w = int(n / 4)
				if (w > warmup) w = warmup
				if (w < 1) w = 1
				printf "%d|%d|%d|%d|%d|%d|%d|%d|%d|%d\n", \
					n, end[w], end[n], end[n] - end[w], \
					end[1] - base, rss[w], rss[n], \
					rss[n] - rss[w], rss[1] - rss_base, hwm
			}
		}' "$log" 2>/dev/null)
	[ -n "$stats" ] || stats="0|-1|-1|-1|-1|-1|-1|-1|-1|-1"

	old_ifs=$IFS
	IFS='|'
	set -- $stats
	IFS=$old_ifs
	iters=$1
	start=$2
	last=$3
	growth=$4
	retain=$5
	rss_start=$6
	rss_last=$7
	rss_growth=$8
	rss_retain=$9
	hwm=${10}

	result="FAIL"
	if [ "$rc" -eq 0 ] && [ "$iters" -ge 2 ] &&
	   [ "$start" -ge 0 ] && [ "$growth" -le "$LEAK_KB" ] &&
	   [ "$rss_start" -ge 0 ] && [ "$rss_last" -ge 0 ] &&
	   [ "$rss_growth" -le "$RSS_LEAK_KB" ]; then
		result="PASS"
	fi

	disp=$(tagged_name "$name" "$scen" "$LEAK_MULTI_SCEN")
	start_d=$start
	last_d=$last
	growth_d=$growth
	retain_d=$retain
	[ "$start" -ge 0 ] || {
		start_d=n/a; last_d=n/a; growth_d=n/a; retain_d=n/a
	}
	rss_start_d=$rss_start
	rss_last_d=$rss_last
	rss_growth_d=$rss_growth
	rss_retain_d=$rss_retain
	hwm_d=$hwm
	[ "$rss_start" -ge 0 ] || {
		rss_start_d=n/a; rss_last_d=n/a; rss_growth_d=n/a
		rss_retain_d=n/a; hwm_d=n/a
	}

	printf "      MPP  %-60s %6s iters  retain %8s  start %8s  last %8s  growth %8s  %s\n" \
		"$disp" "$iters" "$retain_d" "$start_d" "$last_d" "$growth_d" "$result"
	printf "      RSS  %-60s %6s iters  retain %8s  start %8s  last %8s  growth %8s  hwm %8s  %s\n" \
		"$disp" "$iters" "$rss_retain_d" "$rss_start_d" "$rss_last_d" \
		"$rss_growth_d" "$hwm_d" "$result"
	printf '%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s|%s\n' \
		"$name" "$scen_key" "$iters" "$start" "$last" "$growth" "$retain" \
		"$rss_start" "$rss_last" "$rss_growth" "$rss_retain" "$hwm" \
		"$result" >> "$LEAK_TSV"

	[ "$result" = "PASS" ]
}

leak_run_one()
{
	local codec=$1 file=$2 rot=$3 mir=$4 scen=$5
	local b mopt run_dir label cmd rc

	b=$(basename "$file")
	run_dir="$RUN_ROOT/leak_${codec}_${rot}_${mir}_${b}"
	rm -rf "$run_dir"
	mkdir -p "$run_dir" || return 0

	mopt=$(mirror_opts "$mir")
	label="leak $codec $b r${rot} m${mir} loop $LEAK_LOOP"
	cmd="cd '$run_dir' && MPP_TEST_STATS=1 $TIMEOUT_CMD '$MPP_TEST' -i '$file' -l $LEAK_LOOP -r $rot $mopt > run.log 2>&1"
	itestsuite_setup "$label"
	itestcase_run "$cmd"
	rc=$?
	leak_check "$run_dir/run.log" "$b" "$scen" "$rc"
	itestcase_assert_ok "leak test failed: $label"
}

leak_run_dir()
{
	local codec=$1 dir=$2 rot=$3 mir=$4 scen=$5 file

	list_stream_files "$dir" > "$WORK_ROOT/leak_files.$$"
	while IFS= read -r file; do
		stop_requested && { ABORT=1; break; }
		leak_run_one "$codec" "$file" "$rot" "$mir" "$scen"
	done < "$WORK_ROOT/leak_files.$$"
	rm -f "$WORK_ROOT/leak_files.$$"
}

leak_run_targets()
{
	local rot=$1 mir=$2 scen=$3 codec src

	if [ -f "$TEST_ROOT" ]; then
		leak_run_one "FILE" "$TEST_ROOT" "$rot" "$mir" "$scen"
		return
	fi
	if dir_has_streams "$TEST_ROOT"; then
		leak_run_dir "$(basename "$TEST_ROOT")" "$TEST_ROOT" \
			     "$rot" "$mir" "$scen"
		return
	fi
	for codec in $CODEC_DIRS; do
		src="$TEST_ROOT/$codec"
		[ -d "$src" ] || continue
		leak_run_dir "$codec" "$src" "$rot" "$mir" "$scen"
		[ "$ABORT" = "1" ] && break
	done
}

run_leak_all()
{
	local scen rot mir

	ABORT=0
	mpp_heap_probe
	for scen in $LEAK_SCENARIOS; do
		rot=${scen%%|*}
		mir=${scen#*|}
		[ -n "$rot" ] || continue
		stop_requested && { ABORT=1; break; }
		leak_run_targets "$rot" "$mir" "$scen"
		[ "$ABORT" = "1" ] && break
	done
}

# --------------------------------------------------------- audio test ----
parse_audio_result()
{
	local log=$1
	local codec=$2
	local line status rest path detail b
	local tmp="$WORK_ROOT/audio_result.$$"

	echo "    per-stream results:"
	grep -E '^(PASS|FAIL|SKIP) ' "$log" 2>/dev/null > "$tmp"

	if [ -s "$tmp" ]; then
		while IFS= read -r line; do
			status=${line%% *}
			rest=${line#* }
			path=${rest%% (*}
			detail=""
			case "$rest" in
				*" ("*")")
					detail=${rest#* (}
					detail=${detail%)}
					;;
			esac
			b=$(basename "$path")
			printf "      %-4s %-52s %s\n" "$status" "$b" "$detail"
			printf '%s|%s|%s|%s\n' "$codec" "$b" "$status" "$detail" >> "$AUDIO_TSV"
		done < "$tmp"
	else
		pr_warn "    no per-file result in $log"
		printf '%s|%s|%s|%s\n' "$codec" "(none)" "FAIL" "no result" >> "$AUDIO_TSV"
	fi
	rm -f "$tmp"
}

run_audio_one()
{
	local codec=$1
	local src="$BASE_DIR/$codec"
	local run_dir cmd

	if [ ! -d "$src" ]; then
		pr_warn "audio dir missing: $src"
		printf '%s|%s|%s|%s\n' "$codec" "(dir)" "SKIP" "missing" >> "$AUDIO_TSV"
		return 0
	fi
	if ! dir_has_streams "$src"; then
		pr_warn "audio dir empty: $src"
		printf '%s|%s|%s|%s\n' "$codec" "(empty)" "SKIP" "no files" >> "$AUDIO_TSV"
		return 0
	fi
	stop_requested && { ABORT=1; return 1; }

	run_dir="$RUN_ROOT/audio_${codec}"
	rm -rf "$run_dir"
	mkdir -p "$run_dir" || return 0

	itestsuite_setup "audio $codec"
	cmd="cd '$run_dir' && $TIMEOUT_CMD '$AUDIO_PLAYER' -t '$src/' > run.log 2>&1"
	itestcase_run "$cmd"
	itestcase_assert_ok "audio_player_demo failed: $codec"

	parse_audio_result "$run_dir/run.log" "$codec"
	return 0
}

run_audio_all()
{
	local codec

	ABORT=0
	for codec in $AUDIO_DIRS; do
		stop_requested && { ABORT=1; break; }
		run_audio_one "$codec"
		[ "$ABORT" = "1" ] && break
	done
}

# ------------------------------------------------------------ report ----
emit_mapping_table()
{
	local rot mir scen

	echo "  Scenario -> reference YUV:"
	for scen in $SCENARIOS_ALL; do
		rot=${scen%%|*}
		mir=${scen#*|}
		[ -z "$rot" ] && continue
		printf "    -r %-3s %-4s -> %s\n" "$rot" "$mir" "$(map_ref_dir "$rot" "$mir")"
	done
}

emit_base_report()
{
	local rot mir

	{
		echo "==============================================================================================="
		echo "                      Decoder Functional Test Report (base)"
		echo "==============================================================================================="
		printf "  Input dir   : %s\n" "$BASE_DIR"
		printf "  Log dir     : %s\n" "$LOG_DIR"
		printf "  Run dirs    : %s\n" "$RUN_ROOT"
		printf "  Iterations  : %d\n" "$ITERATIONS"
		printf "  Mapping     : TEST_ROT_DIR=%s REF_ROT_DIR=%s MIRROR_ORDER=%s\n" \
			"$TEST_ROT_DIR" "$REF_ROT_DIR" "$MIRROR_ORDER"
		if [ -n "$TOL" ]; then
			printf "  Tolerance   : all codecs -e %s\n" "$TOL"
		else
			printf "  Tolerance   : MPEG1/2/4 -e 4, H264/MJPEG default\n"
		fi
		printf "  Pictures    : %s scenarios=%s (JPEG fmt: %s, PNG fmt: %s, tol: %s)\n" \
			"$PIC_DIRS" "${PIC_SCENARIOS:-same as streams}" \
			"${PIC_FMT_JPEG:-default}" "${PIC_FMT_PNG:-default}" \
			"${PIC_TOL:-default}"
		echo "-----------------------------------------------------------------------------------------------"
		emit_mapping_table
		echo "  Pictures use the mapping above; PIC-PNG runs only 0|none (no rotator)."
		echo "-----------------------------------------------------------------------------------------------"
		echo "  Per-stream results (all scenarios/iterations):"
		printf "  %-6s %-50s %-6s %-6s %-6s %-6s %s\n" \
			"Codec" "Stream" "Status" "Pass" "Fail" "Skip" "Failed scenarios"
		awk -F'|' '
			{ k=$1"|"$2; total[k]++
			  if ($4=="PASS") p[k]++
			  else if ($4=="FAIL") { f[k]++; fs[k]=fs[k] (fs[k]?", ":"") $3 }
			  else s[k]++ }
			END {
			  for (k in total) {
			    split(k,a,"|")
			    st=(f[k]>0?"FAIL":(p[k]>0?"PASS":"SKIP"))
			    printf "  %-6s %-50s %-6s %-6d %-6d %-6d %s\n", a[1], a[2], st, p[k], f[k], s[k], fs[k]
			  }
			}' "$BASE_TSV" | sort
		echo "-----------------------------------------------------------------------------------------------"
		echo "  Per-scenario summary:"
		printf "  %-12s %-6s %-6s %-6s\n" "Scenario" "Pass" "Fail" "Skip"
		awk -F'|' '
			{ k=$3; total[k]++
			  if ($4=="PASS") p[k]++
			  else if ($4=="FAIL") f[k]++
			  else s[k]++ }
			END {
			  for (k in total) printf "  %-12s %-6d %-6d %-6d\n", k, p[k], f[k], s[k]
			}' "$BASE_TSV" | sort
		echo "-----------------------------------------------------------------------------------------------"
		echo "  Totals:"
		awk -F'|' '
			{ n++
			  if ($4=="PASS") p++
			  else if ($4=="FAIL") f++
			  else s++ }
			END { printf "  checks: %d, pass: %d, fail: %d, skip: %d\n", n, p, f, s }' \
			"$BASE_TSV"
		echo "==============================================================================================="
	} > "$REPORT_FILE"
}

emit_perf_report()
{
	local namew=$PERF_REPORT_NAMEW

	{
		echo "==============================================================================================="
		echo "                      Decoder Performance Test Report (perf)"
		echo "==============================================================================================="
		printf "  Input dir   : %s\n" "$TEST_ROOT"
		printf "  Log dir     : %s\n" "$LOG_DIR"
		printf "  Run dirs    : %s\n" "$RUN_ROOT"
		printf "  Iterations  : %d\n" "$ITERATIONS"
		printf "  Scenarios   : %s\n" "$PERF_SCENARIOS"
		printf "  Runs        : %d\n" "$PERF_RUNS"
		echo "  avg ms/frame = end-to-end seconds*1000/frames"
		echo "  dec ms/frame = mpp_decoder_decode() time / decoded frames"
		echo "-----------------------------------------------------------------------------------------------"
		printf "  %-6s %-*s %-6s %-9s %-10s %-13s %s\n" \
			"Codec" "$namew" "Stream" "Runs" "Frames" "FPS" \
			"avg ms/frame" "dec ms/frame"
		awk -F'|' -v multi="$PERF_MULTI_SCEN" '
			{ k=$1"|"$2"|"$3; frames[k]+=$4; sec[k]+=$6
			  if ($7>=0) { decs[k]+=$7; decn[k]++ }
			  runs[k]++ }
			END {
			  fmt=(multi ? "  %-6s %-58s %-6d %-9d %-10.2f %-13.3f %s\n" \
			             : "  %-6s %-50s %-6d %-9d %-10.2f %-13.3f %s\n")
			  for (k in runs) {
			    split(k,a,"|")
			    disp=a[2]
			    if (multi) { s=a[3]; gsub("/", "|", s); disp=disp "[" s "]" }
			    fps=(sec[k]>0?frames[k]/sec[k]:0)
			    ms=(frames[k]>0?sec[k]*1000/frames[k]:0)
			    dec=(decn[k]>0?decs[k]/decn[k]:-1)
			    printf fmt, a[1], disp, runs[k], frames[k], fps, ms, \
			           (dec>=0?sprintf("%.3f",dec):"n/a")
			  }
			}' "$PERF_TSV" | sort
		echo "-----------------------------------------------------------------------------------------------"
	} > "$REPORT_FILE"
}

emit_mem_report()
{
	{
		echo "==============================================================================================="
		echo "                      Decoder Memory Test Report (mem)"
		echo "==============================================================================================="
		printf "  Input dir   : %s\n" "$TEST_ROOT"
		printf "  Log dir     : %s\n" "$LOG_DIR"
		printf "  Run dirs    : %s\n" "$RUN_ROOT"
		printf "  Iterations  : %d\n" "$ITERATIONS"
		printf "  Scenarios   : %s\n" "$MEM_SCENARIOS"
		echo "  peak = max MPP heap (video buffers) during decode"
		echo "-----------------------------------------------------------------------------------------------"
		printf "  %-6s %-50s %-10s %s\n" "Codec" "Stream" "Scenario" "peak(MB)"
		awk -F'|' '
			{ printf "  %-6s %-50s %3s|%-6s %s\n", $1, $2, $3, $4,
			         ($5 >= 0 ? sprintf("%.2f", $5 / 1024) : "n/a") }
		' "$MEM_TSV"
		echo "==============================================================================================="
	} > "$REPORT_FILE"
}

emit_leak_report()
{
	local warm=$LEAK_WARMUP

	[ "$warm" -gt "$((LEAK_LOOP / 4))" ] && warm=$((LEAK_LOOP / 4))
	[ "$warm" -lt 1 ] && warm=1

	{
		echo "==============================================================================================="
		echo "                      Decoder Memory Leak Test Report (leak)"
		echo "==============================================================================================="
		printf "  Input dir   : %s\n" "$TEST_ROOT"
		printf "  Log dir     : %s\n" "$LOG_DIR"
		printf "  Run dirs    : %s\n" "$RUN_ROOT"
		printf "  Iterations  : %d\n" "$ITERATIONS"
		printf "  Scenarios   : %s\n" "$LEAK_SCENARIOS"
		printf "  Loop        : %d\n" "$LEAK_LOOP"
		printf "  Threshold   : growth > %d KB (MPP) / %d KB (RSS) fails\n" \
			"$LEAK_KB" "$RSS_LEAK_KB"
		printf "  Warm-up     : first %d iteration(s) skipped\n" "$warm"
		echo "  retain      = heap after first destroy - before first create"
		echo "  start/last  = heap after destroy of warm-up / N"
		echo "  growth      = last - start; Result = MPP + RSS combined"
		echo "-----------------------------------------------------------------------------------------------"
		echo "  MPP heap:"
		printf "  %-60s %-6s %-10s %-10s %-10s %-11s %s\n" \
			"Stream" "Iters" "retain(KB)" "start(KB)" "last(KB)" "growth(KB)" "Result"
		awk -F'|' -v multi="$LEAK_MULTI_SCEN" '
			{ disp=$1
			  if (multi) { s=$2; gsub("/", "|", s); disp=disp "[" s "]" }
			  printf "  %-60s %-6d %-10s %-10s %-10s %-11s %s\n", \
			         disp, $3,
			         ($4 >= 0 ? sprintf("%.0f", $7) : "n/a"),
			         ($4 >= 0 ? sprintf("%.0f", $4) : "n/a"),
			         ($5 >= 0 ? sprintf("%.0f", $5) : "n/a"),
			         ($4 >= 0 ? sprintf("%.0f", $6) : "n/a"), $13 }
		' "$LEAK_TSV" | sort
		echo "-----------------------------------------------------------------------------------------------"
		echo "  Process memory (/proc/self/status):"
		printf "  %-60s %-6s %-11s %-10s %-10s %-11s %-9s %s\n" \
			"Stream" "Iters" "retain(KB)" "start(KB)" "last(KB)" "growth(KB)" "hwm(KB)" "Result"
		awk -F'|' -v multi="$LEAK_MULTI_SCEN" '
			{ disp=$1
			  if (multi) { s=$2; gsub("/", "|", s); disp=disp "[" s "]" }
			  printf "  %-60s %-6d %-11s %-10s %-10s %-11s %-9s %s\n", \
			         disp, $3,
			         ($8 >= 0 ? sprintf("%.0f", $11) : "n/a"),
			         ($8 >= 0 ? sprintf("%.0f", $8) : "n/a"),
			         ($9 >= 0 ? sprintf("%.0f", $9) : "n/a"),
			         ($8 >= 0 ? sprintf("%.0f", $10) : "n/a"),
			         ($12 >= 0 ? sprintf("%.0f", $12) : "n/a"), $13 }
		' "$LEAK_TSV" | sort
		echo "-----------------------------------------------------------------------------------------------"
		awk -F'|' '
			{ n++; if ($13 == "PASS") p++; else f++ }
			END { printf "  streams: %d, pass: %d, fail: %d\n", n, p, f }' \
			"$LEAK_TSV"
		echo "==============================================================================================="
	} > "$REPORT_FILE"
}

emit_audio_report()
{
	{
		echo "==============================================================================================="
		echo "                      Audio Decoder Test Report (audio)"
		echo "==============================================================================================="
		printf "  Input dir   : %s\n" "$BASE_DIR"
		printf "  Log dir     : %s\n" "$LOG_DIR"
		printf "  Run dirs    : %s\n" "$RUN_ROOT"
		printf "  Iterations  : %d\n" "$ITERATIONS"
		printf "  Audio dirs  : %s\n" "$AUDIO_DIRS"
		printf "  Player      : %s -t\n" "$AUDIO_PLAYER"
		echo "  Note        : playback only, no PCM/YUV comparison"
		echo "-----------------------------------------------------------------------------------------------"
		echo "  Per-stream results (all iterations):"
		printf "  %-10s %-50s %-6s %-6s %-6s %-6s %s\n" \
			"Codec" "Stream" "Status" "Pass" "Fail" "Skip" "Failed detail"
		awk -F'|' '
			{ k=$1"|"$2; total[k]++
			  if ($3=="PASS") p[k]++
			  else if ($3=="FAIL") { f[k]++; fd[k]=fd[k] (fd[k]?", ":"") $4 }
			  else s[k]++ }
			END {
			  for (k in total) {
			    split(k,a,"|")
			    st=(f[k]>0?"FAIL":(p[k]>0?"PASS":"SKIP"))
			    printf "  %-10s %-50s %-6s %-6d %-6d %-6d %s\n", \
			           a[1], a[2], st, p[k], f[k], s[k], fd[k]
			  }
			}' "$AUDIO_TSV" | sort
		echo "-----------------------------------------------------------------------------------------------"
		echo "  Totals:"
		awk -F'|' '
			{ n++
			  if ($3=="PASS") p++
			  else if ($3=="FAIL") f++
			  else s++ }
			END { printf "  checks: %d, pass: %d, fail: %d, skip: %d\n", n, p, f, s }' \
			"$AUDIO_TSV"
		echo "==============================================================================================="
	} > "$REPORT_FILE"
}

# -------------------------------------------------------------- main ----
case "$MODE" in
	base|audio)
		if [ ! -d "$BASE_DIR" ]; then
			fatal "BASE_DIR not found: $BASE_DIR"
		fi
		;;
	perf)
		if [ ! -d "$TEST_ROOT" ]; then
			fatal "PERF_DIR not found: $TEST_ROOT"
		fi
		;;
	mem)
		if [ ! -e "$TEST_ROOT" ]; then
			fatal "MEM_DIR not found: $TEST_ROOT"
		fi
		;;
	leak)
		if [ ! -e "$TEST_ROOT" ]; then
			fatal "LEAK_DIR not found: $TEST_ROOT"
		fi
		;;
esac

while :; do
	ITERATIONS=$((ITERATIONS + 1))
	itest_stage_log "$MODE decode pass $ITERATIONS"

	if [ "$MODE" = "base" ]; then
		run_base_all
		[ "$ABORT" = "0" ] && run_pic_all
	elif [ "$MODE" = "audio" ]; then
		run_audio_all
	elif [ "$MODE" = "mem" ]; then
		run_mem_all
	elif [ "$MODE" = "leak" ]; then
		run_leak_all
	else
		run_perf_all
	fi

	[ "$ABORT" = "1" ] && break
	[ -f "$STOP_FLAG" ] && break
	[ "$STRESS" = "1" ] || break
	sleep 1
done

if [ "$MODE" = "base" ]; then
	emit_base_report
elif [ "$MODE" = "audio" ]; then
	emit_audio_report
elif [ "$MODE" = "mem" ]; then
	emit_mem_report
elif [ "$MODE" = "leak" ]; then
	emit_leak_report
else
	emit_perf_report
fi

cat "$REPORT_FILE" >> "$RESULT_FILE"

# Keep the start time, then clear it so the common helper's time_end() returns
# without printing: the end time and duration are printed together with the
# final summary instead.
run_start_sec=$start_sec
start_sec=

itest_end
ret=$?

end_sec=$(date +%s)
[ -z "$run_start_sec" ] && run_start_sec=$end_sec
elapsed=$((end_sec - run_start_sec))
{
	printf "End Time : %s\n" "$(date '+%Y-%m-%d %H:%M:%S')"
	printf "Used time: %02d:%02d:%02d\n" \
		$((elapsed / 3600)) $(((elapsed % 3600) / 60)) $((elapsed % 60))
} | tee -a "$RESULT_FILE"

exit $ret
