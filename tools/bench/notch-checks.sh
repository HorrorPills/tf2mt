# Behaviour checks for "Keep the game below the notch" (issue #5, src/unixlib/notch.h). Sourced by tools/bench/mouse-fps.sh
# with the game in first-person play; works on any 1920x1080 display, the inset is simulated:
#   TF2_BELOW_NOTCH=1920x1080+37 tools/bench/mouse-fps.sh <name> CHECK=tools/bench/notch-checks.sh [RENDERER=..]
CHECKS=none; . tools/bench/relmouse-checks.sh   # helpers only (result, verdict, turned, parked, activate_game)
: > "$out/checks.txt"; pass=0; fail=0
I=${TF2_BELOW_NOTCH##*+}
wins() { build/tools/winlist > "$out/win-$1.txt"; sed 's/^/  /' "$out/win-$1.txt" >> "$out/checks.txt"; }
has() { grep -qE "$2" "$out/win-$1.txt"; }
strip_black() { screencapture -x "$S/$1.png"; build/tools/winlist black "$S/$1.png" "$I" >> "$out/checks.txt"; }   # exit 0 = all black
GAME="layer 26 x 0 y $I w 1920 h $((1080 - I))\$"; BAR="layer 26 x 0 y 0 w 1920 h $I\$"

wins play; ok=1; has play "$GAME" || ok=0; has play "$BAR" || ok=0; strip_black play || ok=0
result "$(verdict $ok)" "in game: window below the strip, above menu bar and Dock, strip black" "see lines above"

ok=1; turned 0.3 || ok=0; parked || ok=0
result "$(verdict $ok)" "in game: camera turns, cursor parked" "see lines above"

build/tools/mousedrive key 53; sleep 2; wins menu; ok=1; has menu "$GAME" || ok=0; has menu "$BAR" || ok=0; strip_black menu || ok=0
build/tools/mousedrive click 960 10; sleep 1; strip_black click || ok=0; wins click; has click "$GAME" || ok=0   # must not reach the menu bar
result "$(verdict $ok)" "menu: strip stays black, a click on it opens nothing" "see lines above"
build/tools/mousedrive key 53; sleep 2

osascript -e 'tell application "Finder" to activate' >/dev/null 2>&1; sleep 2; wins away
ok=1; has away "y 0 w 1920 h $I\$" && ok=0; has away "layer 26 " && ok=0
result "$(verdict $ok)" "other app in front: strip gone, game at the normal level" "see lines above"
activate_game; sleep 2; wins back; ok=1; has back "$GAME" || ok=0; has back "$BAR" || ok=0; strip_black back || ok=0
build/tools/mousedrive click 960 540; sleep 1; turned 0.3 || ok=0
result "$(verdict $ok)" "back in game: strip and level restored, camera turns" "see lines above"

rcon 'mat_setvideomode 1280 720 1'; sleep 5; wins mode; ok=1; has mode "layer 26 " && ok=0; has mode "y 0 w 1920 h $I\$" && ok=0
result "$(verdict $ok)" "another resolution chosen in game: normal window, no strip" "see lines above"
rcon "mat_setvideomode 1920 $((1080 - I)) 1"; sleep 5; wins mode2

rcon quit; for _ in $(seq 30); do tf2_running || break; sleep 1; done; sleep 2; wins quit
[ ! -s "$out/win-quit.txt" ] && result ok "game quit: strip gone" || result no "game quit: strip gone" "windows left"
echo "checks: $pass passed, $fail failed" >> "$out/checks.txt"
