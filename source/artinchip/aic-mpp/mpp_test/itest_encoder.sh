#!/bin/sh
################################################################################
# SPDX-License-Identifier: Apache-2.0
#
# Copyright (C) 2026 ArtInChip.
#
# Integration Test script for MPP encoder (H264 + JPEG, encoder_test).
#
# Fully table driven:
#   *_CASES       - case tables per test group:
#                   (label|vector name|full encoder_test args)
#   The output file is named after the input vector plus a tag built from
#   the args (e.g. ..._cbr_8M_mp.264); the codec (-c h264/jpeg) and the
#   output extension (.264/.jpg) are derived from the group.
# To add a test: append one line to the matching *_CASES table.
#
# Every encoded file is verified by decoding it back with mpp_test (with
# a timeout guard): .264 via the H.264 decoder, .jpg via the MJPEG
# decoder.  Encode throughput (avg_fps) is collected per case.
# A human friendly report is printed at the end and also appended to
# $RESULT_FILE (/tmp/test_encoder_<timestamp>.log).
#
# $1: codec group: h264 / jpeg / all (default: all).
#     Sub-groups vbr / cbr / profile / format / fixqp are under h264 and
#     remain individually selectable.
################################################################################

# 1. Define the module name and configuration file path
MOD_NAME=encoder

# YUV input directory (raw encoder vectors)
YUV_DIR=${YUV_DIR:-/mnt/sdcard/encoder}
# Output directory for encoded streams (kept on SD card for easy pickup)
OUT_DIR=${OUT_DIR:-/mnt/sdcard/encoder_out}
# Set to 0 to skip the decode-back sanity check of every H.264 stream
VERIFY_DECODE=${VERIFY_DECODE:-1}
# Seconds to wait for one decode-back before killing it (guard against hang)
VERIFY_TIMEOUT=${VERIFY_TIMEOUT:-45}

# 2. Case tables per group: label|vector name|output file|extra encoder_test args
#    You can find the yuv from \\dserver\alg_database\codec\encoder\yuv
VBR_CASES="\
# ---- VBR group ----
VBR 1080p24 8M|009_004_Kimono1_1920x1080_24.yuv|-w 1920 -h 1080 -n 30 --rc-mode vbr --target-bps 8000000 --max-bps 12000000 --min-bps 8000000
VBR 1080p24 10M|010_002_blue_sky_1920x1080.yuv|-w 1920 -h 1080 -n 30 --rc-mode vbr --target-bps 10000000 --max-bps 12000000 --min-bps 8000000
VBR 1080p60 16M|010_006_BQTerrace_1920x1080_60.yuv|-w 1920 -h 1080 -n 30 --rc-mode vbr --target-bps 12000000 --max-bps 16000000 --min-bps 10000000
VBR 720p 4M|007_004_move_1280x720.yuv|-w 1280 -h 720 -n 200 --rc-mode vbr --target-bps 4000000 --max-bps 8000000 --min-bps 2000000
VBR 544 512K|007_005_hand_move_960x544.yuv|-w 960 -h 544 -n 30 --rc-mode vbr --target-bps 512000 --max-bps 1024000 --min-bps 256000
VBR 720p 6M|006_004_SlideEditing_1280x720_30.yuv|-w 1280 -h 720 -n 300 --rc-mode vbr --target-bps 6144000 --max-bps 8192000 --min-bps 4096000
VBR 240 256K|004_003_Flowervase_416x240_30.yuv|-w 416 -h 240 -n 30  --rc-mode vbr --target-bps 128000 --max-bps 400000 --min-bps 96000"


