# Mouse turning felt like 30–40 fps (fixed 2026-10-07)

**Symptom (owner):** at a steady 120 fps (Metal HUD), turning with the mouse felt like 30–40 fps. Walking with WASD was perfectly smooth.

**Measurement:** `tools/trace` hashes the view-projection matrix (VS constants c8–c11) on each frame, giving camera updates per second against frames per second (`tools/bench/mouse-test.sh` + `mouse-report.py`).

| run | frames/s | camera updates/s while turning |
|---|---|---|
| baseline (vsync) | 120 | **~40** (strafing: 120) |
| `UseConfinementCursorClipping=n` | 120 | 40 |
| `m_rawinput 0` | 120 | 40 |
| uncapped/immediate | 120 while moving* | 27–40 |
| **winemac patch** | 120 | **~117–120** |

\* With immediate presentation, `Present` blocked ~6 ms per frame (8.33 ms cadence) whenever the owner moved. That's a separate Wine/macOS presentation effect; not pursued further now that vsync (tearFree) is the default.

**Ruled out:** macOS delivers 240 mouse events/s (native test window), Wine's driver polling (an 8 kHz throttle in `win32u`), and the Cocoa main thread (idle ~71% while turning).

**Root cause:** TF2 recentres the cursor (`SetCursorPos`) every frame. In Wine's Mac driver, `-[WineApplicationController setCursorPosition:]` (`dlls/winemac.drv/cocoa_app.m`) then (1) discards all queued mouse-move events and (2) ignores every event timestamped before the warp, forcing the next one to be absolute. At 120 warps/s most motion is thrown away.

**Fix:** `tools/wine-patches/winemac_warp_nodiscard.sh apply|revert|status` binary-patches our private runtime's `x86_64-unix/winemac.so`. It NOPs the `lastSetCursorPositionTime` store and sets the discard mask to 0. The script verifies the original bytes first, re-signs ad hoc and swaps the file in atomically. Backup: `~/Games/tf2/backups/winemac.so.orig`. Trade-off: apps that rely on absolute cursor positions immediately after a warp may see stale positions (pointer jitter). TF2 uses raw deltas (`m_rawinput 1`) and is unaffected. **A runtime update overwrites the patch:** re-run `apply` (it refuses on an unknown build).

**Presentation default changed** to `d3d9.tearFree = True` (`~/Games/tf2/config/dxvk.conf`). MoltenVK has no MAILBOX, so this is FIFO with 3 images: no tearing, owner-verified smooth. The old immediate-mode config is kept as `dxvk-immediate.conf`.

Side note: TF2 crashed once on exit in Source's async file thread (`filesystem_stdio` → `kernelbase` → `ntdll` write past a buffer). Backtrace in `~/Games/tf2/logs/runs/mouse-norawinput/backtrace-exit-crash.txt`. Not investigated yet.

# Aim felt sluggish at a steady 120 fps (2026-10-08, Metal renderer)

**Symptom (owner, public match, vsync 120 Hz):** steady 120 fps, but aiming felt sluggish, not on par with the refresh rate.

**Causes and fixes:**
1. **`m_filter 1`** came from a local test override (`tf/cfg/overrides/autoexec.cfg`). It averages the mouse delta over two frames, so it adds lag and a floaty feel. The owner set `m_filter 0` in the console and felt "much smoother". The override line was removed. With the filter off, game-side frame-time spikes now show as single-frame camera jumps (live: ~55 frames/min over 12.5 ms, all game work; the time inside tf2mt was ~0.01 ms). The same spikes occur on DXVK.
2. **Deep frame queue.** New instrumentation (unix log `latency:` lines) measures the time from the moment the game may start frame *k* to macOS `presentedTime` of frame *k*. It also counts shown intervals over 12.5 ms, measured at the display. Bench demo, vsync, `tools/bench/latency-ab.sh` + `latency-summary.py`:

| pacing (game ahead / drawables / in flight) | frame start → on screen p50 | visible jumps/min |
|---|---|---|
| 1 / 3 / 2 (old default) | 40.7 ms (bistable 37.7 ↔ 45.6) | 3.4 |
| 0 / 3 / 2 | 36.3 ms | 5.9 |
| 1 / 2 / 2 | 31.9 ms | 6.2 |
| **0 / 2 / 2 (new default)** | **25.1 ms** (repeat run: 30.7 ms) | 6.8 (repeat: 4.6) |
| 0 / 2 / 1 | 25.7 ms | 2.8 |
| 2 / 3 / 2 | 43.5 ms | 4.3 |

New defaults are game ahead 0 (`TF2MT_GAME_AHEAD`, render.mm) and 2 drawables (`TF2MT_DRAWABLES`, tf2mt_unix.m). In flight stays at 2 (`TF2MT_INFLIGHT`, or the older `TF2MT_MAX_LATENCY`). All three env vars remain overrides.

