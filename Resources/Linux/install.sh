#!/bin/sh
# Adds Practice Vibes to the application menu and lets .pvtopic files (and songs, via "Open with") open with it.
# For the current user only (no root). The app stays where this script is: run it again after moving the folder.
#   ./install.sh           install or update the menu entry
#   ./install.sh --remove  take the menu entry and the file type away again
set -e

here="$(cd "$(dirname "$0")" && pwd)"
data="${XDG_DATA_HOME:-$HOME/.local/share}"
apps="$data/applications"
mime="$data/mime"
desktop="$apps/io.github.camillopatricelli.practicevibes.desktop"

refresh() {
    update-mime-database "$mime" > /dev/null 2>&1 || true
    update-desktop-database "$apps" > /dev/null 2>&1 || true
}

if [ "$1" = "--remove" ]; then
    rm -f "$desktop" "$mime/packages/practice-vibes.xml"
    refresh
    echo "Practice Vibes removed from the application menu. Delete this folder to remove the app itself."
    echo "Your settings and library index stay in ~/.config/Practice Vibes."
    exit 0
fi

if [ ! -x "$here/Practice Vibes" ]; then
    echo "\"Practice Vibes\" not found next to this script: run it from the extracted folder." >&2
    exit 1
fi

mkdir -p "$apps" "$mime/packages"
cp "$here/practice-vibes-mime.xml" "$mime/packages/practice-vibes.xml"

# Exec quotes the path: the executable's name has a space. Backslashes and quotes in the path are escaped.
exec_path=$(printf '%s' "$here/Practice Vibes" | sed -e 's/\\/\\\\\\\\/g' -e 's/"/\\\\"/g' -e 's/[$`]/\\\\&/g')

cat > "$desktop" << EOF
[Desktop Entry]
Type=Application
Name=Practice Vibes
GenericName=Music practice player
Comment=Practise along with songs: speed, pitch, loops, metronome, guitar rig
Exec="$exec_path" %f
Icon=$here/practice-vibes.png
Terminal=false
Categories=AudioVideo;Audio;Music;Education;
MimeType=application/x-practicevibes-topic;audio/x-wav;audio/wav;audio/flac;audio/x-flac;audio/mpeg;audio/mp4;audio/x-m4a;audio/aac;audio/ogg;audio/x-aiff;
StartupWMClass=Practice Vibes
EOF

refresh

echo "Practice Vibes is in the application menu now (Multimedia)."
command -v ffmpeg > /dev/null 2>&1 \
    || echo "Note: ffmpeg is not installed. Takes, exported mixes, stems and .m4a songs need it: sudo apt install ffmpeg"