CBR_CASES="\
# ---- CBR group (resolution sweep) ----
CBR 1080p24 8M|009_004_Kimono1_1920x1080_24.yuv|-w 1920 -h 1080 -n 240 --rc-mode cbr --target-bps 8000000
CBR 1080p24 10M|010_001_003_BasketballDrive_1088x1920.yuv|-w 1088 -h 1920 -n 30 --rc-mode cbr --target-bps 10240000
CBR 1080p24 8M|010_001_002_BasketballDrive_1920x1088.yuv|-w 1920 -h 1088 -n 30 --rc-mode cbr --target-bps 8192000
CBR 1080p60 16M|010_003_RitualDance_1920x1080_60fps.yuv|-w 1920 -h 1080 -n 300 --rc-mode cbr --target-bps 16384000 --gop 30
CBR CIF 256K|003_003_tempete_352x288.yuv|-w 352 -h 288 -n 250 --rc-mode cbr --target-bps 256000 --gop 60
CBR QCIF 128K|002_014_silent_176x144.yuv|-w 176 -h 144 -n 30 --rc-mode cbr --target-bps 128000
CBR 240 256K|004_002_BlowingBubbles_416x240_50.yuv|-w 416 -h 240 -n 30  --rc-mode cbr --target-bps 128000
CBR 240 384K|004_001_RaceHorses_416x240_30.yuv|-w 416 -h 240 -n 300  --rc-mode cbr --target-bps 384000 --gop 50
CBR 480p 512K|005_001_Keiba_832x480_30.yuv|-w 832 -h 480 -n 200 --rc-mode cbr --target-bps 512000 --gop 50
CBR 720p 6M|009_001_FourPeople_1280x720.yuv|-w 1280 -h 720 -n 20 --rc-mode cbr --target-bps 6000000
CBR 720p 8M|009_002_Johnny_1280x720_60.yuv|-w 1280 -h 720 -n 20 --rc-mode cbr --target-bps 8000000 --gop 20
CBR 720p 4M|012_001_19030915_1280x720.yuv|-w 1280 -h 720 -n 20 --rc-mode cbr --target-bps 4000000"

PROFILE_CASES="\
# ---- profile group (VE entropy coding is CAVLC) ----
1080p CBR 8M main|010_006_ParkScene_1920x1080.yuv|-w 1920 -h 1080 -n 20 --rc-mode cbr --target-bps 8192000 --mp
1080p CBR 4M high|010_001_002_BasketballDrive_1920x1088.yuv|-w 1920 -h 1088 -n 300 --rc-mode cbr --target-bps 4096000 --hp
720p CBR 4M baseline|012_001_19030915_1280x720.yuv|-w 1280 -h 720 -n 20 --rc-mode cbr --target-bps 4000000 --bp
720p VBR 4M baseline|007_001_running_car_1_1280x720.yuv|-w 1280 -h 720 -n 400 --rc-mode vbr --target-bps 4000000 --max-bps 8000000 --min-bps 2000000 --bp
720p CBR 6M main|012_001_19030915_1280x720.yuv|-w 1280 -h 720 -n 20 --rc-mode cbr --target-bps 6000000 --mp
720p CBR 5M high|012_001_19030915_1280x720.yuv|-w 1280 -h 720 -n 20 --rc-mode cbr --target-bps 5000000 --hp"

FORMAT_CASES="\
# ---- input pixel format group ----
720p NV12 CBR 4M main|012_002_19030915_1280x720_nv12.yuv|-w 1280 -h 720 -n 20 -f NV12 --rc-mode cbr --target-bps 4000000 --gop 10 --mp
720p NV21 CBR 4M|012_003_19030915_1280x720_nv21.yuv|-w 1280 -h 720 -n 20 -f NV21 --rc-mode cbr --target-bps 4000000"

FIXQP_CASES="\
# ---- FixQP group ----
720p NV12 FixQP|012_002_19030915_1280x720_nv12.yuv|-w 1280 -h 720 -n 20 -f NV12 --rc-mode fixqp"

JPEG_CASES="\
JPEG 1080p q75|009_004_Kimono1_1920x1080_24.yuv|-w 1920 -h 1080 -q 75 -n 1
JPEG 1080p q90|009_004_Kimono1_1920x1080_24.yuv|-w 1920 -h 1080 -q 90 -n 1
JPEG 1080p q80|010_001_003_BasketballDrive_1088x1920.yuv|-w 1088 -h 1920 -q 80 -n 1
JPEG 720p q75|012_001_19030915_1280x720.yuv|-w 1280 -h 720 -q 75 -n 1
JPEG 720p q90|012_001_19030915_1280x720.yuv|-w 1280 -h 720 -q 90 -n 1
JPEG 480p q85|005_001_Keiba_832x480_30.yuv|-w 832 -h 480 -q 85 -n 1
JPEG 240p q85|004_001_RaceHorses_416x240_30.yuv|-w 416 -h 240 -q 85 -n 1
JPEG CIF q75|003_003_tempete_352x288.yuv|-w 352 -h 288 -q 75 -n 1
JPEG CIF q90|003_003_tempete_352x288.yuv|-w 352 -h 288 -q 90 -n 1
JPEG 1080p q85 x10 (perf)|009_004_Kimono1_1920x1080_24.yuv|-w 1920 -h 1080 -q 85 -n 10
JPEG 720p q85 x30 (perf)|012_001_19030915_1280x720.yuv|-w 1280 -h 720 -q 85 -n 30
JPEG CIF q85 x30 (perf)|003_003_tempete_352x288.yuv|-w 352 -h 288 -q 85 -n 30"