**Open:** the queue depth is bistable. After a hitch it can keep one extra frame (+8 ms), because the game runs at the display rate and the queue never drains. The next step is a drain/pacing controller that briefly delays the game's frame start when measured latency exceeds the target. Another candidate is Reflex-style just-in-time frame starts. Online jump rate with the new defaults still has to be checked: an earlier online test of a short queue, with `m_filter 1` still on, showed more missed refreshes.

# The "stuck frame": compositor queue drain (2026-10-09)

**Problem:** with vsync, frame start → on screen flips between ~23.5 ms and ~31.8 ms and stays at one level for 10–70 s (`docs/mouse-input.md` above; ~41/31 ms before the pacing change). A per-frame stage log (`TF2MT_LATENCY_CSV=<path>` → `frame,start,game_ms,drawable_wait_ms,encode_ms,to_screen_ms,total_ms`) shows that the game, the drawable wait and the encode are the same in both states. The whole extra refresh is in **submit → on screen** (15.2 vs 23.5 ms at 120 Hz). macOS's compositor sometimes holds one extra frame, and because frames arrive exactly once per refresh, that queue never drains.
* **Getting stuck** is spontaneous on the macOS side: no game or renderer event at the switch. On-screen activity triggers it. With a notification every 15 s, 19.7 % of frames were stuck, against 0 % in quiet runs.
* **Getting unstuck** happened only after a real gap of a full refresh with no submission, such as a game hitch of ≥ 14 ms. A short hiccup followed by a quick frame refilled the queue.

**Fix (render.mm, opt-in since the overnight test: `TF2MT_DRAIN=1`; vsync only):** the presented handler collects submit→screen times per half second and takes the median. The floor is the lowest median of the last 5 minutes. Two consecutive half-seconds above floor + ½ refresh request a drain. The encoder then skips presenting one frame and waits one refresh, then continues. Drains are at least 2 s apart. One probe drain runs ~15 s after the first frame (loading/menu, invisible) so the floor is learned even if a session starts stuck. Log line: `drain: skipped presenting one frame (probe|queue stuck, …)`.

| bench demo, vsync 120 Hz, notification every 15 s | stuck frames | mean frame start → screen | drains |
|---|---|---|---|
| no drain | 19.7 % | 25.3 ms | — |
| first version (1 s windows, 5 s apart, no probe) | 14.6 % | 24.9 ms | 9 (each fixed the queue instantly) |
| **final** | **1.9 %** | **23.8 ms** | 5 |
| final, quiet run (no notifications) | 0 % | 23.6 ms | 1 (the probe only, no false drains) |

Cost: each drain is one repeated frame, the same thing a stuck queue would cause on its own. Untested at 60 Hz: the detection is relative to the refresh interval, so it should carry over.

**Live result (owner session 2026-10-09 00:48):** 141 drains in 16 min, and frame start → screen stayed ~29–31 ms most of the time. In live play the queue re-sticks within seconds, so the drain only adds repeated frames. It is off by default; see docs/overnight-2026-10-09.md §5 for what else was tried.

# Metal vs DXVK motion smoothness (2026-10-09)

**Owner report:** on Metal the aim felt less continuous than on DXVK, with tiny skips and the view sometimes "jumping ahead", only while moving the mouse.

* **Input is equally smooth on both paths.** Camera yaw is logged per frame from the view-projection matrix (c11 row = camera forward): `cam_yaw` / `cam_pitch` in the Metal latency log and in the DXVK trace frame log (`tools/bench/camera-smoothness.py`). In live sessions with similar mouse use, irregular turning frames were 33.8 % on Metal vs 36.2 % on DXVK (mostly mouse-count quantization: 0.154° per count at sensitivity 7).
* **The difference is presentation.** With "game ahead 0", every TF2 frame-time spike changed the mouse→screen delay from one frame to the next (112 changes > 4 ms per minute live) and became a visible repeat. DXVK's deep queue hides that, at ~41 ms latency.
* **Balanced bot match at 120 Hz:**

| game ahead / drawables | visible repeats/min | motion jolts/min | latency p50 |
|---|---|---|---|
| 0 / 2 (previous default) | 50.9 | 64.6 | 23.5 ms |
| **1 / 2 (new default)** | **24.6** | **35.7** | **27.4 ms** |
| 0 / 3 | 35.2 | 56.5 | 31.8 ms |
| 1 / 3 (old default, DXVK-like) | 29.4 | 48.6 | 43.1 ms |

Tried as the default, then **reverted the same day**: the owner felt the extra frame as the aim dragging behind the hand ("slippery"), which was worse than the spike repeats. The default stays `TF2MT_GAME_AHEAD=0`.

