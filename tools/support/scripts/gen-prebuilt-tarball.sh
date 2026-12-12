#!/bin/bash

PKG_NAME="${1}"
PKG_BASENAME="${2}"
PKG_BUILDDIR="${3}"
HOST_ARCH="${4}"
TARGET_ARCH="${5}"
TOPDIR="${6:-${TOPDIR}}"
# target-finalize prunes and strips the TARGET_DIR tree after every package
# has installed, so a tarball captured at install time holds members the final
# image never ships: headers, static libraries, man pages, and binaries still
# carrying their local symbols. Apply the same selection to the copy before it
# is packed. The values come from the Kconfig symbols target-finalize reads.
STRIP_ENABLED="${7:-n}"
STRIP_EXCLUDE_DIRS="${8:-}"
STRIP_EXCLUDE_FILES="${9:-}"
# Resolve symlinks: GCC records real filesystem paths (e.g., /disk2/...)
TOPDIR_REAL="$(realpath "${TOPDIR}" 2>/dev/null || readlink -f "${TOPDIR}" 2>/dev/null || echo "${TOPDIR}")"

# BASE_DIR is <TOPDIR>/output/<defconfig>; fold every spelling of it into
# ARTINCHIP_PREBUILT_BASE before the generic TOPDIR rules run, or the board
# name survives the TOPDIR substitution.
BASE_DIR_REAL="$(realpath "${BASE_DIR}" 2>/dev/null || readlink -f "${BASE_DIR}" 2>/dev/null || echo "${BASE_DIR}")"
OUTPUT_BOARD="$(basename "${BASE_DIR_REAL}" 2>/dev/null)"
BOARD_PREFIXES=""
if [ -n "${OUTPUT_BOARD}" ] && [ "${OUTPUT_BOARD}" != "/" ] && [ "${OUTPUT_BOARD}" != "." ]; then
    for _bp in "${TOPDIR}/output/${OUTPUT_BOARD}" \
               "${TOPDIR_REAL}/output/${OUTPUT_BOARD}" \
               "${BASE_DIR}" "${BASE_DIR_REAL}"; do
        [ -n "${_bp}" ] || continue
        echo " ${BOARD_PREFIXES} " | grep -qF " ${_bp} " && continue
        BOARD_PREFIXES="${BOARD_PREFIXES} ${_bp}"
    done
fi

# Prepare directory
PREBUILT_PKGDIR=${PKG_BUILDDIR}/prebuilt
PREBUILT_PKGDIR2=${PKG_BUILDDIR}/prebuilt/${PKG_BASENAME}
PREBUILT_HOST_DIR=${PREBUILT_PKGDIR2}/host
PREBUILT_STAGING_DIR=${PREBUILT_PKGDIR2}/${STAGING_SUBDIR}
PREBUILT_IMAGES_DIR=${PREBUILT_PKGDIR2}/images
PREBUILT_TARGET_DIR=${PREBUILT_PKGDIR2}/target
PREBUILT_PKG_RESOLVE=${PREBUILT_PKGDIR2}/resolve-files.txt

: ${PATCHELF:=${HOST_DIR}/bin/patchelf}
: ${DEBUGEDIT:=${TOPDIR}/tools/scripts/bin/debugedit}
: ${READELF:=readelf}

# objcopy for stripping FILE symbols from .strtab. Prefer the cross-objcopy
# from HOST_DIR (handles target RISC-V ELFs); fall back to system objcopy
# for host-only packages.
OBJCOPY=""
for _oc in "${HOST_DIR}"/bin/*-objcopy; do
    [ -x "$_oc" ] && { OBJCOPY="$_oc"; break; }
done
: ${OBJCOPY:=objcopy}

# strip for target ELFs. TARGET_CROSS is not exported to this script, so
# look it up in HOST_DIR the same way objcopy is found above.
STRIP_CMD=""
for _st in "${HOST_DIR}"/bin/*-strip; do
    [ -x "$_st" ] && { STRIP_CMD="$_st"; break; }
done
: ${STRIP_CMD:=strip}

# Absolute build-path prefixes that must not survive into prebuilt binaries.
# Rewritten to base_str in DWARF data. Keep in sync with
# tools/internal/check-taint.sh (the release gate).
DWARF_TAINT_PREFIXES="/home/ARTMEM /home/artmem.com /disk2"
DWARF_FAILED=0
RODATA_FAILED=0
BOOTSTRAP_RPATH_FAILED=0

# Print "off size name" for every .debug_* section with file content.
# Field positions in `readelf -S -W` shift with the bracket width, so locate
# the section name first instead of using fixed columns. Note the fields after
# the name are Type, Address, Off, Size -- hence +3/+4.
debug_sections()
{
    readelf -S -W "${1}" 2>/dev/null | awk '
        { for (i = 1; i <= NF; i++) if ($i ~ /^\.debug/) {
              print $(i+3), $(i+4), $i; break } }'
}

# Does the DWARF data contain $2?
# Returns 0 (true) when the DWARF IS tainted, 1 when clean -- so it reads
# naturally as `if dwarf_is_tainted ...; then <handle>; fi`.
dwarf_is_tainted()
{
    local filepath="${1}" pat="${2}"
    local hexoff hexsize name off size
    while read -r hexoff hexsize name; do
        [ -n "${hexoff}" ] || continue
        off=$((0x${hexoff})); size=$((0x${hexsize}))
        [ "${size}" -gt 0 ] || continue
        if dd if="${filepath}" bs=1 skip="${off}" count="${size}" 2>/dev/null \
             | strings -a | grep -qF "${pat}"; then
            return 0
        fi
    done < <(debug_sections "${filepath}")
    return 1
}

# Strip FILE symbols from .strtab that carry absolute build paths.
# The assembler inserts a FILE symbol for every translation unit with the
# full object-file path.
strip_strtab_file_symbols()
{
    local filepath="${1}"
    local prefix syms changed

    is_elf_file "${filepath}"
    [ $? -eq 1 ] || return 0

    command -v "${OBJCOPY}" >/dev/null 2>&1 || return 0

    for prefix in ${DWARF_TAINT_PREFIXES}; do
        syms=$(${READELF} -s -W "${filepath}" 2>/dev/null \
            | grep 'FILE' | grep -F "${prefix}" \
            | awk '{for(i=8;i<=NF;i++) printf "%s ", $i; print ""}')
        [ -n "${syms}" ] || continue

        strip_args=""
        while IFS= read -r sym; do
            sym=$(echo "${sym}" | sed 's/^[[:space:]]*//;s/[[:space:]]*$//')
            [ -n "${sym}" ] || continue
            strip_args="${strip_args} --strip-symbol=${sym}"
        done <<< "${syms}"

        [ -n "${strip_args}" ] || continue
        changed=$(chmod -c u+w "${filepath}")
        ${OBJCOPY} ${strip_args} "${filepath}" 2>/dev/null
        test "${changed}" != "" && chmod u-w "${filepath}"
    done
}