#### DO NOT modify, template need this ####
source /usr/local/bin/itest_common.sh
itest_begin

# skip statistics (not tracked by itest_common)
SKIP_CNT=0
SKIP_LIST=""

# per-file summary rows: "file|encode result|decode result|decode error"
FILE_ROWS=""

# 3. Check the existence of device node or command tool

cmd_is_exist encoder_test
if [ $? -ne 0 ]; then
	pr_warn "Need enable aic-mpp (encoder_test) in SDK menuconfig"
	return 1
fi

cmd_is_exist mpp_test
if [ $? -ne 0 ]; then
	pr_warn "mpp_test not found, disable decode verification"
	VERIFY_DECODE=0
fi

folder_is_exist $YUV_DIR
if [ $? -ne 0 ]; then
	pr_warn "Please put the encoder YUV vectors under $YUV_DIR first"
	return 1
fi

mkdir -p $OUT_DIR
folder_is_exist $OUT_DIR
if [ $? -ne 0 ]; then
	pr_warn "Failed to create output dir $OUT_DIR"
	return 1
fi

# Run a decoder command in the background with a timeout guard.
# Success is judged by the produced output file (decoders may exit
# nonzero even on a clean decode).  Decoder stderr is kept in
# $OUT_DIR/.dec.log for the caller to summarize.
# $1: output file to watch, rest: command + args (run inside $OUT_DIR)
run_decoder_guarded()
{
	# decode success is judged by the exit code (mpp_test/pic_test
	# return 0 on a clean decode and write no files by default);
	# stderr is kept in $OUT_DIR/.dec.log for error summary
	rm -f "$OUT_DIR/.dec.log"
	(cd "$OUT_DIR" && "$@" > /dev/null 2> "$OUT_DIR/.dec.log") &
	local pid=$!
	local i=0

	while kill -0 $pid 2> /dev/null && [ $i -lt $VERIFY_TIMEOUT ]; do
		sleep 1
		i=$((i + 1))
	done

	if kill -0 $pid 2> /dev/null; then
		kill $pid 2> /dev/null
		pr_warn "decode-back timed out after ${VERIFY_TIMEOUT}s"
		return 1
	fi

	wait $pid 2> /dev/null
	local rc=$?
	[ $rc -eq 0 ] && rm -f "$OUT_DIR/.dec.log"
	return $rc
}

verify_decode_back()
{
	run_decoder_guarded mpp_test -i "$1"
}

# Decode a JPEG picture back with mpp_test (mpp_test detects .jpg and
# decodes it via the MJPEG decoder; -s makes it write save.bin)
# $1: jpeg file
verify_jpeg_decode()
{
	# pic_test writes no file; success is judged by the exit code
	run_decoder_guarded pic_test -i "$1"
}

# Bitrate short form: 8000000 -> 8M, 256000 -> 256k
rate_short()
{
	awk -v v="$1" 'BEGIN {
		if (v >= 1000000) printf "%dM", v / 1000000;
		else              printf "%dk", v / 1000;
	}'
}

# Build the output file name from the input vector and the codec args:
#   009_004_Kimono1_1920x1080_24.yuv + cbr/4M/mp/g10 -> ..._cbr_4M_mp_g10.264
# $1: vector name, $2: output extension, rest: encoder_test args
build_outname()
{
	local vec=$1
	local ext=$2
	shift 2
	local base tag
	base=$(echo "$vec" | sed 's/\.yuv$//')
	tag=""
	while [ $# -gt 0 ]; do
		case $1 in
			--rc-mode)  tag="${tag}_$2"; shift 2 ;;
			--target-bps) tag="${tag}_$(rate_short "$2")"; shift 2 ;;
			--bp)       tag="${tag}_bl"; shift ;;
			--mp)       tag="${tag}_mp"; shift ;;
			--hp)       tag="${tag}_hp"; shift ;;
			--gop)      tag="${tag}_g$2"; shift 2 ;;
			-q)         tag="${tag}_q$2"; shift 2 ;;
			-f) {
					local lfmt
					lfmt=$(echo "$2" | tr 'A-Z' 'a-z')
					# skip when the vector name already carries the format
					case "$base" in *"$lfmt"*) ;; *) tag="${tag}_$lfmt" ;; esac
					shift 2
				} ;;
			*)          shift ;;
		esac
	done
	echo "${base}${tag}${ext}"
}

