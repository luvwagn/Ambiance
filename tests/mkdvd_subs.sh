#!/bin/sh
# DVD-Video images with subtitles, for trying the ZZ9000's subpicture layer
# (stream.c's cs_*) in Amiberry or on a card: made with ffmpeg, spumux and
# dvdauthor (dvdauthor package) and mkisofs (genisoimage). Not kept in the
# repository; nothing copyrighted in them.
#
#   one title, 8 s, PAL 720 x 576 4:3 (a test pattern), MPEG-1 layer II
#   stereo sound (Amiberry's card plays no AC-3); one subpicture stream,
#   "en", with three subtitles:
#     1.0-3.0 s  a white bar at the bottom              (not forced)
#     3.5-5.5 s  a yellow bar at the top                (forced)
#     6.0-7.5 s  a white bar with a red edge, bottom    (not forced)
#
#   subs-on.iso   the disc turns the subtitles on: all three show
#   subs-off.iso  the disc leaves them off: only the forced one shows
#
#   tests/mkdvd_subs.sh out-dir     -> out-dir/subs-on.iso, subs-off.iso
set -e
out=${1:-build/dvdsubs}
mkdir -p "$out"
cd "$out"
ff="ffmpeg -v error -y"
$ff -f lavfi -i "testsrc=s=720x576:r=25:d=8" -f lavfi -i "sine=f=440:r=48000:d=8" \
    -target pal-dvd -b:v 2000k -c:a mp2 -ac 2 -b:a 192k title.mpg
blank="color=c=black@0:s=720x576,format=rgba"
$ff -f lavfi -i "$blank" -frames:v 1 -vf "drawbox=x=160:y=470:w=400:h=40:c=white@1:t=fill" sub1.png
$ff -f lavfi -i "$blank" -frames:v 1 -vf "drawbox=x=160:y=60:w=400:h=40:c=yellow@1:t=fill" sub2.png
$ff -f lavfi -i "$blank" -frames:v 1 \
    -vf "drawbox=x=160:y=470:w=400:h=40:c=white@1:t=fill,drawbox=x=160:y=470:w=400:h=40:c=red@1:t=4" sub3.png
cat > subs.xml <<'EOF'
<subpictures><stream>
 <spu start="00:00:01.00" end="00:00:03.00" image="sub1.png"/>
 <spu start="00:00:03.50" end="00:00:05.50" image="sub2.png" force="yes"/>
 <spu start="00:00:06.00" end="00:00:07.50" image="sub3.png"/>
</stream></subpictures>
EOF
spumux -v 0 subs.xml < title.mpg > title_subs.mpg 2> spumux.log
for mode in on off; do
    if [ $mode = on ]; then pre="subtitle=64;"; else pre="subtitle=0;"; fi
    cat > dvd_$mode.xml <<EOF
<dvdauthor dest="DVD_$mode">
 <vmgm><fpc>jump title 1;</fpc></vmgm>
 <titleset>
  <titles>
   <video format="pal" aspect="4:3"/>
   <audio lang="en"/>
   <subpicture lang="en"/>
   <pgc>
    <pre>$pre</pre>
    <vob file="title_subs.mpg" chapters="0"/>
   </pgc>
  </titles>
 </titleset>
</dvdauthor>
EOF
    rm -rf DVD_$mode
    VIDEO_FORMAT=PAL dvdauthor -x dvd_$mode.xml > dvdauthor_$mode.log 2>&1
    mkisofs -quiet -dvd-video -V AMB_SUBS_$(echo $mode | tr a-z A-Z) -o subs-$mode.iso DVD_$mode
done
ls -l subs-on.iso subs-off.iso
