#!/bin/sh
# Packs a built program into an AppImage: linux/appimage.sh PROGRAM FFMPEG_FOLDER OUT_FILE
# APPIMAGETOOL and APPIMAGE_RUNTIME name the packing tool and the starter it puts in front.
set -eu
cd "$(dirname "$0")/.."
program=$(realpath "$1") ffmpeg=$(realpath "$2") out=$(realpath -m "$3") dir=build/AppDir
rm -rf $dir && mkdir -p $dir/usr/bin $dir/usr/lib $dir/usr/share/licenses
cp "$program" $dir/usr/bin/papercut
cp "$ffmpeg/bin/ffmpeg" $dir/usr/bin/ffmpeg
# Every desktop has the rest: D-Bus, X11, Wayland and the font libraries have to match it.
for l in libwgpu_native.so libturbojpeg.so.0; do
    cp -L "$(ldd "$program" | awk -v l="$l" 'index($1, l) { print $3; exit }')" $dir/usr/lib/$l
done
patchelf --set-rpath '$ORIGIN/../lib' $dir/usr/bin/papercut
for n in $(patchelf --print-needed $dir/usr/bin/papercut); do case $n in */*) patchelf --replace-needed "$n" "$(basename "$n")" $dir/usr/bin/papercut ;; esac; done
echo "taken from the desktop: $(patchelf --print-needed $dir/usr/bin/papercut | tr '\n' ' ')"
cp /usr/share/doc/libturbojpeg/copyright $dir/usr/share/licenses/libturbojpeg.txt
[ -z "${WGPU_LICENSES:-}" ] || cp "$WGPU_LICENSES"/*LICENSE* $dir/usr/share/licenses/
cp licenses/* THIRD-PARTY-NOTICES.md $dir/usr/share/licenses/
[ ! -f LICENSE ] || cp LICENSE $dir/usr/share/licenses/
cp art/icon.png $dir/papercut.png
cat > $dir/papercut.desktop <<D
[Desktop Entry]
Type=Application
Name=Paper Cut
Comment=Simple video editing. Cut, copy, paste, done.
Exec=papercut %F
Icon=papercut
Categories=AudioVideo;AudioVideoEditing;
MimeType=video/mp4;video/quicktime;video/x-matroska;video/webm;
Terminal=false
D
ln -s usr/bin/papercut $dir/AppRun
ARCH=x86_64 "$APPIMAGETOOL" --appimage-extract-and-run --no-appstream --runtime-file "$APPIMAGE_RUNTIME" $dir "$out"