# Run one encode case.  All encoder_test args come from the case table
# row itself (full -w/-h/-n/-f/...), the codec is derived from the
# output extension.
# $1: label, $2: yuv vector name, $3: output extension (.264/.265/.jpg),
#     rest: full encoder_test args
# The output file is named after the input vector plus a tag built from
# the codec args (rc mode / bitrate / profile / gop / quality), e.g.
#   009_004_Kimono1_1920x1080_24_cbr_8M.264
run_enc_case()
{
	local label=$1
	local vec=$2
	local outext=$3
	shift 3

	local out
	out=$(build_outname "$vec" "$outext" "$@")

	if [ ! -f "$YUV_DIR/$vec" ]; then
		SKIP_CNT=$((SKIP_CNT + 1))
		SKIP_LIST="$SKIP_LIST\n[SKIP] $label -- input missing: $YUV_DIR/$vec"
		pr_warn "SKIP: $label (missing $YUV_DIR/$vec)"
		return 0
	fi

	# codec is derived from the output file extension; an explicit -c in
	# the case args (appended) always wins.
	local args="-c jpeg"
	case "$out" in
		*.264)       args="-c h264" ;;
		*.265)       args="-c h265" ;;
	esac

	local enc_res="PASS"
	local dec_res="-"
	local dec_err=""
	local fail_before=$TESTCASE_FAIL_CNT

	itestsuite_setup "$label ($vec)"

	itestcase_run "encoder_test -i $YUV_DIR/$vec -o $OUT_DIR/$out $args $* 2>&1 | tee $OUT_DIR/.enc_run.log"
	itestcase_assert_ok	"encoder_test failed: $label"
	[ $TESTCASE_FAIL_CNT -gt $fail_before ] && enc_res="FAIL"

	if [ -s "$OUT_DIR/$out" ]; then
		printf "      encoded: %s (%s bytes)\n" "$OUT_DIR/$out" \
			"$(wc -c < "$OUT_DIR/$out")"
	else
		pr_warn "output missing/empty: $OUT_DIR/$out"
	fi

	# performance: take the values already computed inside encoder_test
	# (its "encode speed info" line: avg_fps, enc fps = 1e6/mean encode
	# time, and the mean encode time itself)
	local speed_line enc_fps enc_fps_max enc_avg_us enc_avg_ms
	speed_line=$(grep "encode speed info" "$OUT_DIR/.enc_run.log" | sed -n '$p')
	enc_fps=$(echo "$speed_line" | sed -n 's/.*avg_fps: \([0-9.]*\).*/\1/p')
	enc_fps_max=$(echo "$speed_line" | sed -n 's/.*enc fps: \([0-9.]*\).*/\1/p')
	enc_avg_us=$(echo "$speed_line" | sed -n 's/.*enc avg \([0-9]*\) us.*/\1/p')
	if [ -n "$enc_avg_us" ]; then
		enc_avg_ms=$(awk -v u="$enc_avg_us" 'BEGIN { printf "%.3f", u / 1000 }')
		printf "      perf     : in %s | encode avg %s ms/frame (max %s fps), avg_fps %s\n" \
			"$vec" "$enc_avg_ms" "${enc_fps_max:-n/a}" "${enc_fps:-n/a}"
		echo "[PERF] $label | in $vec: avg_fps ${enc_fps:-n/a}, encode_avg ${enc_avg_ms} ms/frame, encode_max ${enc_fps_max:-n/a} fps" >> "$RESULT_FILE"
	fi

	# decode-back sanity check: H.26x via mpp_test, JPEG via pic_test
	if [ "$VERIFY_DECODE" = "1" ] && [ -s "$OUT_DIR/$out" ]; then
		local fail_before_dec=$TESTCASE_FAIL_CNT
		case "$out" in
			*.jpg|*.jpeg)
				verify_jpeg_decode "$OUT_DIR/$out"
				itestcase_assert_ok	"decode-back failed: $label ($out)"
				;;
			*.264|*.265)
				verify_decode_back "$OUT_DIR/$out"
				itestcase_assert_ok	"decode-back failed: $label ($out)"
				;;
		esac
		if [ $TESTCASE_FAIL_CNT -gt $fail_before_dec ]; then
			dec_res="FAIL"
			# summarize the first distinctive decoder error
			dec_err=$(sed -n 's/.*error.*<\(.*\)>: \(.*\)/\1: \2/p' \
				"$OUT_DIR/.dec.log" 2>/dev/null | sed -n '1p')
			[ -z "$dec_err" ] && \
				dec_err=$(sed -n 's/^error.*: //p' "$OUT_DIR/.dec.log" 2>/dev/null | sed -n '1p')
			# trim to a readable length
			dec_err=$(echo "$dec_err" | cut -c1-100)
		else
			dec_res="PASS"
		fi
	fi
	rm -f "$OUT_DIR/.enc_run.log"

	# one summary row per encoded file: encode result + decode result
	FILE_ROWS="$FILE_ROWS
