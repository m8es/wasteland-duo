#!/bin/bash
# Starts the app in the simulator, on the folding phone if this Xcode has it,
# and takes pictures. Only the empty list can be seen: no game files here.
set -x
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
sleep 12
xcrun simctl io "$id" screenshot shots/1.png
home=$(xcrun simctl get_app_container "$id" io.github.m8es.wastelandduo data)
ls -la "$home/Documents" | tee shots/documents.txt
mkdir -p "$home/Documents/Fallout" "$home/Documents/Fallout 2"
touch "$home/Documents/Fallout/master.dat" "$home/Documents/Fallout 2/master.dat"
printf 'Fallout\n1\nFallout Fixt\n10\n' > "$home/Documents/Fallout/duo.txt"
printf 'Fallout 2\n2\nRestoration Project\n20\n' > "$home/Documents/Fallout 2/duo.txt"
xcrun simctl terminate "$id" io.github.m8es.wastelandduo
xcrun simctl launch "$id" io.github.m8es.wastelandduo
sleep 8
xcrun simctl io "$id" screenshot shots/2.png
xcrun simctl io "$id" enumerate > shots/screens.txt
cp ~/Library/Logs/DiagnosticReports/*.ips shots/ 2>/dev/null
xcrun simctl shutdown "$id"
grep -qi "running\|1" shots/documents.txt