# Mouse input locked the fps to the display rate (issue #2, 2026-11-20)

**Report (community, 60 Hz MacBook Air, fps cap 120):** 120 fps while still; any mouse or trackpad motion drops the
fps at once, and after ~1 s of turning it locks to 60. The launcher's mouse fix makes no difference.

**Reproduced** on the owner's M1 Max with the display set to 60 Hz (`tools/bench/mouse-fps.sh`: local map, RED
Soldier in spawn, synthetic mouse in still/turning phases, per-phase fps from the frame logs):

| 60 Hz, fps_max 120, no vsync | still | turning | Present p50 turning | frame start → on screen, turning |
|---|---|---|---|---|
| Metal | 120 fps | **60 fps** | 13.4 ms | **65 ms** (still: 12 ms) |
| DXVK | 120 fps | **60 fps** | 14.2 ms | — |

**Cause: any change of the cursor position makes macOS composite the screen.** While nothing else changes, macOS
shows the game's frames directly (submit → on screen 3.6 ms, every frame shown, 120/s on a 60 Hz panel without vsync).
A cursor move, even of the hidden cursor, sends the window through WindowServer's compositor: at most one frame per
refresh, ~3 frames queued (submit → on screen 48 ms), and `nextDrawable` blocks until the compositor releases one. TF2
under Wine moves the cursor all the time: the mouse moves it, and the game re-centres it every frame
(`SetCursorPos` → `-[WineApplicationController setCursorPosition:]` → `CGWarpMouseCursorPosition`). Isolated by
phase type (`mousedrive` kinds, Metal, 60 Hz, 250 events/s):

| input | fps |
|---|---|
| none | 120 |
| mouse deltas only (cursor position unchanged) | **120** |
| cursor position only | 89 |
| `CGWarpMouseCursorPosition` only | 105 |
| deltas + position (a real mouse) | 94 (60 at 500 events/s) |

At 240 Hz the same cap is 240 fps, which is why it went unnoticed on the owner's display.

**Fix: relative mouse mode** (`src/unixlib/relmouse.m`). While the game hides the cursor and re-centres it (in-game
aim), the cursor stays parked at the game's centre point:
* `CGAssociateMouseAndMouseCursorPosition(false)`: mouse motion no longer moves the macOS cursor; events still carry
  the device deltas.
* `-[WineApplicationController handleMouseMove:]` (swizzled): Wine sends absolute positions while the cursor could still
  move inside the screens, and relative deltas only when it is pinned at an edge. During the call the cached screen
  rect list is empty, so every motion goes out as `MOUSE_MOVED_RELATIVE` (also the `WM_INPUT` raw deltas). Wine's own
  code still builds and queues the event.
* `-[WineApplicationController setCursorPosition:]` (swizzled): the per-frame re-centre does not warp. The first one
  parks the cursor there, so `GetCursorPos` (which asks the driver after 100 ms without motion) returns the centre and
  `m_rawinput 0` sees no drift. No events are discarded, so the winemac binary patch is not needed in this mode.
* The mode starts at the second re-centre to the same point within 1 s while the cursor is hidden, and ends when the
  cursor is shown (menus), or the app is inactive (`NSApplicationDidResignActiveNotification`).

Delivery: built into `tf2mt.so` (Metal renderer) and as `build/tf2mt/relmouse.dylib`, which `scripts/tf2.sh` loads
into the game with `DYLD_INSERT_LIBRARIES` for both renderers (the runtime's `wine` has the
`allow-dyld-environment-variables` entitlement; `/bin/bash` strips `DYLD_*`, so tf2.sh exports it itself). One copy
installs per process (marker on the class). Log: `~/Games/tf2/logs/relmouse.log`. Opt out: `TF2_RELMOUSE=0`. Not
active with the Steam Overlay option (Steam starts the game with its own environment).

**Test tools:** `build/tools/hiddrive` posts relative motion through the HID system (`IOHIDPostEvent`), so macOS moves
the cursor only while the mouse is associated, like real hardware. Synthetic `CGEvent`s carry an absolute position and
always move the cursor, which hides the fix. `tools/bench/refresh.swift` switches the display rate (restored after each
run), `tools/bench/relmouse-checks.sh` runs the behaviour checks, `tools/bench/relmouse-matrix.sh` +
`relmouse-summary.py` the fps/latency matrix.

**Results** (2026-11-20, M1 Max, external 1920x1080 display at 60/120/240 Hz, local `koth_harvest_final`, HID motion
from `hiddrive` at 500 events/s; "on" = fix on, "off" = `TF2_RELMOUSE=0`). Fps = median while still / while turning.
Latency = Metal frame start → on screen, p50 while turning.

