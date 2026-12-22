"""Build the files of a ReCoF release in the format the ReCoF Launcher installs.

Usage:
  python tools/make_release.py --version 0.1.0 [--channel beta] [--launcher ../ReCoF-Launcher]
                               [--min-launcher 0.1.0] [--buildid 5821301] [--notes-url URL]

1. Stages the rebuilt binaries in build/release/v<version>/files, laid out as
   they go into the game folder (hw.dll at the top, cryoffear/cl_dlls/... under
   it), plus sw.dll as a copy of hw.dll as in retail, CoFLaunchApp.exe (the
   rebuilt settings dialog, from build/coflaunchapp), the files of
   tools/dist_extra (Play ReCoF.bat, recof-cvars.json) and README-ReCoF-TEST.txt.
2. Runs `cargo xtask pack-recof` of the ReCoF-Launcher repository on that
   folder. It writes build/release/v<version>/upload/recof-<version>.zip,
   recof-manifest.json and recof-manifest.json.sig, signed with the launcher's
   key (keys/<id>.secret.key there, or RECOF_LAUNCHER_SIGNING_KEY), and checks
   the manifest against the rules the launcher applies. The format is
   described in that repository's docs/releases.md.
3. Writes build/release/v<version>/upload/ReCoF-v<version>.zip, the same files
   in one zip for installing by hand (sw.dll included, which the launcher set
   lists as a copy of hw.dll).

The four files then go to the GitHub release v<version> of caixax/ReCoF
(command printed at the end). The release body is the changelog the launcher
shows before it updates. A beta (the default channel here) is a GitHub
prerelease: launchers on the stable channel do not see it.
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.path.join(ROOT, "build", "bin")
EXTRA = os.path.join(ROOT, "tools", "dist_extra")
COFLAUNCHAPP = os.path.join(ROOT, "build", "coflaunchapp", "CoFLaunchApp.exe")
# ReCoF VR: SteamVR's API (OpenVR SDK, BSD-3-Clause), loaded by client.dll only with -vr, and its licence,
# which the BSD terms ask to ship with the binary
OPENVR = os.path.join(ROOT, "src", "external", "openvr")
RC_VERSION = os.path.join(ROOT, "src", "cl_dll", "rc_version.h")

# (path in the game folder, file in build/bin, what it is)
FILES = [
    ("cof.exe", "launcher.exe", "engine launcher"),
    ("hw.dll", "hw.dll", "GoldSrc engine"),
    ("sw.dll", "hw.dll", "the same file as hw.dll, as in retail"),
    ("opengl32.dll", "opengl32.dll", "Paranoia OpenGL wrapper"),
    ("cryoffear/cl_dlls/hl.dll", "hl.dll", "game logic (server DLL)"),
    ("cryoffear/cl_dlls/client.dll", "client.dll", "client DLL and renderer"),
    ("cryoffear/cl_dlls/GameUI.dll", "GameUI.dll", "menus"),
]

# the title and the warning of README-ReCoF-TEST.txt, by channel
README_HEAD = {
    "beta": """ReCoF {version} (test build)

WARNING: for testing only. These files have not been confirmed to work in game
yet. Use them in a copy of the game, never in your Steam installation. If you
use them anyway, you do so at your own risk.
""",
    "stable": """ReCoF {version}

WARNING: not every change has been confirmed in game yet. Use these files in a
copy of the game, never in your Steam installation. If you use them anyway, you
do so at your own risk.
""",
}

README = """{head}
ReCoF is Cry of Fear 1.6a rebuilt from the DeCoF source: the same game, one to
one, with its bugs fixed and improvements. Speedrun techniques are kept.

HOW TO TEST
With the ReCoF Launcher: install or update ReCoF from it (this build is on the
{channel} channel), or use Maintenance, Install from a file, with recof-{version}.zip,
recof-manifest.json and recof-manifest.json.sig in one folder.

By hand:
1. Copy your Cry of Fear folder (Steam: steamapps\\common\\Cry of Fear) to
   another place, for example "Cry of Fear ReCoF test".
2. Extract ReCoF-v{version}.zip into that copy and let it replace the files.
3. Start Steam, then double-click "Play ReCoF.bat" in the copy. It starts the
   game with the launcher's settings plus -condebug, which writes the console
   to qconsole.log next to cof.exe. Open the .bat in Notepad to set the
   resolution, windowed mode or extra options (-novid skips the intro videos).
4. Report problems with the map name and what you did; qconsole.log helps.

NOTES
- Do not load RebuiltSimon with this build: its hl.dll patch lands on other
  code. ReCoF has its options built in (see below).