# Sanitize build-path strings embedded in ELF files.
#
# One perl pass over the whole tree: the per-file `file`/`grep` forks this
# used to do dominated packaging time on packages with thousands of files
# (host-libglib2: ~4.8k files x 5 prefixes). Every replacement keeps the
# original length so no following byte moves, and the total length is
# asserted before the file is written back.
#
# The tail is padded with '.' and not with NUL on purpose.
sanitize_rodata_paths()
{
    local dirpath="${1}"
    command -v perl >/dev/null 2>&1 || return 0

    local short_prefix="/build/luban/"
    local prefixes="${DWARF_TAINT_PREFIXES}"
    [ -n "${TOPDIR}" ] && prefixes="${prefixes} ${TOPDIR}"
    [ "${TOPDIR_REAL}" != "${TOPDIR}" ] && prefixes="${prefixes} ${TOPDIR_REAL}"
    # Explicit for out-of-tree O=..., where BASE_DIR is unrelated to TOPDIR.
    [ -n "${BASE_DIR}" ] && prefixes="${prefixes} ${BASE_DIR}"
    [ -n "${BASE_DIR_REAL}" ] && [ "${BASE_DIR_REAL}" != "${BASE_DIR}" ] && \
        prefixes="${prefixes} ${BASE_DIR_REAL}"

    # Triples of (old, new, pad), longest prefix first: a board directory has
    # to be folded before the generic "<prefix>/" rule can leave the
    # <defconfig> tail behind.
    local -a pairs=()
    local prefix pad board_prefix seen_pairs=" "
    local sorted_prefixes
    sorted_prefixes=$(for p in ${prefixes}; do printf '%s %s\n' "${#p}" "${p}"; done \
        | sort -rn | cut -d' ' -f2-)
    for prefix in ${sorted_prefixes}; do
        # Dedupe: BASE_DIR and BASE_DIR_REAL are usually equal.
        echo " ${seen_pairs} " | grep -qF " ${prefix} " && continue
        seen_pairs="${seen_pairs}${prefix} "
        if [ -n "${OUTPUT_BOARD}" ]; then
            board_prefix="${prefix}/output/${OUTPUT_BOARD}"
            pad=$(( ${#board_prefix} - ${#short_prefix} ))
            [ "${pad}" -gt 0 ] && pairs+=("${board_prefix}" "${short_prefix}" "${pad}")
        fi
        # $old is "${prefix}/", one byte longer than ${prefix} itself. The
        # extra byte is repaid below by the filler, which keeps that trailing
        # slash as a separator; without it every match would shrink the data
        # and the in-place rewrite would shift all following bytes left.
        pad=$(( ${#prefix} + 1 - ${#short_prefix} ))
        [ "${pad}" -gt 0 ] && pairs+=("${prefix}/" "${short_prefix}" "${pad}")
        # Bare occurrences: the prefix is followed by something other than '/'.
        # OpenSSL's buildinf records the whole command line, e.g.
        # "-fdebug-prefix-map=<prefix>=luban", which the slash pass misses.
        pad=$(( ${#prefix} - ${#short_prefix} ))
        [ "${pad}" -gt 0 ] && pairs+=("${prefix}" "${short_prefix}" "${pad}")
    done

    # The same paths can also appear in .text: for a long literal GCC emits a
    # chain of "movabs $imm64,%reg" stores, so the string is broken into 8-byte
    # immediates separated by opcodes and none of the rules above can match it
    # contiguously. Those literals always start at the filesystem root, hence
    # every chunk of an anchored prefix below lands on the same grid. Each
    # chunk is swapped for the matching chunk of a same-length safe prefix.
    local -a chunks=()
    local safe_prefix seen_prefixes=" "
    for prefix in "${TOPDIR}" "${TOPDIR_REAL}" "${BASE_DIR}" "${BASE_DIR_REAL}"; do
        [ -n "${prefix}" ] && [ ${#prefix} -ge 8 ] || continue
        echo "${seen_prefixes}" | grep -qF " ${prefix} " && continue
        seen_prefixes="${seen_prefixes}${prefix} "
        safe_prefix="${short_prefix}"
        while [ ${#safe_prefix} -lt ${#prefix} ]; do
            safe_prefix="${safe_prefix}."
        done
        chunks+=("${prefix}" "${safe_prefix}")
    done

    [ ${#pairs[@]} -gt 0 ] || [ ${#chunks[@]} -gt 0 ] || return 0

    perl -e '
        use strict;
        use warnings;
        use File::Find;

        my $dir = shift @ARGV;
        my (@p, @c, $split);
        for my $a (@ARGV) {
            if ($a eq "--") { $split = 1; next; }
            if ($split) { push @c, $a } else { push @p, $a }
        }
        my %chunk;
        for (my $i = 0; $i < @c; $i += 2) {
            my ($old, $new) = @c[$i, $i + 1];
            for (my $k = 0; $k + 8 <= length($old); $k += 8) {
                $chunk{substr($old, $k, 8)} = substr($new, $k, 8);
            }
        }
        my $failed = 0;
        # Same-length mask for a <defconfig> directory name: the rewrite must
        # not move a single byte, so the filler is repeated and truncated to
        # the exact length of the text it replaces. "board" keeps the result
        # readable and matches what the text branch writes (output/board).
        my $fill = "board";

        find({ no_chdir => 1, wanted => sub {
            return unless -f $_ && ! -l $_;
            open(my $rh, "<", $_) or do { warn "open $_: $!\n"; $failed = 1; return; };
            binmode($rh);
            my $d = do { local $/; <$rh> };
            close($rh);
            # ELF objects and ar(1) archives. A static library is a
            # container whose members would otherwise never be looked at,
            # and that is where .a-only packages (libargon2, ...) keep their
            # build paths. Rewriting the whole blob in place is safe because
            # every rule below preserves the length, so the member headers
            # stay valid.
            return unless substr($d, 0, 4) eq "\x7fELF"
                       || substr($d, 0, 8) eq "!<arch>\n"
                       || substr($d, 0, 8) eq "!<thin>\n";

            my $orig = $d;
            for (my $i = 0; $i < @p; $i += 3) {
                my ($old, $new, $pad) = @p[$i .. $i + 2];
                # A rule for "${prefix}/" swallows the separator; put one back
                # in front of the tail so a rewritten path still reads as a
                # path ("..../source/x.c", not "....source/x.c"). The filler
                # gives up one byte, so the total length is unchanged.
                my $rep = $new . ("." x $pad);
                if ($pad > 0 && substr($old, -1) eq "/" &&
                    substr($new, -1) eq "/") {
                    $rep = $new . ("." x ($pad - 1)) . "/";
                }
                die "length mismatch rewriting $old\n" if length($rep) != length($old);
                $d =~ s/\Q$old\E/$rep/g;
            }
            # Catch-all: a board directory recorded from an unrecognised
            # checkout root keeps its <defconfig> tail, which names the chip.
            $d =~ s{output/([A-Za-z0-9_.+-]*[Aa][Ii][Cc]1[68][0-9][0-9][A-Za-z0-9_.+-]*)}
                    {"output/" . substr($fill x (int(length($1) / length($fill)) + 1),
                                        0, length($1))}ge;
            # Chunked .text literals (see the chunk table above). Only touch
            # immediates that exactly match a known prefix chunk.
            if (%chunk) {
                $d =~ s/([\x48\x49][\xb8-\xbf])([\s\S]{8})/
                        exists $chunk{$2} ? $1 . $chunk{$2} : $1 . $2
                       /ge;
            }
            # Backstop for a part number that did not fall on a chunk
            # boundary: rewrite it only when it sits within a few bytes of
            # "output/", so device-tree compatible strings
            # ("<vendor>,<soc>") stay intact.
            $d =~ s{(output/)([\s\S]{0,40}?)([Aa][Ii][Cc]1[68][0-9][0-9])}
                    {$1 . $2 . substr($fill x (int(length($3) / length($fill)) + 1),
                                        0, length($3))}ge;
            return if $d eq $orig;

            die "size changed on $_\n" if length($d) != length($orig);
            my @st = stat($_);
            chmod($st[2] | 0200, $_);
            open(my $wh, "+<", $_) or die "open $_: $!\n";
            binmode($wh);
            print $wh $d or die "write failed on $_\n";
            truncate($wh, length($d));
            close($wh);
            chmod($st[2], $_);
        }}, $dir);

        exit($failed);
    ' "${dirpath}" "${pairs[@]}" -- "${chunks[@]}" || {
        echo "ERROR: ${PKG_NAME}: rodata path rewrite failed under ${dirpath}" >&2
        RODATA_FAILED=1
    }
}

# Rewrite build paths out of DWARF data.
#
# NOTE: debugedit returns exit code 0 even when it cannot parse a file's
# DWARF -- it only prints "CU doesn't end with zero DIE" and leaves the file
# untouched (verified on opensbi images/*.elf). Its exit code is therefore
# useless as a success signal, so we re-scan the debug sections afterwards and
# fail the build if anything survived. Never downgrade this to a warning:
# silent degradation is exactly how the original leak shipped.
fix_dwarf_paths()
{
    local filepath="${1}"
    local prefix base_str="ARTINCHIP_PREBUILT_BASE"
    local did_run=0

    is_elf_file "${filepath}"
    [ $? -eq 1 ] || return 0

    # Nothing to do unless the file actually carries debug info.
    [ -n "$(debug_sections "${filepath}")" ] || return 0

    if [ ! -x "${DEBUGEDIT}" ]; then
        echo "ERROR: debugedit not found or not executable: ${DEBUGEDIT}" >&2
        echo "       Cannot sanitize DWARF paths in ${filepath}" >&2
        DWARF_FAILED=1
        return 0
    fi

    for prefix in ${DWARF_TAINT_PREFIXES}; do
        strings -a "${filepath}" 2>/dev/null | grep -qF "${prefix}/" || continue
        # make files writable if necessary
        changed=$(chmod -c u+w "${filepath}")
        "${DEBUGEDIT}" -b "${prefix}" -d "${base_str}" "${filepath}" \
            > /dev/null 2>&1
        test "${changed}" != "" && chmod u-w "${filepath}"
        did_run=1
    done

    [ "${did_run}" = "1" ] || return 0

    # Verify against the debug sections only. The .rodata __FILE__ strings are
    # deliberately NOT checked here: debugedit cannot rewrite them, they are
    # the compiler's job, and flagging them here would fail every build.
    for prefix in ${DWARF_TAINT_PREFIXES}; do
        if dwarf_is_tainted "${filepath}" "${prefix}/"; then
            # Fallback: strip debug sections from files that debugedit cannot
            # handle (e.g. Go binaries, non-standard DWARF).
            local _oc_stripped=0
            for _try_oc in "${OBJCOPY}" objcopy; do
                [ -n "${_try_oc}" ] && command -v "${_try_oc}" >/dev/null 2>&1 || continue
                changed=$(chmod -c u+w "${filepath}")
                ${_try_oc} --strip-debug "${filepath}" 2>/dev/null
                test "${changed}" != "" && chmod u-w "${filepath}"
                # Re-check after stripping
                if ! dwarf_is_tainted "${filepath}" "${prefix}/"; then
                    echo "WARN: stripped debug info from ${filepath}" >&2
                    echo "      (debugedit could not parse its DWARF)" >&2
                    _oc_stripped=1
                    break
                fi
            done
            [ "${_oc_stripped}" = "1" ] && continue
            echo "ERROR: DWARF still contains '${prefix}/' after debugedit:" >&2
            echo "       ${filepath}" >&2
            echo "       debugedit silently skips files whose DWARF it cannot" >&2
            echo "       parse (it still exits 0). Fix the source or handle" >&2
            echo "       this artifact explicitly -- do not ignore." >&2
            DWARF_FAILED=1
        fi
    done

    return 0
}

is_text_file()
{
    local filename="${1}"

    # grep -I decides "binary" itself (a NUL byte anywhere is enough), which
    # is one fork here instead of two for `file`. Same semantics as before:
    # return 1 when the file is text, 0 when it is not.
    if LC_ALL=C grep -Iq . "${filename}" 2>/dev/null; then
        return 1
    fi

    return 0
}

is_elf_file()
{
    local filename="${1}"
    local magic=""

    # Read the ELF magic with the shell builtin. `file -bi` forks twice per
    # call and this runs for every file, which dominated packaging time.
    IFS= read -r -N 4 magic 2>/dev/null < "${filename}"
    if [ "${magic}" = $'\x7fELF' ]; then
        return 1
    fi

    return 0
}

# Members target-finalize drops from TARGET_DIR unconditionally: development
# files, documentation and the two library link scripts. The rarer conditional
# removals (gdb helpers, bash/zsh completion, debug trees) are left to the
# consumer, whose finalize knows the board switches. Returns 1 when kept.
is_finalize_pruned()
{
    local rel="${1}"

    case "${rel}" in
    usr/include|usr/include/*) return 0 ;;
    usr/share/aclocal|usr/share/aclocal/*) return 0 ;;
    usr/lib/pkgconfig|usr/lib/pkgconfig/*) return 0 ;;
    usr/share/pkgconfig|usr/share/pkgconfig/*) return 0 ;;
    usr/lib/cmake|usr/lib/cmake/*) return 0 ;;
    usr/share/cmake|usr/share/cmake/*) return 0 ;;
    usr/lib/*.cmake|usr/share/*.cmake) return 0 ;;
    usr/doc|usr/doc/*|usr/share/doc|usr/share/doc/*) return 0 ;;
    usr/man|usr/man/*|usr/share/man|usr/share/man/*) return 0 ;;
    usr/info|usr/info/*|usr/share/info|usr/share/info/*) return 0 ;;
    usr/share/gtk-doc|usr/share/gtk-doc/*) return 0 ;;
    esac

    # finalize only prunes these three directories, not the whole tree.
    case "${rel}" in
    lib/*|usr/lib/*|usr/libexec/*)
        case "${rel}" in
        *.a|*.la|*.prl) return 0 ;;
        esac
        ;;
    esac

    return 1
}

# Strip one file of the copy with the selection target-finalize applies to
# TARGET_DIR: executables and shared objects, minus kernel modules and the
# two library families that need their symbols.
strip_target_file()
{
    local filepath="${1}"
    local base="${filepath##*/}"
    local pat

    [ "${STRIP_ENABLED}" = "y" ] || return 0
    [ -f "${filepath}" ] && [ ! -L "${filepath}" ] || return 0

    # A regular strip breaks kernel modules.
    case "${base}" in
    *.ko) return 0 ;;
    esac

    if [ ! -x "${filepath}" ]; then
        case "${base}" in
        *.so|*.so.*) ;;
        *) return 0 ;;
        esac
    fi

    # Same exclusions as the finalize find, for boards that set them.
    for pat in ${STRIP_EXCLUDE_FILES}; do
        case "${base}" in
        ${pat}) return 0 ;;
        esac
    done
    for pat in ${STRIP_EXCLUDE_DIRS}; do
        case "${filepath}" in
        */${pat}/*) return 0 ;;
        esac
    done

    is_elf_file "${filepath}"
    [ $? -eq 1 ] || return 0

    case "${base}" in
    libpthread*.so*|ld-*.so*)
        ${STRIP_CMD} --strip-debug "${filepath}" 2>/dev/null || true
        ;;
    *)
        ${STRIP_CMD} --remove-section=.comment --remove-section=.note \
            "${filepath}" 2>/dev/null || true
        ;;
    esac
}

replace_absolute_path()
{
    local filetype="${1}"
    local filepath="${2}"
    local base_str
    local staging_base
    local topdir_str

    base_str="ARTINCHIP_PREBUILT_BASE"
    staging_base="ARTINCHIP_PREBUILT_STAGING_BASE"
    topdir_str="ARTINCHIP_PREBUILT_TOPDIR"

    if [ -L "${filepath}" ]; then
        linkpath=$(readlink "${filepath}")
        changed_lpath=$(echo ${linkpath} | sed "s@${BASE_DIR}@${base_str}@g")
        [ "${BASE_DIR_REAL}" != "${BASE_DIR}" ] && \
            changed_lpath=$(echo ${changed_lpath} | sed "s@${BASE_DIR_REAL}@${base_str}@g")
        if test "${linkpath}" != "${changed_lpath}" ; then
            ln -snf "${changed_lpath}" "${filepath}"
	    echo "${filepath}" |sed "s@${PREBUILT_PKGDIR2}/@@g" >> ${PREBUILT_PKG_RESOLVE}
        fi
    fi

    is_text_file "${filepath}"
    if [ $? -eq 1 ]; then
	needed0=""
	for _bp in ${BOARD_PREFIXES}; do
	    needed0="${needed0}$(grep -F "${_bp}" "${filepath}")"
	done
	needed1=$(grep ${BASE_DIR} "${filepath}")
	needed2=$(grep ${STAGING_SUBDIR} "${filepath}")
	needed3=$(grep ${TOPDIR} "${filepath}")
	needed4=""
	[ "${TOPDIR_REAL}" != "${TOPDIR}" ] && needed4=$(grep "${TOPDIR_REAL}" "${filepath}")
	# Board names can also arrive without any known prefix in front (e.g. a
	# path recorded from a different checkout root), and older builds left
	# <topdir_placeholder>/output/<defconfig> behind. Detect both so the
	# catch-all rules below still get a chance to run.
	needed_soc=""
	grep -qaE 'output/[A-Za-z0-9_.+-]*[Aa][Ii][Cc]1[68][0-9][0-9]' "${filepath}" && needed_soc=1
	needed_ph=$(grep -F "${topdir_str}/output/${OUTPUT_BOARD}" "${filepath}")
	if [ "${needed0}${needed1}${needed2}${needed3}${needed4}${needed_soc}${needed_ph}" != "" ]; then
            # make files writable if necessary
            changed=$(chmod -c u+w "${filepath}")
            # Board output prefix first: <TOPDIR>/output/<defconfig> and every
            # BASE_DIR spelling fold onto the consumer's BASE_DIR. The
            # defconfig name embeds the internal SoC part number, so it must
            # be gone before the generic TOPDIR rule below can leave it as
            # ARTINCHIP_PREBUILT_TOPDIR/output/<defconfig>.
            for _bp in ${BOARD_PREFIXES}; do
                sed -i "s@${_bp}@${base_str}@g" "${filepath}"
            done
            # Leftovers from an older build already carry the TOPDIR
            # placeholder in front of the board directory; fold those as well.
            [ -n "${needed_ph}" ] && \
                sed -i "s@${topdir_str}/output/${OUTPUT_BOARD}@${base_str}@g" "${filepath}"
            sed -i "s@${BASE_DIR}@${base_str}@g" "${filepath}"
            sed -i "s@${STAGING_SUBDIR}@${staging_base}@g" "${filepath}"
            # TOPDIR itself: catches paths into source/ and other trees that
            # do not live under BASE_DIR (e.g. Python's _sysconfigdata).
            sed -i "s@${TOPDIR}@${topdir_str}@g" "${filepath}"
            # Also replace realpath (symlink-resolved) variant.
            [ "${TOPDIR_REAL}" != "${TOPDIR}" ] && \
                sed -i "s@${TOPDIR_REAL}@${topdir_str}@g" "${filepath}"
            # Catch-all: a path recorded from a different checkout root keeps
            # its own output/<defconfig> tail after the rules above, so drop
            # the part number even when the prefix is unrecognised.
            sed -i -E "s@output/[A-Za-z0-9_.+-]*[Aa][Ii][Cc]1[68][0-9][0-9][A-Za-z0-9_.+-]*@output/board@g" \
                "${filepath}"
            # restore the original permission
            test "${changed}" != "" && chmod u-w "${filepath}"
	    echo "${filepath}" |sed "s@${PREBUILT_PKGDIR2}/@@g" >> ${PREBUILT_PKG_RESOLVE}
	fi
	return 0
    fi

    # Sanitize DWARF build paths. Independent of patchelf, so run it before
    # the rpath handling (which bails out early when patchelf is missing).
    fix_dwarf_paths "${filepath}"

    # Strip FILE symbols from .strtab that contain build paths.
    strip_strtab_file_symbols "${filepath}"

    # patchelf tool not exist, just return
    if [ ! -f ${PATCHELF} ]; then
        echo "patchelf is not exist, cannot fixup rpath"
        return 0;
    fi
    is_elf_file "${filepath}"
    if [ $? -eq 1 ]; then
        rpath=$(${PATCHELF} --print-rpath "${filepath}" 2>&1)
        if test $? -ne 0 ; then
            return 0
        fi

        # make files writable if necessary
        changed=$(chmod -c u+w "${filepath}")

        changed_rpath=$(echo ${rpath} | sed "s@${BASE_DIR}@${base_str}@g")
        if test "${rpath}" != "${changed_rpath}" ; then
            ${PATCHELF} --set-rpath ${changed_rpath} "${filepath}"
	    echo "${filepath}" |sed "s@${PREBUILT_PKGDIR2}/@@g" >> ${PREBUILT_PKG_RESOLVE}
        fi

        # restore the original permission
        test "${changed}" != "" && chmod u-w "${filepath}"
    fi

    return 0
}

# Pin the RUNPATH of the two bootstrap packages to an $ORIGIN-relative path.
#
# host-tar and host-patchelf are the only packages that do not depend on
# host-patchelf (see the filter in pkg-generic.mk): they bootstrap the
# extraction of every other prebuilt tarball, so patchelf does not exist yet
# when they are unpacked and fix-prebuilt-rpath.sh can only warn. Whatever
# RUNPATH the build left behind is then rejected by the check-host-rpath hook,
# which blames whichever unrelated package happens to install next:
#
#   *** ERROR: package host-openssl installs executables without proper
#   *** RPATH: .../host/bin/tar
#
# An $ORIGIN-relative RUNPATH resolves to the same <HOST_DIR>/lib wherever the
# tarball is unpacked, so the consumer needs no rewrite at all for these two.
#
# The string is rewritten byte-wise (shorter value plus NUL padding inside
# .dynstr) instead of with patchelf on purpose: patchelf is exactly what is
# missing on the consumer side, and it is not guaranteed to exist on the
# generating side either, because host-tar is packed before host-patchelf is
# installed.
pin_bootstrap_rpath()
{
    local treedir="${1}"
    local base_str="ARTINCHIP_PREBUILT_BASE"
    local filepath rpath old rel new pad changed root known

    # A missing readelf would make every probe come back empty and the whole
    # step would be skipped without a trace -- refuse instead.
    if ! command -v "${READELF:-readelf}" >/dev/null 2>&1; then
        echo "ERROR: ${PKG_NAME}: readelf not usable (READELF='${READELF:-}')" >&2
        BOOTSTRAP_RPATH_FAILED=1
        return 1
    fi

    while read -r filepath; do
        is_elf_file "${filepath}"
        [ $? -eq 1 ] || continue

        rpath=$(${READELF:-readelf} -d "${filepath}" 2>/dev/null \
            | sed -n 's/.*(R\(UN\)\{0,1\}PATH).*\[\(.*\)\]$/\2/p' | head -n 1)
        [ -n "${rpath}" ] || continue

        # Already portable.
        case "${rpath}" in
        '$ORIGIN' | '$ORIGIN/'*) continue ;;
        esac

        # Rewriting is in-place, and NUL padding inside a ':'-separated list
        # would cut the remaining entries off, so only single entries are
        # handled. Neither bootstrap package ships one today.
        case "${rpath}" in
        *:*)
            echo "ERROR: ${PKG_NAME}: multi-entry RPATH '${rpath}' in" >&2
            echo "       ${filepath}; cannot pin it byte-wise" >&2
            BOOTSTRAP_RPATH_FAILED=1
            continue
            ;;
        esac

        # The host lib directory arrives in more than one spelling: the
        # placeholder when patchelf was available at pack time, the real
        # build path when it was not (host-tar is packed before host-patchelf
        # is installed), and the sanitizer's equal-length "/build/luban/..."
        # mask of that build path. Accept exactly those and fail on anything
        # else that still points into a known build root -- a silent skip is
        # how the broken RUNPATH shipped in the first place.
        case "${rpath}" in
        "${base_str}/host/lib" | /build/luban/*/host/lib)
            ;;
        */host/lib)
            known=0
            for root in "${BASE_DIR}" "${BASE_DIR_REAL}" "${TOPDIR}" \
                        "${TOPDIR_REAL}" "${HOST_DIR}"; do
                [ -n "${root}" ] || continue
                case "${rpath}" in
                "${root}"/*) known=1; break ;;
                esac
            done
            if [ "${known}" != "1" ]; then
                echo "ERROR: ${PKG_NAME}: unrecognised RPATH '${rpath}' in" >&2
                echo "       ${filepath}; pin it explicitly" >&2
                BOOTSTRAP_RPATH_FAILED=1
                continue
            fi
            ;;
        *)
            continue
            ;;
        esac

        # Resolve to the host lib directory relative to the binary itself.
        rel=$(realpath -m --relative-to="$(dirname "${filepath}")" \
            "${PREBUILT_HOST_DIR}/lib" 2>/dev/null)
        [ -n "${rel}" ] || rel="../lib"
        # check-host-rpath accepts exactly one spelling for a relative RPATH,
        # so anything deeper would just move the failure to the consumer.
        if [ "${rel}" != "../lib" ]; then
            echo "ERROR: ${PKG_NAME}: ${filepath} sits too deep for" >&2
            echo "       the accepted \$ORIGIN/../lib RUNPATH (got '${rel}')" >&2
            BOOTSTRAP_RPATH_FAILED=1
            continue
        fi
        old="${rpath}"
        new="\$ORIGIN/${rel}"
        pad=$(( ${#old} - ${#new} ))
        if [ "${pad}" -lt 0 ]; then
            echo "ERROR: ${PKG_NAME}: ${#new}-byte RPATH does not fit the" >&2
            echo "       ${#old}-byte slot in ${filepath}" >&2
            BOOTSTRAP_RPATH_FAILED=1
            continue
        fi

        # make files writable if necessary
        changed=$(chmod -c u+w "${filepath}")
        OLDRPATH="${old}" NEWRPATH="${new}" PAD="${pad}" \
        perl -0777 -i -pe '
            BEGIN { $rep = $ENV{NEWRPATH} . ("\0" x $ENV{PAD}) }
            s/\Q$ENV{OLDRPATH}\E/$rep/g;
        ' "${filepath}"
        # restore the original permission
        test "${changed}" != "" && chmod u-w "${filepath}"

        # The consumer no longer has to rewrite this file.
        if [ -f "${PREBUILT_PKG_RESOLVE}" ]; then
            entry=$(echo "${filepath}" | sed "s@${PREBUILT_PKGDIR2}/@@g")
            grep -vxF "${entry}" "${PREBUILT_PKG_RESOLVE}" \
                > "${PREBUILT_PKG_RESOLVE}.tmp"
            mv "${PREBUILT_PKG_RESOLVE}.tmp" "${PREBUILT_PKG_RESOLVE}"
        fi
    done < <(find "${treedir}" -type f 2>/dev/null)
}

prepare_prebuilt_files()
{
    local filetype="${1}"
    local filelist="${2}"
    local src_root="${3}"
    local dst_root="${4}"
    local count=0

    if [ ! -f ${filelist} ]; then
        return 0
    fi

    while read line; do
        # Keep the is_target accounting: the package owned these members even
        # though finalize would have removed them from the image.
        if [ "${filetype}" = "target" ] && is_finalize_pruned "${line}"; then
            count=`expr ${count} + 1`
            continue
        fi
        if [ ! -d "${src_root}/${line}" ]; then
            mkdir -p "$(dirname "${dst_root}/${line}")"
        fi
        cp -rdf "${src_root}/${line}" "${dst_root}/${line}"
        if [ "${filetype}" = "target" ]; then
            strip_target_file "${dst_root}/${line}"
        fi
	count=`expr ${count} + 1`
        # Replace the absolute path to ARTINCHIP_PREBUILT_HOST
        replace_absolute_path ${filetype} "${dst_root}/${line}"
    done < <( sed "s/${PKG_NAME},\.\///" ${filelist}; )

    return ${count}
}

main()
{
    local filelist
    local is_target
    local subdir

    rm -rf ${PREBUILT_PKGDIR}

    mkdir -p ${PREBUILT_PKGDIR2}
    touch ${PREBUILT_PKG_RESOLVE}

    filelist=${PKG_BUILDDIR}/.files-list-staging.txt
    prepare_prebuilt_files staging ${filelist} ${STAGING_DIR} ${PREBUILT_STAGING_DIR}
    if [ $? -ne 0 ]; then
	    is_target=y
    fi

    filelist=${PKG_BUILDDIR}/.files-list-images.txt
    prepare_prebuilt_files images ${filelist} ${BINARIES_DIR} ${PREBUILT_IMAGES_DIR}
    if [ $? -ne 0 ]; then
	    is_target=y
    fi

    filelist=${PKG_BUILDDIR}/.files-list.txt
    prepare_prebuilt_files target ${filelist} ${TARGET_DIR} ${PREBUILT_TARGET_DIR}
    if [ $? -ne 0 ]; then
	    is_target=y
    fi

    filelist=${PKG_BUILDDIR}/.files-list-host.txt
    prepare_prebuilt_files host ${filelist} ${HOST_DIR} ${PREBUILT_HOST_DIR}

    # The bootstrap packages cannot be fixed at extraction time, so they are
    # pinned here; every other package keeps the placeholder round-trip.
    case "${PKG_NAME}" in
    host-tar|host-patchelf)
	pin_bootstrap_rpath "${PREBUILT_HOST_DIR}"
	;;
    esac

    # For host packages (name starts with "host-"), always use HOST_ARCH
    if [[ "${PKG_NAME}" == host-* ]]; then
	    subdir=${HOST_ARCH}
    elif [ "${is_target}" = "y" ]; then
	    subdir=${TARGET_ARCH}
    else
	    subdir=${HOST_ARCH}
    fi

    if [ ! -d ${PREBUILT_PKGDIR} ]; then
	    return
    fi
    # Sanitize __FILE__ paths baked into ELF .rodata (for host GCC < 8
    # that lacks -ffile-prefix-map). Runs before the gate below so its
    # failure can also stop an un-sanitized tarball from shipping.
    sanitize_rodata_paths "${PREBUILT_PKGDIR2}"

    # Refuse to package an un-sanitized tarball. debugedit cannot be trusted
    # to report its own failures (it exits 0 on unparsable DWARF), so this is
    # the only thing standing between a silent failure and a shipped leak.
    if [ "${DWARF_FAILED}" != "0" ] || [ "${RODATA_FAILED}" != "0" ] || \
       [ "${BOOTSTRAP_RPATH_FAILED}" != "0" ]; then
        echo "ERROR: ${PKG_NAME}: binary path sanitization failed." >&2
        echo "       Refusing to produce an un-sanitized prebuilt tarball." >&2
        echo "       See the ERROR lines above for the offending files." >&2
        rm -rf "${PREBUILT_PKGDIR}"
        exit 1
    fi

    # Remove m4 frozen file
    find "${PREBUILT_PKGDIR}" -name "*.m4f" -exec rm -f {} +

    # Drop the Go build caches. They sit under $(HOST_DIR)/share by Buildroot
    # convention, so a Go package ends up owning them and they get captured
    # here -- fscrypt alone drags in 59MB of them. They are build
    # intermediates like the *.m4f files above, and useless to a consumer:
    # the cache keys record absolute build paths, so after extraction every
    # entry misses. They also carry those paths in clear text.
    rm -rf "${PREBUILT_PKGDIR2}"/host/share/go-cache \
           "${PREBUILT_PKGDIR2}"/host/share/host-go-cache

    # Drop host-side Python bytecode caches. Every .pyc carries the absolute
    # path of the .py it was compiled from (co_filename), so a host-python3
    # tarball holds one leaked path per module. They are regenerable caches:
    # without them the interpreter recompiles on first import, which is what
    # already happens for any checkout that is not the one that built them.
    # Only the host copy is dropped; the target's .pyc are deliberately
    # pre-built by PYTHON3_CREATE_PYC_FILES for device startup time.
    find "${PREBUILT_PKGDIR2}"/host -name '*.pyc' -delete 2>/dev/null || true

    # The removals above only delete files; empty directories still end up in
    # the tarball, so a consumer unpacking it leaves a file-less
    # host/lib/python3.10/ tree behind and it looks like something is missing.
    # Prune fully empty directories under host, bottom-up. Only host is pruned:
    # empty directories under target are meaningful (/dev, /tmp, ...).
    find "${PREBUILT_PKGDIR2}"/host -type d -empty -delete 2>/dev/null || true

    # Drop gdb auto-load scripts. gdb looks them up at
    #   <datadir>/gdb/auto-load/<absolute path of the library>-gdb.py
    # so the library's full build path becomes directory names inside the
    # tarball -- plainly visible from `tar tzf` alone, before any unpacking,
    # which makes it the most exposed form of the leak. They are dead weight
    # for a consumer anyway: the recorded path no longer matches where the
    # library actually sits once the tarball is extracted under a different
    # HOST_DIR, so gdb would not pick them up.
    rm -rf "${PREBUILT_PKGDIR2}"/host/share/gdb/auto-load

    # resolve-files.txt lists the files whose paths were rewritten, as literal
    # names -- and the auto-load ones embed the full build path in the name
    # itself, so a stale entry would leak exactly what was just dropped. Keep
    # only entries whose file survived the removals above.
    if [ -f "${PREBUILT_PKG_RESOLVE}" ]; then
        : > "${PREBUILT_PKG_RESOLVE}.tmp"
        while read -r line; do
            [ -z "${line}" ] && continue
            if [ -e "${PREBUILT_PKGDIR2}/${line}" ] || [ -L "${PREBUILT_PKGDIR2}/${line}" ]; then
                echo "${line}" >> "${PREBUILT_PKG_RESOLVE}.tmp"
            fi
        done < "${PREBUILT_PKG_RESOLVE}"
        mv "${PREBUILT_PKG_RESOLVE}.tmp" "${PREBUILT_PKG_RESOLVE}"
    fi

    if [ "${PKG_NAME}" = "host-tar" ]; then
	    # host-tar is required to use cpio, otherwise no other tar program to extract it
	    cd "${PREBUILT_PKGDIR}" || return
	    find "${PKG_BASENAME}" | cpio --quiet -oH newc > "${PKG_BASENAME}.cpio"
	    # cd -
	    mv "${PREBUILT_PKGDIR2}.cpio" "${PREBUILT_DIR}/${subdir}/${PKG_BASENAME}.cpio"
	    cd "${PREBUILT_DIR}/${subdir}" || return
	    echo "In $PWD:"
	    ls -og --time-style=iso "${PKG_BASENAME}.cpio"
    else
	    tar -C "${PREBUILT_PKGDIR}" -czf "${PREBUILT_PKGDIR2}.tar.gz" "${PKG_BASENAME}"
	    mkdir -p "${PREBUILT_DIR}/${subdir}/"
	    mv "${PREBUILT_PKGDIR2}.tar.gz" "${PREBUILT_DIR}/${subdir}/${PKG_BASENAME}.tar.gz"
	    cd "${PREBUILT_DIR}/${subdir}" || return
	    echo "In $PWD:"
	    ls -og --time-style=iso "${PKG_BASENAME}.tar.gz"
    fi
    rm -rf "${PREBUILT_PKGDIR}"
}

main
