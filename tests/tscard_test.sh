#!/bin/sh
# The card's own reading of a transport stream (container 3) or tspack's,
# on the host: transport streams made by ffmpeg, probed by vprobe.c, and
# tsp_card_why's answer for each against what the ZZ9000's firmware would
# play (the first program's first MPEG video and first MPEG audio).
#   tests/tscard_test.sh BUILD_DIR HOST_PROGRAM
set -e
D="$1"
P="$2"
mkdir -p "$D"
cd "$D"
q="-hide_banner -loglevel error -y"
v="-f lavfi -i testsrc=size=352x288:rate=25 -t 2"
s1="-f lavfi -i sine=frequency=440 -t 2"
s2="-f lavfi -i sine=frequency=660 -t 2"
m2="-c:v mpeg2video -b:v 2M -g 12"
"$P"
ffmpeg $q $v $s1 $m2 -c:a mp2 -f mpegts mp2.ts
ffmpeg $q $v $s1 -c:v mpeg1video -b:v 1M -c:a mp2 -f mpegts mpeg1.ts
# (M2TS as ffmpeg makes it: its MP2 a private stream, type 06, which the
# card does not follow: it would play it silent)
ffmpeg $q $v $s1 $m2 -c:a mp2 -f mpegts -mpegts_m2ts_mode 1 mp2.m2ts
ffmpeg $q $v $m2 -f mpegts -mpegts_m2ts_mode 1 alone.m2ts
ffmpeg $q $v $m2 -f mpegts alone.ts
ffmpeg $q $v $s1 $m2 -c:a ac3 -f mpegts ac3.ts
ffmpeg $q $v $s1 $m2 -c:a ac3 -f mpegts -mpegts_flags system_b ac3dvb.ts
ffmpeg $q $v $s1 $s2 -map 0:v -map 1:a -map 2:a $m2 -c:a:0 ac3 -c:a:1 mp2 -f mpegts ac3mp2.ts
ffmpeg $q $v $s1 $s2 -map 0:v -map 1:a -map 2:a $m2 -c:a:0 mp2 -c:a:1 ac3 -f mpegts mp2ac3.ts
ffmpeg $q $v $s1 $s2 -map 0:v -map 1:a -map 2:a $m2 -c:a mp2 -f mpegts mp2mp2.ts
ffmpeg $q $v $s1 $m2 -c:a aac -f mpegts aac.ts
set -- mp2.ts card mpeg1.ts card mp2.m2ts repack alone.m2ts card alone.ts card ac3.ts repack ac3dvb.ts repack \
    ac3mp2.ts repack mp2ac3.ts card mp2mp2.ts card aac.ts card
if ffmpeg -hide_banner -encoders 2>/dev/null | grep -q libmp3lame; then
    ffmpeg $q $v $s1 $m2 -c:a libmp3lame -f mpegts mp3.ts
    set -- "$@" mp3.ts card
fi
if ffmpeg -hide_banner -encoders 2>/dev/null | grep -q libx264; then
    ffmpeg $q $v $s1 -c:v libx264 -c:a mp2 -f mpegts h264.ts
    set -- "$@" h264.ts repack
fi
"$P" "$@"
