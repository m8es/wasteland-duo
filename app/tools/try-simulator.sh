#!/bin/bash
# Starts the app in the simulator, on the folding phone if this Xcode has it,
# and takes pictures. Only the empty list can be seen: no game files here.
set -x
picture() {
    for d in $(xcrun simctl io "$id" enumerate | grep -oE 'Screen ID: *[0-9]+|--display=[0-9]+' | grep -oE '[0-9]+' | sort -u) 1 3; do
        [ -f "shots/$1-$d.png" ] || xcrun simctl io "$id" screenshot --display="$d" "shots/$1-$d.png" 2>/dev/null || rm -f "shots/$1-$d.png"
    done
}
mkdir -p shots
app=$(find "${1:-build-sim}" -name '*.app' -type d | grep iphonesimulator | head -1)
type=$(xcrun simctl list devicetypes | grep -i "iphone.*duo" | head -1 | sed -E 's/.*\((com\.[^)]*)\).*/\1/')
[ -n "$type" ] || type=$(xcrun simctl list devicetypes | grep -i "iPhone 1[78] Pro " | tail -1 | sed -E 's/.*\((com\.[^)]*)\).*/\1/')
# The newest system this phone runs on.
id=""
for runtime in $(xcrun simctl list runtimes | grep -i "^iOS" | sed -E 's/.* - (com\..*)$/\1/' | sort -Vr); do
    id=$(xcrun simctl create test "$type" "$runtime" 2>/dev/null) && break
    id=""
done
[ -n "$id" ] || exit 1
xcrun simctl boot "$id"
xcrun simctl bootstatus "$id" -b | tail -3
xcrun simctl install "$id" "$app"
xcrun simctl launch --console-pty "$id" io.github.m8es.wastelandduo > shots/log.txt 2>&1 &
for i in $(seq 40); do
    home=$(xcrun simctl get_app_container "$id" io.github.m8es.wastelandduo data 2>/dev/null) && [ -d "$home/Documents" ] && break
    sleep 5
done
sleep 20
picture 1
home=$(xcrun simctl get_app_container "$id" io.github.m8es.wastelandduo data)
ls -la "$home/Documents" | tee shots/documents.txt
mkdir -p "$home/Documents/Fallout" "$home/Documents/Fallout 2"
touch "$home/Documents/Fallout/master.dat" "$home/Documents/Fallout 2/master.dat"
printf 'Fallout\n1\nFallout Fixt\n10\n' > "$home/Documents/Fallout/duo.txt"
printf 'Fallout 2\n2\nRestoration Project\n20\n' > "$home/Documents/Fallout 2/duo.txt"
xcrun simctl terminate "$id" io.github.m8es.wastelandduo
xcrun simctl launch "$id" io.github.m8es.wastelandduo
sleep 15
picture 2
cat shots/log.txt
xcrun simctl io "$id" enumerate > shots/screens.txt
cp ~/Library/Logs/DiagnosticReports/*.ips shots/ 2>/dev/null
xcrun simctl shutdown "$id"
# The pictures also go into the log, small.
for f in shots/*.png; do
    sips -Z 900 -s format jpeg -s formatOptions 60 "$f" --out /tmp/p.jpg >/dev/null
    { echo "PICTURE $(basename "$f")"; base64 -i /tmp/p.jpg | fold -w 200; echo "END"; } 2>/dev/null
done
ls shots/*.png
