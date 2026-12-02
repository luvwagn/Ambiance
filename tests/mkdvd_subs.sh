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
#   menus.iso     the same title behind menus, every sound MPEG:
#     menu 1, a still (pause inf): "subtitles on" at (100,200)-(320,280)
#       plays the title with them on, "motion menu" at (400,200)-(620,280)
#       goes to menu 2; left/right between them
#     menu 2, 3 s of moving pictures looping (no pause): "subtitles off"
#       at (260,150)-(460,230) plays the title with them off (the forced
#       one only), "back" at (260,350)-(460,430) to menu 1; up/down
#     the title's end: back to menu 1
#   Button colours: dvdauthor leaves them empty, so they are set in the
#   NAV packs afterwards (as extras/dvdnav/tests/mkdvd.sh does).
#
#   tests/mkdvd_subs.sh out-dir   -> out-dir/subs-on.iso, subs-off.iso, menus.iso
set -e
out=${1:-build/dvdsubs}
mkdir -p "$out"
cd "$out"
ff="ffmpeg -v error -y"
$ff -f lavfi -i "testsrc=s=720x576:r=25:d=8" -f lavfi -i "sine=f=440:r=48000:d=8" \
    -target pal-dvd -aspect 4:3 -b:v 2000k -c:a mp2 -ac 2 -b:a 192k title.mpg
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
# the menus: backgrounds with MPEG sound, their buttons' highlights
$ff -f lavfi -i "color=c=navy:s=720x576:d=1,drawbox=x=100:y=200:w=220:h=80:c=white@1:t=fill,drawbox=x=400:y=200:w=220:h=80:c=gray@1:t=fill" \
    -f lavfi -i "sine=f=330:r=48000:d=1" -target pal-dvd -aspect 4:3 -b:v 1500k -c:a mp2 -ac 2 -b:a 192k menu1_bg.mpg
$ff -f lavfi -i "testsrc2=s=720x576:r=25:d=3,drawbox=x=260:y=150:w=200:h=80:c=white@1:t=fill,drawbox=x=260:y=350:w=200:h=80:c=gray@1:t=fill" \
    -f lavfi -i "sine=f=550:r=48000:d=3" -target pal-dvd -aspect 4:3 -b:v 2500k -c:a mp2 -ac 2 -b:a 192k menu2_bg.mpg
hlbox() {   # out.png colour box...
    n=$1; c=$2; shift 2; vf=""
    for b in "$@"; do vf="$vf${vf:+,}drawbox=$b:c=$c@1:t=6"; done
    $ff -f lavfi -i "$blank" -frames:v 1 -vf "$vf" "$n"
}
hlbox m1_hl.png red "x=100:y=200:w=220:h=80" "x=400:y=200:w=220:h=80"
hlbox m1_sel.png yellow "x=100:y=200:w=220:h=80" "x=400:y=200:w=220:h=80"
hlbox m2_hl.png red "x=260:y=150:w=200:h=80" "x=260:y=350:w=200:h=80"
hlbox m2_sel.png yellow "x=260:y=150:w=200:h=80" "x=260:y=350:w=200:h=80"
cat > m1.xml <<'XML'
<subpictures><stream><spu start="00:00:00.00" force="yes" highlight="m1_hl.png" select="m1_sel.png">
<button name="b1" x0="100" y0="200" x1="320" y1="280" right="b2"/>
<button name="b2" x0="400" y0="200" x1="620" y1="280" left="b1"/>
</spu></stream></subpictures>
XML
cat > m2.xml <<'XML'
<subpictures><stream><spu start="00:00:00.00" force="yes" highlight="m2_hl.png" select="m2_sel.png">
<button name="b1" x0="260" y0="150" x1="460" y1="230" down="b2"/>
<button name="b2" x0="260" y0="350" x1="460" y1="430" up="b1"/>
</spu></stream></subpictures>
XML
spumux -v 0 m1.xml < menu1_bg.mpg > menu1.mpg 2>> spumux.log
spumux -v 0 m2.xml < menu2_bg.mpg > menu2.mpg 2>> spumux.log
cat > dvd_menus.xml <<'XML'
<dvdauthor dest="DVD_menus" jumppad="yes">
 <vmgm>
  <fpc>jump vmgm menu 1;</fpc>
  <menus>
   <video format="pal" aspect="4:3"/>
   <audio lang="en"/>
   <subpicture lang="en"/>
   <pgc entry="title">
    <button name="b1">jump title 1;</button>
    <button name="b2">jump vmgm menu 2;</button>
    <vob file="menu1.mpg" pause="inf"/>
   </pgc>
   <pgc>
    <button name="b1">jump title 2;</button>
    <button name="b2">jump vmgm menu 1;</button>
    <vob file="menu2.mpg"/>
    <post>jump vmgm menu 2;</post>
   </pgc>
  </menus>
 </vmgm>
 <titleset>
  <menus><pgc><post>jump vmgm menu 1;</post></pgc></menus>
  <titles>
   <video format="pal" aspect="4:3"/>
   <audio lang="en"/>
   <subpicture lang="en"/>
   <pgc>
    <pre>subtitle=64;</pre>
    <vob file="title_subs.mpg" chapters="0"/>
    <post>call vmgm menu 1;</post>
   </pgc>
   <pgc>
    <pre>subtitle=0;</pre>
    <vob file="title_subs.mpg" chapters="0"/>
    <post>call vmgm menu 1;</post>
   </pgc>
  </titles>
 </titleset>
</dvdauthor>
XML
rm -rf DVD_menus
VIDEO_FORMAT=PAL dvdauthor -x dvd_menus.xml > dvdauthor_menus.log 2>&1
mkisofs -quiet -dvd-video -V AMB_MENUS -o menus.iso DVD_menus
python3 - menus.iso <<'PY'
import struct, sys
p = sys.argv[1]
d = bytearray(open(p, 'rb').read())
n = 0
for i in range(0, len(d), 2048):
    b = i + 38                               # after the pack and system headers
    if d[b:b + 4] == b'\x00\x00\x01\xbf' and d[b + 6] == 0:
        hli = b + 7 + 0x60                   # the PCI's highlight information
        if d[hli:hli + 2] != b'\x00\x00':
            d[hli + 22:hli + 30] = struct.pack('>II', 0xFEDC9876, 0x32107654)
            n += 1
open(p, 'wb').write(d)
print('button colours set in %d NAV packs' % n)
PY
ls -l subs-on.iso subs-off.iso menus.iso
