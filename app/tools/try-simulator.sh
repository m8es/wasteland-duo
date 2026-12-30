#!/bin/bash
# Starts the app in the simulator, on the folding phone if this Xcode has it,
# and takes pictures. Only the empty list can be seen: no game files here.
set -x
bundle=io.github.m8es.wastelandduo
# A command that hangs is stopped after some seconds.
within() { perl -e 'alarm shift; exec @ARGV' "$@"; }
# The two screens of the folding phone. The pictures go into the log, small.
picture() {
    for d in 1 3; do
        within 40 xcrun simctl io "$id" screenshot --display="$d" "shots/$1-$d.png" 2>&1 | tail -1
        [ -s "shots/$1-$d.png" ] || continue
        sips -Z 900 -s format jpeg -s formatOptions 60 "shots/$1-$d.png" --out /tmp/p.jpg >/dev/null
        { set +x; sleep 1; echo "PICTURE $1-$d.jpg"; base64 -i /tmp/p.jpg | fold -w 200; echo; echo "END"; sleep 1; set -x; } 2>/dev/null
    done
}
container() { within 40 xcrun simctl get_app_container "$id" $bundle data 2>/dev/null; }
mkdir -p shots
app=$(find "${1:-build-sim}" -name '*.app' -type d | grep iphonesimulator | head -1)
codesign --force --sign - "$app"
plutil -p "$app/Info.plist" | grep -i "identifier\|executable\|minimum"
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
within 300 xcrun simctl bootstatus "$id" -b | tail -3
within 240 xcrun simctl install "$id" "$app"; echo "install: $?"
set +x
for i in $(seq 20); do home=$(container) && [ -n "$home" ] && break; sleep 5; done
set -x
[ -n "$home" ] || { xcrun simctl listapps "$id" | grep -i -A8 wasteland; within 240 xcrun simctl install "$id" "$app"; echo "install: $?"; home=$(container); }
within 90 xcrun simctl launch "$id" $bundle; echo "launch: $?"
sleep 25
picture 1
ls -la "$home/Documents"
mkdir -p "$home/Documents/Fallout" "$home/Documents/Fallout 2"
touch "$home/Documents/Fallout/master.dat" "$home/Documents/Fallout 2/master.dat"
printf 'Fallout\n1\nFallout Fixt\n10\n' > "$home/Documents/Fallout/duo.txt"
printf 'Fallout 2\n2\nRestoration Project\n20\n' > "$home/Documents/Fallout 2/duo.txt"
within 30 xcrun simctl terminate "$id" $bundle
within 90 xcrun simctl launch "$id" $bundle; echo "launch: $?"
sleep 20
picture 2
for f in ~/Library/Logs/DiagnosticReports/fallout2*.ips; do [ -f "$f" ] && echo "== $f" && head -c 6000 "$f"; done
# Unfolding it: what this Xcode offers for that.
xcrun simctl help 2>&1 | tail -70
xcrun simctl help ui 2>&1
xcrun simctl help io 2>&1 | head -60
strings "$(xcode-select -p)/usr/bin/simctl" /Library/Developer/PrivateFrameworks/CoreSimulator.framework/Versions/A/CoreSimulator | grep -iE "fold|posture|hinge" | sort -u | head -60
within 60 xcrun simctl spawn "$id" log show --last 3m --predicate 'process == "fallout2-ce"' --style compact | grep -iv "coreui\|boring" | tail -40 | cut -c1-240
within 60 xcrun simctl shutdown "$id"
exit 0