$out|$enc_res|$dec_res|$dec_err"
}

# Run every case line of a case table.
# $1: case table (multi-line string); '#' lines and empty lines are skipped
# $1: case table, $2: output extension for this codec (.264/.jpg/...)
run_case_table()
{
	local table="$1"
	local ext="$2"
	local label vec args

	while IFS='|' read -r label vec args; do
		[ -z "$label" ] && continue
		case "$label" in \#*) continue ;; esac
		run_enc_case "$label" "$vec" "$ext" $args
	done <<EOF
$table
EOF
}

# Case groups: each takes the output extension as $1 (default .264 for
# the H.264 groups, .jpg for JPEG); itest_encoder_h264 passes ".264"
# down so the same tables can be reused for another codec (e.g. .265).
itest_encoder_vbr()
{
	local ext=${1:-.264}
	itest_stage_log "Test H264 VBR encode"
	run_case_table "$VBR_CASES" "$ext"
}

itest_encoder_cbr()
{
	local ext=${1:-.264}
	itest_stage_log "Test H264 CBR encode"
	run_case_table "$CBR_CASES" "$ext"
}

itest_encoder_profile()
{
	local ext=${1:-.264}
	itest_stage_log "Test H264 profile and entropy coding"
	run_case_table "$PROFILE_CASES" "$ext"
}

itest_encoder_format()
{
	local ext=${1:-.264}
	itest_stage_log "Test H264 input pixel format"
	run_case_table "$FORMAT_CASES" "$ext"
}

itest_encoder_fixqp()
{
	local ext=${1:-.264}
	itest_stage_log "Test H264 FixQP encode"
	run_case_table "$FIXQP_CASES" "$ext"
}

itest_encoder_jpeg()
{
	local ext=${1:-.jpg}
	itest_stage_log "Test JPEG encode"
	run_case_table "$JPEG_CASES" "$ext"
}

# 5. Print the summary report
itest_encoder_report()
{
	local failed=$TESTCASE_FAIL_CNT
	local passed=$TESTCASE_OK_CNT
	local total=$((passed + failed + SKIP_CNT))

	echo
	echo "==============================================================================================="
	echo "                      Encoder Test Report"
	echo "==============================================================================================="
	printf "  Module      : %s\n" "$MOD_NAME"
	printf "  Report file : %s\n" "$RESULT_FILE"
	printf "  Input dir   : %s\n" "$YUV_DIR"
	printf "  Output dir  : %s\n" "$OUT_DIR"
	echo "-----------------------------------------------------------------------------------------------"
	printf "  Total   : %d\n" "$total"
	printf "  Passed  : %d\n" "$passed"
	printf "  Failed  : %d\n" "$failed"
	printf "  Skipped : %d   (missing vectors/inputs)\n" "$SKIP_CNT"
	echo "-----------------------------------------------------------------------------------------------"
	[ -n "$SKIP_LIST" ] && printf "%b\n" "$SKIP_LIST"
	echo "-----------------------------------------------------------------------------------------------"
	echo "  Performance:"
	perf_table
	echo "-----------------------------------------------------------------------------------------------"
	echo "  Per-file results (encode | decode: mpp_test):"
	file_table
	echo "==============================================================================================="

	# append the summary to the itest result log as well
	{
		echo "==============================================================================================="
		echo "                              Encoder Test report data summary                                 "
		echo "-----------------------------------------------------------------------------------------------"
		echo ""
		printf "Total: %d, Passed: %d, Failed: %d, Skipped: %d\n" \
			"$total" "$passed" "$failed" "$SKIP_CNT"
		[ -n "$SKIP_LIST" ] && printf "%b\n" "$SKIP_LIST"
		echo ""
		echo "-----------------------------------------------------------------------------------------------"
		echo ""
		echo "Performance:"
		perf_table
		echo "-----------------------------------------------------------------------------------------------"
		echo ""
		echo "Per-file results (encode | decode: mpp_test for H.26x, pic_test for JPEG):"
		file_table
		echo ""
		echo "-----------------------------------------------------------------------------------------------"
		echo "                              Encoder Test report end                                          "
	} >> "$RESULT_FILE"
}

