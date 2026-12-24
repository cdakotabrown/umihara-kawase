#!/bin/sh
# C against the ROM's own code (in a small 65816 interpreter) on invented states. Run from anywhere. Exit status 1 = a difference.
#   run.sh [calls per object/enemy routine] [line seeds per mode] [seed] [objects|line|caps|all] [calls per routine of caps]
# objects: objects, enemies, small bodies (objects/fuzz.c)   line: the fishing line, frame by frame (line.c)
# caps: every routine that has a functest test, from its captures, seeking out branches not seen before (caps.c)
# Needs build/cap/objects_snaps.bin (WRAM snapshots) and the captures of tools/functest.py.
# JOBS=6: processes at a time. EMU_COVER_DIR=folder: note there which ROM instructions ran (tools/coverage.py), in files whose names end in $EMU_COVER_TAG.
# CAPS_DUMP=folder: states on which caps differs.
cd "$(dirname "$0")/../.." || exit 1
N=${1:-3000}; L=${2:-300}; SEED=${3:-0}; WHAT=${4:-all}; CALLS=${5:-$N}; JOBS=${JOBS:-6}; TMP=${TMPDIR:-build/scratch/checks}; mkdir -p $TMP; T=$(mktemp -d -p $TMP); trap 'rm -rf "$T"' EXIT
LIMIT=${LIMIT:-600}
want() { [ "$WHAT" = all ] || [ "$WHAT" = "$1" ]; }
mkdir -p build/fuzz
( flock 9; make -s -j$JOBS -f tools/fuzz/fuzz.mk "$WHAT" && for p in objects enemies smallbody caps line; do [ ! -e build/fuzz/$p ] || cp build/fuzz/$p $T/; done ) 9>build/fuzz/lock || { echo "FAILED: does not compile"; exit 1; }
run() { # name, command ...
  n=$1; shift; echo "${EMU_COVER_DIR:+EMU_COVER=$EMU_COVER_DIR/$n$EMU_COVER_TAG.map} timeout $LIMIT $T/$* > $T/$n.txt 2>&1 || echo 'STOPPED: $n' >> $T/$n.txt"; }
{ if want objects; then
    for p in 0 1 2 3; do run enemies$p enemies build/cap/objects_snaps.bin $N $p/4 $SEED; done
    run objects objects build/cap/objects_snaps.bin $N 0/1 $SEED; run smallbody smallbody build/cap/objects_snaps.bin $N 0/1 $SEED
  fi
  want line && for m in 0 1 2 3 4 5 6 7 8 9; do run line$m line build/cap/80C84B.cap $((SEED * 100000)) $((SEED * 100000 + L)) $m; done
  want caps && for p in 0 1 2 3 4 5; do run caps$p caps $CALLS $p/6 $SEED; done
} | xargs -d '\n' -P $JOBS -I{} sh -c '{}'
FAILED=0
grep -hE '^fuzz.* bad [1-9]|^STOPPED|signal|MISMATCH [1-9]|ours-only hang [1-9]|no way out [1-9]' $T/*.txt && FAILED=1
[ $FAILED = 1 ] && grep -hE '^ ' $T/*.txt | head -60
count() { # name, files: adds up the calls that ended the same
  cat $2 | awk -v a=$1 '/^fuzz/{n++; for(i=1;i<NF;i++)if($i=="ok")c+=$(i+1)} END{printf "%s: %d routines, %d calls the same\n",a,n,c; exit !n}' || FAILED=1; }
want objects && for a in objects enemies smallbody; do count $a "$T/$a*.txt"; done
want caps && count caps "$T/caps?.txt"
want line && { grep -h compared $T/line*.txt | awk '{for(i=1;i<NF;i++)if($i=="compared")c+=$(i+1)} END{printf "line: %d frames the same in %d kinds of terrain\n",c,NR; exit !NR}' || FAILED=1; }
exit $FAILED