- Retail saves load.
- LiveSplit: the hw.dll values are where the script expects them; the client.dll
  values moved. The script addition is in docs/speedrun.md of the ReCoF
  repository ("ReCoF autosplitter block").
- The Linux patcher does not apply to these files.
- Windows 11 "Bad Image" error naming hw.dll (0xc0e90002): Smart App Control
  refuses ReCoF's files because they are not signed yet. Turn it off in
  Windows Security, App & browser control, Smart App Control settings, Off
  (or Win+R, windowsdefender://smartapp/). On many Windows 11 versions it
  cannot be turned back on without resetting Windows.
- VR (experimental): "Play ReCoF VR.bat" starts the game in a SteamVR headset
  (the -vr launch option); start Steam and SteamVR first. openvr_api.dll is
  SteamVR's API, used only with -vr (licence in openvr_api.LICENSE.txt). The
  guide is docs/vr.md of the ReCoF repository.
- Sprays: Options, Spray makes your spray from a PNG, JPG, BMP, GIF or TIFF
  picture in cryoffear\\logos; Options, Keyboard has the Spray logo key
  (impulse 201). Single player has no wait between sprays.

NEW CONSOLE OPTIONS (default in brackets)
  rc_hlmovement [0]        1 = Half-Life 1 movement as in WON (no stamina or sprint,
                           Half-Life ladders); turning it on sets rc_bhopcap 0,
                           rc_ducktap 1 and rc_autojump 1, turning it off sets them back
  rc_bhopcap [1]           0 = no bunny hop speed cap
  rc_ducktap [0]           1 = Half-Life ducktap
  rc_infinite_stamina [0]  1 = stamina never runs out
  rc_door_skip [0]         1 = the doors move you at once, without the fade
  +rc_ducktap, rc_autojump [0], rc_ducktap_priority [1], rc_jump_priority [0]
  rc_speedometer [0]       speed in HUD digits as RebuiltSimon (and rc_speedometer_jump,
                           _3d, _pos, _jump_pos, _color; rc_hud_health, rc_hud_stamina)
  rc_info [0]              RebuiltSimon's information panel at the top right
  rc_hud_timer [0]         run timer on the left, timed as the LiveSplit script
                           (no pauses, loads or cutscenes)
  rc_timer_start, rc_timer_stop, rc_timer_reset
                           start, stop and reset the run timer, as bxt_timer_*; it
                           stops by itself at the endings
  rc_rawinput [2]          raw mouse input, no Windows acceleration: 2 = read on a
                           thread of its own as RInput does, 1 = read on the game
                           window, 0 = retail
  rc_prof [0]              1 = frame time per renderer phase, 2 = plus GPU
  rc_prof_dump             prints the rc_prof numbers to the console
  rc_modelarrays [1]       0 = retail model drawing, for comparison
  rc_gpumodels [1]         models moved and lit on the GPU; 0 = on the CPU
  rc_worldbatch [1]        0 = retail world drawing, one call per polygon
  rc_lightshader [1]       dynamic lights on the world through a shader; 0 = retail light pass
  rc_dlightcull [1]        0 = retail, draw lights that cannot reach the screen
  rc_vsync [0]             1 = vertical sync on; Options, Video sets it too
  rc_smoothframes [0]      experimental: 1 = extra pictures between the game's 100
                           frames a second on monitors above 100 Hz, the view turned
                           by the mouse at once; cl_showfps shows both rates
  rc_spray_size [0]        size of your spray on the wall in units (0 = a unit a
                           picture pixel); Options, Spray sets it too
  rc_crosshair [1]         0 = no red crosshair (the ammo display stays)
  rc_cross [0]             1 = custom crosshair as BunnymodXT's bxt_cross, set by
                           rc_cross_color, _alpha, _thickness, _size, _gap,
                           _outline, _circle_radius, _dot_color, _dot_size,
                           _top_line, _bottom_line, _left_line, _right_line
  rc_viewmodel_fov [0]     field of view of the weapon model (0 = the view's)
  rc_viewmodel_ofs_forward, rc_viewmodel_ofs_right, rc_viewmodel_ofs_up [0]
                           move the weapon model, in units
  rc_endstats [1]          end of game statistics: a click before they are fully
                           shown is ignored, and a dark backdrop behind them
  rc_print_score           prints the statistics and grade of the game that just
                           ended in the console (only once the game has ended)
  god, noclip, notarget, fly work with sv_cheats 1
  rc_vidmode w h m         change resolution and display mode without a restart
                           (m: 0 full screen, 1 window, 2 borderless window);
                           Options, Video uses it
  rc_crashtest 1 / 2       crash or hang the game on purpose, to see the reports
  rc_discord [1]           Discord status: the map, the version, FPS and difficulty
  rc_require_recof [1]     a multiplayer game takes ReCoF players only (0 = anyone)
  rc_omgbruh_sound [0]     1 = your weapon sounds keep the same pitch at every shot
                           (for replacement sounds such as the 1.5 gun sounds)
  getpos                   prints the map, your position and what is under the
                           crosshair, to tell someone where something is (no cheats)
  rc_map_commands [1]      0 = maps and campaigns may run any console command; 1 =
                           only the ones the game needs
  rc_coop_unlag [1]        story co-op: a guest's shots count where he sees the
                           monsters (the host's setting)
  rc_script_check <folder> checks the scripts of a custom campaign; the guide is
                           docs/scripting.md of the ReCoF repository
  rc_ch_set_health, rc_ch_set_pos, rc_ch_set_pos_offset, rc_ch_get_pos, rc_ch_set_vel,
  rc_ch_set_vel_angles, rc_set_angles
                           BunnymodXT's practice commands (sv_cheats 1)
  rc_wallhack [0], rc_wallhack_alpha [0.6], rc_wallhack_additive [0], rc_novis [0],
  rc_render_far_entities [0], rc_show_triggers [0]
                           see through walls, the whole map, every entity, the
                           triggers (sv_cheats 1)
  rc_disable_changelevel [0]  level changes do not start, for routing
  rc_disable_vgui [0]      hides the VGUI panels
  Crashes and hangs: a message box with the details (Ctrl+C copies it), and a report
  and a dump in crashes\ next to cof.exe; -rc_nocrashhandler turns that off
  Launch options: -novid (skip the intro videos), -noborder (borderless window),
  -rc_aff (pin to the first core as retail), -rc_nosleep (retail frame limiter
  that spins a whole core)

HOW TO GO BACK
Delete the test copy. If you replaced files in your Steam installation, Steam
can restore them: right-click Cry of Fear, Properties, Installed Files, Verify
integrity of game files.

Requires Cry of Fear 1.6a (the current Steam version), Steam build {buildid}.
Built from the ReCoF source at commit {commit}.

FILES (SHA-256)
"""


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True)
    ap.add_argument("--channel", default="beta", choices=["beta", "stable"])
    ap.add_argument("--launcher", default=os.path.join(os.path.dirname(ROOT), "ReCoF-Launcher"))
    ap.add_argument("--min-launcher", default="0.1.0")
    ap.add_argument("--buildid", default="5821301")
    ap.add_argument("--notes-url")
    args = ap.parse_args()

    version = args.version.lstrip("v")
    notes = args.notes_url or "https://github.com/caixax/ReCoF/releases/tag/v%s" % version
    base = os.path.join(ROOT, "build", "release", "v" + version)
    stage = os.path.join(base, "files")
    upload = os.path.join(base, "upload")
    for d in (stage, upload):
        if os.path.exists(d):
            shutil.rmtree(d)
        os.makedirs(d)

    missing = [src for _rel, src, _what in FILES if not os.path.isfile(os.path.join(BIN, src))]
    if missing:
        sys.exit("not built yet: %s (run the build.py links first)" % ", ".join(missing))
    if not os.path.isfile(COFLAUNCHAPP):
        sys.exit("not built yet: %s (run tools/coflaunchapp/build.py)" % COFLAUNCHAPP)
    openvr_dll = os.path.join(OPENVR, "bin", "win32", "openvr_api.dll")
    if not os.path.isfile(openvr_dll):
        sys.exit("missing %s (see src/external/openvr/README.md)" % openvr_dll)

    # the main menu shows the version client.dll was built with
    with open(RC_VERSION, encoding="ascii") as f:
        source_version = f.read().split('RECOF_VERSION\t"', 1)[1].split('"', 1)[0]
    if source_version != version:
        sys.exit("src/cl_dll/rc_version.h says %s: set it to %s, then relink client.dll" % (source_version, version))
    with open(os.path.join(BIN, "client.dll"), "rb") as f:
        client = f.read()
        if ("ReCoF-v%s\0" % version).encode("ascii") not in client:
            sys.exit("client.dll does not show ReCoF-v%s in the menu yet: relink it (build.py link client)" % version)
        # B562: a client.dll built without the achievements key signs with the public test key
        if b"RCA-UNOFFICIAL-BUILD" in client:
            sys.exit("client.dll is an unofficial achievements build: put the key in ReCoF-Launcher/keys/achievements.key "
                     "(or RECOF_ACHIEVEMENT_KEY), then relink it (build.py link client)")
    # B624: hl.dll's scoreboard statistics carry the release's weights (tools/build.py stat_stamp)
    import json
    stamp_path = os.path.join(ROOT, "build", "gen", "rc_statw.stamp")
    stamp = json.load(open(stamp_path)) if os.path.isfile(stamp_path) else {}
    with open(os.path.join(BIN, "hl.dll"), "rb") as f:
        hl_sha = hashlib.sha256(f.read()).hexdigest()
    if not stamp.get("official") or stamp.get("version") != version or stamp.get("hl_sha256") != hl_sha:
        sys.exit("hl.dll is not an official statistics build of %s: put the key in ReCoF-Launcher/keys/stats.key "
                 "(or RECOF_STATS_KEY), set the version, then relink it (build.py link hl)" % version)

    staged = []
    for rel, src, what in FILES:
        dest = os.path.join(stage, *rel.split("/"))
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        shutil.copyfile(os.path.join(BIN, src), dest)
        staged.append((rel, what))
    shutil.copyfile(COFLAUNCHAPP, os.path.join(stage, "CoFLaunchApp.exe"))
    staged.append(("CoFLaunchApp.exe", "settings launcher"))
    for name in sorted(os.listdir(EXTRA)):
        src = os.path.join(EXTRA, name)
        if os.path.isdir(src):
            # a folder of game files, such as cryoffear/resource/rml (the RmlUi trial's pages, B600)
            shutil.copytree(src, os.path.join(stage, name), dirs_exist_ok=True)
            for dirpath, _dirs, files in os.walk(src):
                for f in sorted(files):
                    rel = os.path.relpath(os.path.join(dirpath, f), EXTRA).replace(os.sep, "/")
                    staged.append((rel, "RmlUi page or font"))
            continue
        shutil.copyfile(src, os.path.join(stage, name))
        if name.endswith("VR.bat"):
            what = "VR test launch (-vr) with the console log on"
        elif name.endswith(".bat"):
            what = "test launch with the console log on"
        else:
            what = "ReCoF options for the launcher"
        staged.append((name, what))
    shutil.copyfile(openvr_dll, os.path.join(stage, "openvr_api.dll"))
    staged.append(("openvr_api.dll", "SteamVR's API, loaded only with -vr"))
    shutil.copyfile(os.path.join(OPENVR, "LICENSE"), os.path.join(stage, "openvr_api.LICENSE.txt"))
    staged.append(("openvr_api.LICENSE.txt", "the licence of openvr_api.dll"))

    # the commit of the last source change, which is what the binaries were built from
    commit = subprocess.run(["git", "-C", ROOT, "log", "-1", "--format=%h", "--", "src"],
                            stdout=subprocess.PIPE, text=True).stdout.strip()
    head = README_HEAD[args.channel].format(version=version)
    text = README.format(head=head, version=version, buildid=args.buildid, commit=commit, channel=args.channel)
    for rel, what in staged:
        text += "  %s  %s (%s)\n" % (sha256(os.path.join(stage, *rel.split("/"))), rel.replace("/", "\\"), what)
    with open(os.path.join(stage, "README-ReCoF-TEST.txt"), "w", encoding="ascii", newline="\r\n") as f:
        f.write(text)

    if not os.path.isdir(args.launcher):
        sys.exit("ReCoF-Launcher not found at %s (pass --launcher)" % args.launcher)
    cmd = ["cargo", "xtask", "pack-recof", "--dir", stage, "--version", version, "--channel", args.channel,
           "--min-launcher", args.min_launcher, "--buildid", args.buildid, "--notes-url", notes, "--out", upload]
    print(" ".join(cmd))
    if subprocess.call(cmd, cwd=args.launcher) != 0:
        sys.exit("pack-recof failed")

    # the same set in one zip for installing by hand
    full = os.path.join(upload, "ReCoF-v%s.zip" % version)
    with zipfile.ZipFile(full, "w", zipfile.ZIP_DEFLATED) as z:
        for dirpath, _dirs, names in os.walk(stage):
            for name in sorted(names):
                p = os.path.join(dirpath, name)
                z.write(p, os.path.relpath(p, stage).replace("\\", "/"))

    print("\nupload these to the GitHub release v%s of caixax/ReCoF:" % version)
    for name in sorted(os.listdir(upload)):
        p = os.path.join(upload, name)
        if os.path.isfile(p):
            print("  %-26s %9d  %s" % (name, os.path.getsize(p), sha256(p)[:16]))
    print('\n  gh release upload v%s -R caixax/ReCoF --clobber "%s" "%s" "%s" "%s"' % (
        version, os.path.join(upload, "recof-%s.zip" % version), os.path.join(upload, "recof-manifest.json"),
        os.path.join(upload, "recof-manifest.json.sig"), full))


if __name__ == "__main__":
    main()