| display | fps setting | Metal off | Metal on | DXVK off | DXVK on | Metal latency off → on |
|---|---|---|---|---|---|---|
| 60 Hz | cap 120 | 120 / **62** | 120 / 120 | 120 / **60** | 120 / 120 | 65 → 11 ms |
| 60 Hz | uncapped | 321 / **60** | 351 / 349 | 274 / **60** | 273 / 451 | 65 → 5.5 ms |
| 60 Hz | vsync | 60 / 60 | 60 / 60 | 60 / 60 | 60 / 60 | 49 → 49 ms |
| 120 Hz | cap 120 | 120 / 120 | 120 / 120 | 120 / 120 | 120 / 120 | 26 → 11 ms |
| 120 Hz | uncapped | 284 / **125** | 318 / 349 | 263 / **120** | 268 / 444 | 32 → 5.5 ms |
| 120 Hz | vsync | 120 / 120 | 120 / 120 | 120 / 120 | 120 / 120 | 28 → 24 ms |
| 240 Hz | cap 120 | 120 / 120 | 120 / 120 | 120 / 120 | 120 / 120 | 16 → 11 ms |
| 240 Hz | uncapped | 288 / **244** | 297 / 344 | 281 / 268 | 281 / 431 | 9.1 → 5.8 ms |
| 240 Hz | vsync | 239 / 240 | 239 / 240 | 240 / 240 | 240 / 240 | 15 → 16 ms |

* The bug hits every display when the fps limit is above the refresh rate. The fix removes it in all cases. Vsync
  results do not change (expected: vsync already limits to the refresh rate).
* DXVK turning fps is higher than still fps with the fix on. The cause was not found; still fps is the same as before.
* Behaviour checks (`relmouse-checks.sh`, 60 Hz, cap 120): 9/9 pass on Metal and DXVK, also with `KILL=1`. With
  `TF2_RELMOUSE=0` the 4 relmouse-specific checks fail, as expected.

**Known limits (not fixed):**
* **Aim sensitivity changes.** The old absolute path lost ~24 % of motion (12,000 counts gave 1470° of yaw, expected
  ~1934° at the test sensitivity). Relative mode is 1:1 (1972°). Aim feels ~30 % faster at the same `sensitivity`.
* **Camera update rate = display rate.** macOS delivers mouse-moved events to apps at the display refresh rate (63/s at
  60 Hz, 126 at 120, 252 at 240; total motion is kept). At 60 Hz the frame rate is 120 but the camera moves ~60 times a
  second. This is outside Wine and TF2.
* Not active with the Steam Overlay launch option.

## Direct USB aiming

Standard (AppKit) remains the default. To try the alternative, select **Game → Aim input → Direct USB (IOHID)**, then **Setup → Request access**. Allow **tf2mt Session** under System Settings → Privacy & Security → Input Monitoring. Run setup also requests access when Direct USB is selected. Play checks access without prompting. If denied, enable access or select Standard.

The helper requests permission because it starts Wine. Direct USB reads relative X and Y values from USB mice, including USB receivers, during aiming. It combines pending axis changes on the main queue and hands them to the existing Wine relative motion handler. Buttons, scrolling and menu movement keep their existing paths. There is no automatic switching during play. A disconnected receiver, Bluetooth mouse or trackpad cannot drive Direct USB aim. Select Standard and relaunch to use those devices. If the game cannot read any USB mouse when aiming starts (no permission, no USB mouse connected), that session uses Standard, so the camera always moves.

**Sensitivity:** Direct USB delivers the mouse's own counts. Standard delivers macOS' values, which include the pointer speed (and acceleration, if on) from System Settings. The aim speed changes by that factor: on the owner's Mac (tracking speed 0.4625, acceleration off) Standard gives 0.46 per count, so Direct USB turns 2.2 times as fast at the same `sensitivity`. Sums checked against macOS' unaccelerated event deltas over 22,000 counts: within 0.04 %. HID timestamps are already converted to the Rosetta clock.

**Updates:** the app is signed ad hoc, so macOS ties the permission to one build. After an update choose **Request access** again; the helper first removes its own old entry (`tccutil reset ListenEvent local.tf2mt.session`).

The standalone library and the Metal renderer share one hook. As with relative mode, Steam Overlay launches are unsupported. For script launches use TF2MT_RAWMOUSE=1 only after granting the responsible app access. The default is off. Check logs/relmouse.log for "USB HID motion active" or the equivalent in the renderer log.

Run make test-rawmouse to test conversion, mode selection and discarded motion across focus changes. Demo playback cannot measure live mouse latency. To test manually, start with Standard, switch to Direct USB, verify a single movement while aiming, then check dragging, menu clicks, scrolling and app switching. Verify that Play with permission denied stops before starting TF2 and that Standard still works.