# Print the per-file result table (rows are accumulated in $FILE_ROWS)
file_table()
{
	printf "  %-52s %-8s %-8s  %s\n" \
		"Output file" "encode" "decode" "decode error"
	printf "  %s\n" \
		"---------------------------------------------------- -------- --------  -----------------------"
	if [ -n "$FILE_ROWS" ]; then
		echo "$FILE_ROWS" | while IFS='|' read -r fname eres dres derr; do
			[ -z "$fname" ] && continue
			printf "  %-52s %-8s %-8s  %s\n" \
				"$fname" "${eres:-n/a}" "${dres:-n/a}" "$derr"
		done
	else
		echo "  (no files encoded)"
	fi
}

# Format one [PERF] line as an aligned table row
perf_row()
{
	local line=$1 label vec ea em
	label=$(echo "$line" | sed 's/\[PERF\] \(.*\) | in .*/\1/')
	vec=$(echo "$line" | sed 's/.*| in \([^:]*\): avg_fps.*/\1/')
	ea=$(echo "$line" | sed 's/.*encode_avg \([^ ]*\) ms.*/\1/')
	em=$(echo "$line" | sed 's/.*encode_max \([^ ]*\) fps.*/\1/')
	printf "  %-32s %-13s %-12s  %s\n" \
		"$label" "${ea:-n/a} ms" "${em:-n/a} fps" "$vec"
}

# Print the performance table (reads [PERF] lines from $RESULT_FILE)
perf_table()
{
	printf "  %-32s %-13s %-12s  %s\n" \
		"Testcase" "enc_avg(ms)" "enc(fps)" "Input file"
	printf "  %s\n" \
		"------------------------------- -------------- ------------  ---------------------------------"
	if grep -q "\[PERF\]" "$RESULT_FILE" 2>/dev/null; then
		grep "\[PERF\]" "$RESULT_FILE" | while read -r pl; do
			perf_row "$pl"
		done
	else
		echo "  (no performance data collected)"
	fi
}

# All H.264 sub-groups: vbr / cbr / profile / format / fixqp.
# Extension is passed explicitly so the codec stays obvious and another
# codec group (e.g. h265) can reuse the tables with ".265".
itest_encoder_h264()
{
	itest_encoder_vbr ".264"
	itest_encoder_cbr ".264"
	itest_encoder_profile ".264"
	itest_encoder_format ".264"
	itest_encoder_fixqp ".264"
}

itest_encoder_main()
{
	case $1 in
		# h264 group covers every H.264 sub-group
		"h264")
			itest_encoder_h264
		;;
		"jpeg")
			itest_encoder_jpeg ".jpg"
		;;
		# individual sub-groups are still selectable
		"vbr")     itest_encoder_vbr ".264" ;;
		"cbr")     itest_encoder_cbr ".264" ;;
		"profile") itest_encoder_profile ".264" ;;
		"format")  itest_encoder_format ".264" ;;
		"fixqp")   itest_encoder_fixqp ".264" ;;
		# default: everything
		*)
			itest_encoder_h264
			itest_encoder_jpeg ".jpg"
		;;
	esac
}

itest_encoder_main $1

itest_encoder_report

#### DO NOT modify, template need this ####
itest_end
