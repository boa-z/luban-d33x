#!/bin/sh
# SPDX-License-Identifier: Apache-2.0

# Copyright (C) 2026, ArtInChip Technology Co., Ltd

# Pack /etc/config/.commit into the target rootfs:
#   one line per git repository in the SDK tree, with its HEAD hash.
# Called from package/Makefile.sdk at target-finalize, so every build
# (even a no-change incremental one) rewrites the file before the
# filesystem images are packed.
#
# Usage: pack_commit_info.sh <TARGET_DIR> <SDK_TOP_DIR>
#
# Repository list sources:
#   - repo-managed SDK (internal):  'repo list' from the manifest
#   - customer git tree:            scan for dirs owning their own .git
#   - customer single big repo:     no nested .git, record the top repo
#   - nothing detectable:           still write the file with mode=unknown
#
# NOTE: the '.commit' files that release_sdk.py leaves at each repo root
# are the release-baseline record, a different feature; this script only
# reflects the *current* state of the working tree it runs in.

TARGET_DIR="$1"
TOP_DIR="$2"

if [ -z "$TARGET_DIR" ] || [ -z "$TOP_DIR" ]; then
	echo "usage: $0 <TARGET_DIR> <SDK_TOP_DIR>" >&2
	exit 0
fi

# Normalize the SDK root to its physical path, because git reports the
# physical path.
TOP_DIR=$(cd "$TOP_DIR" 2>/dev/null && pwd -P) || TOP_DIR="$2"
COMMIT_FILE="$TARGET_DIR/etc/config/.commit"
TMP_FILE=$(mktemp 2>/dev/null) || TMP_FILE="$COMMIT_FILE.tmp"

# The build must never fail because of version bookkeeping.
trap 'rm -f "$TMP_FILE"; exit 0' EXIT

has_cmd() {
	command -v "$1" >/dev/null 2>&1
}

# Print "relpath sha branch status" for one repo given its path relative
# to TOP_DIR. A missing or foreign directory is recorded as "missing".
repo_info() {
	rel="$1"
	dir="$TOP_DIR/$rel"
	# Ask git whether $dir itself is the root of a repository instead of
	# comparing absolute paths: '--show-prefix' is empty at the root and
	# non-empty for a subdirectory of a bigger repo.  Comparing paths is
	# what broke before, because git always reports the physical path
	# while $TOP_DIR may be reached through a symlink.
	if ! prefix=$(git -C "$dir" rev-parse --show-prefix 2>/dev/null) || \
			[ -n "$prefix" ]; then
		echo "$rel - - missing"
		return
	fi

	sha=$(git -C "$dir" rev-parse HEAD 2>/dev/null)
	if [ -z "$sha" ]; then
		echo "$rel - - empty"
		return
	fi
	branch=$(git -C "$dir" symbolic-ref --short -q HEAD 2>/dev/null)
	[ -n "$branch" ] || branch="-"
	if [ -n "$(git -C "$dir" status --porcelain --untracked-files=no \
			2>/dev/null)" ]; then
		status="dirty"
	else
		status="clean"
	fi
	echo "$rel $sha $branch $status"
}

# The manifest knows the authoritative repo list, prefer 'repo list'.
# Its output is '<path> : <project>', one repo per line.
repos_from_repo_cmd() {
	(cd "$TOP_DIR" && repo list 2>/dev/null) | awk -F' : ' 'NF > 1 {print $1}' |
	while read rel; do
		repo_info "$rel"
	done
}

# Fallback for customer trees: any directory that is the root of its own
# git repo. A subdir of a bigger repo fails the show-toplevel test and is
# skipped, which distinguishes nested repos from a single monorepo.
repos_from_scan() {
	find "$TOP_DIR" -maxdepth 3 \
		\( -name output -o -name .repo \) -prune \
		-o -name .git -print -prune 2>/dev/null | sort |
	while read gitdir; do
		dir=$(dirname "$gitdir")
		# Same root test as repo_info(): empty prefix means the dir is
		# the top level of the innermost repository.
		prefix=$(git -C "$dir" rev-parse --show-prefix 2>/dev/null) || continue
		[ -z "$prefix" ] || continue
		rel=${dir#"$TOP_DIR/"}
		[ "$rel" = "$dir" ] && rel="."
		repo_info "$rel"
	done
}

# Align the path and branch columns vertically for easy reading.
print_repos() {
	printf '%s\n' "$repos" | awk '
		{ p[NR]=$1; h[NR]=$2; b[NR]=$3; s[NR]=$4
		  if (length($1) > w1) w1 = length($1)
		  if (length($3) > w3) w3 = length($3) }
		END {
			for (i = 1; i <= NR; i++)
				printf "%-*s %-40s %-*s %s\n", w1, p[i], h[i], w3, b[i], s[i]
		}'
}

repos=""
mode=unknown
if has_cmd git; then
	if has_cmd repo && [ -d "$TOP_DIR/.repo" ] && \
			repos=$(repos_from_repo_cmd) && [ -n "$repos" ]; then
		mode=repo
	else
		repos=$(repos_from_scan)
		if [ -n "$repos" ]; then
			if printf '%s\n' "$repos" | grep -q '^[^.]'; then
				mode=git
			else
				mode=monorepo
			fi
		fi
	fi
fi

{
	if [ -f "$TOP_DIR/target/configs/sdk.version" ]; then
		echo "Version: $(cat "$TOP_DIR/target/configs/sdk.version")"
	fi
	echo "Mode   : $mode"
	echo "Build  : $(date '+%Y-%m-%d %H:%M:%S')"
	echo
	echo "#   <path>  <head-commit>  <branch>  <clean|dirty|missing>"
	echo
	case "$mode" in
	"repo" | "git" | "monorepo")
		print_repos
		;;
	*)
		echo "# No git repository detected in the build tree"
		;;
	esac
} >"$TMP_FILE" 2>/dev/null

mkdir -p "$TARGET_DIR/etc/config" 2>/dev/null
mv "$TMP_FILE" "$COMMIT_FILE" 2>/dev/null
exit 0
