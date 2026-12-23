# ReCoF

[![Downloads](https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Fcaixax%2FReCoF%2Fbadges%2Fdownloads.json)](https://github.com/caixax/ReCoF/releases) [![Stable](https://img.shields.io/github/v/release/caixax/ReCoF?label=stable)](https://github.com/caixax/ReCoF/releases/latest) [![Beta](https://img.shields.io/github/v/release/caixax/ReCoF?include_prereleases&label=beta&color=orange)](https://github.com/caixax/ReCoF/releases) [![Launcher](https://img.shields.io/github/v/release/caixax/ReCoF-Launcher?label=launcher&color=blueviolet)](https://github.com/caixax/ReCoF-Launcher/releases/latest) [![Cry of Fear 1.6a](https://img.shields.io/badge/Cry%20of%20Fear-1.6a-8b0000?logo=steam)](https://store.steampowered.com/app/223710/) ![Windows](https://img.shields.io/badge/platform-Windows-0078D6) ![Linux](https://img.shields.io/badge/Linux-through%20Proton-FCC624?logo=linux&logoColor=black) [![Discord](https://img.shields.io/badge/Discord-join%20the%20server-5865F2?logo=discord&logoColor=white)](https://discord.gg/m63drEUJ4v)

Cry of Fear improved version.

ReCoF fixes the bugs of **Cry of Fear** (Steam release, version string `1.6a`) and improves the game, starting from the source of [DeCoF](https://github.com/caixax/DeCoF), the complete matching decompilation of every retail binary: the game DLLs, the engine, the Paranoia renderer, the menus and both launchers.

> [!IMPORTANT]
> ReCoF is work in progress. Test it only in a copy of the game, never in your Steam installation.

> [!TIP]
> The recommended way to install and play ReCoF is the [ReCoF Launcher](https://github.com/caixax/ReCoF-Launcher/releases/latest). It makes the copy of the game for you, checks every file it downloads, keeps ReCoF and itself up to date, and backs up your saves before each update. Installing a release zip by hand still works.
>
> **On Linux**, install the launcher with one command. It works on Arch, Fedora, Debian, Ubuntu and the distributions based on them, openSUSE, SteamOS and Bazzite, and the launcher runs ReCoF through Steam's Proton:
>
> ```sh
> curl -fsSL https://recof.dev/install.sh | bash
> ```

> [!WARNING]
> **Windows 11 and Smart App Control.** ReCoF's files are not digitally signed yet. On a PC where Smart App Control is on, Windows refuses to load them and the game stops with a "Bad Image" error that names `hw.dll` (error status `0xc0e90002`). To play ReCoF, turn it off: open **Windows Security**, go to **App & browser control**, click **Smart App Control settings** and choose **Off**. A shortcut: press Win+R, type `windowsdefender://smartapp/` and press Enter. On many versions of Windows 11 it cannot be turned back on afterwards without resetting Windows; Microsoft Defender keeps protecting the PC either way.
>
> Windows 10 is not affected, nor is Windows 11 when Smart App Control is off or still in evaluation mode. The ReCoF Launcher checks this and warns you before it starts the game.

Questions, bug reports and news: the [ReCoF Discord](https://discord.gg/m63drEUJ4v).

## Verifying a download

Releases carry `SHA256SUMS`, the SHA-256 of each of their files, and `SHA256SUMS.asc`, a PGP signature of that list by the ReCoF release key. The ReCoF Launcher checks every file against its own signed manifest anyway; this is for anyone who installs a zip by hand.

The key is `ReCoF releases (caixax)`, fingerprint `AAA8 6952 0011 4022 91AE  6B18 2531 3F84 3590 FF2A`. It is [RELEASE-KEY.asc](RELEASE-KEY.asc) in this repository and [recof.dev/recof-release-key.asc](https://recof.dev/recof-release-key.asc); the fingerprint must be the same in both.

```
gpg --import RELEASE-KEY.asc
gpg --verify SHA256SUMS.asc SHA256SUMS
sha256sum -c SHA256SUMS --ignore-missing
```

You want "Good signature from ReCoF releases (caixax)", then OK for each file you downloaded. The warning that the key "is not certified with a trusted signature" only means you have not signed the key yourself. On Windows, Git for Windows and Gpg4win both include gpg, and PowerShell's `Get-FileHash <file>` prints a file's SHA-256 to compare with the list.

## Principles

- **DeCoF stays faithful.** DeCoF reproduces retail exactly, bugs included. Fixes and improvements are made here. Corrections to the decompilation itself, such as a wrong name or a real mismatch, go to DeCoF and are merged in.
- **Speedrun techniques stay.** Movement tech, skips and exploits that runners use are not removed unless they crash the game or corrupt saves. When a fix changes something runners rely on, the original behavior stays available behind a cvar.
- **New cvars and commands use the prefix `rc_`.**
- **Retail saves keep loading.** A fix that has to change a save table versions it and still reads the old format.
- **Every change is measured against the baseline.** Before any fix, a ReCoF build is identical to DeCoF's except for build stamps and the name of the build folder, so each fix can be checked to change only the functions it means to change (docs/baseline.md). hl.dll and client.dll are built with a current compiler since Sprint 5, so their code no longer matches retail byte for byte; DeCoF's tools compare a unit with the retail compiler.

## Building

The tools and steps are the same as DeCoF's: see "Building it yourself" in the [DeCoF README](https://github.com/caixax/DeCoF#building-it-yourself) and [docs/tooling.md](docs/tooling.md).

1. Copy your Cry of Fear game folder, the one that holds `cof.exe`, to `versions/1.6a`. The scripts only read it.
2. Install the compilers listed in the DeCoF README, and the Visual Studio 2022 Build Tools (C++ workload, MSVC 14.44, Windows 11 SDK 10.0.26100) for hl.dll and client.dll. The default locations are under `I:\Tools` and the Visual Studio default; the paths are set at the top of `tools/msvc.py`, `tools/msvc1444.py`, `tools/msvc6.py` and `tools/coflaunchapp/build.py`.
3. Put the third-party headers into `refs/`: `halflife`, `a3d-sdk`, `bzip2-1.0.2-dl`, `dxheaders`, `irrklang-1.6.0` and `id3lib-3.8.3`, from the sources in the DeCoF README.
4. Fetch the submodules, discord-rpc and RapidJSON for the Discord status: `git submodule update --init`.
5. Build:

```
python tools/build.py link hl
python tools/build.py link client
python tools/build.py link hw
python tools/build.py link opengl32
python tools/build.py link gameui
python tools/build.py link launcher
python tools/coflaunchapp/build.py
python tools/make_dist.py --bin build/bin
```

The binaries land in `build/bin`, and `dist/` becomes a copy of the game that runs them.

The server game DLL also builds for Linux, as `hl.so`, for the [ReCoF Server](https://github.com/caixax/ReCoF-Server) on a Linux machine. On Linux (or WSL) with GCC's 32-bit libraries (`gcc-multilib g++-multilib`), run `python3 tools/build_linux.py`; it compiles the same files as `hl.dll` and writes `build/linux/hl.so`. Build it on the oldest system it has to run on: it needs that system's C library.

## Making a release

Releases are installed and updated by the [ReCoF Launcher](https://github.com/caixax/ReCoF-Launcher), which only accepts the format described in its [docs/releases.md](https://github.com/caixax/ReCoF-Launcher/blob/master/docs/releases.md): `recof-<version>.zip`, `recof-manifest.json` and its Ed25519 signature `recof-manifest.json.sig`. After building every binary as above:

```
python tools/make_release.py --version 0.2.0 --channel beta
```

It stages the binaries in game folder layout with `Play ReCoF.bat` and `tools/dist_extra/recof-cvars.json` (the options the launcher shows; add a new `rc_` cvar there when it should appear in the launcher), and runs `cargo xtask pack-recof` from a ReCoF-Launcher checkout next to this one, which signs the manifest with the launcher key. Both sets carry the rebuilt `CoFLaunchApp.exe`; the script also writes `ReCoF-v<version>.zip`, the same files in one zip for installing by hand. Upload the four files from `build/release/v<version>/upload` to the GitHub release `v<version>`; its body is the changelog the launcher shows. A beta is a GitHub prerelease, which launchers on the stable channel do not see. Once the release is published, `python tools/pgp_sign_release.py --tag v<version>` adds `SHA256SUMS` and `SHA256SUMS.asc` to it (`--repo caixax/ReCoF-Launcher` and so on for the other repositories); it needs the release key, which only the release machine has.

## Merging DeCoF corrections

ReCoF keeps DeCoF's history, so later corrections to the decompilation merge in directly:

```
git remote add decof https://github.com/caixax/DeCoF.git
git fetch decof
git merge decof/master
```

## Documentation

| File | What it covers |
|---|---|
| [docs/tooling.md](docs/tooling.md) | The tools a build needs and the commands |
| [docs/original_bugs.md](docs/original_bugs.md) | Bugs of the retail game found during the decompilation, the starting point for ReCoF's fixes |
| [docs/bugs.md](docs/bugs.md) | The bug inventory: every known problem, its evidence, severity, runner impact and fix plan |
| [docs/speedrun.md](docs/speedrun.md) | Speedrun techniques ReCoF keeps, and the runner tools that depend on the binaries |
| [docs/scripting.md](docs/scripting.md), [docs/script-api.md](docs/script-api.md) | Scripts for custom campaigns: how to write them, and every function they have |
| [docs/baseline.md](docs/baseline.md) | The baseline build every fix is compared with, and how to compare (`tools/compare_build.py`) |
| [docs/feasibility/](docs/feasibility/README.md) | Feasibility studies for the larger projects: GPU and multicore, `rc_hlmovement`, a launcher repository, a server SDK |

The decompilation's own notes (how each compiler was identified, the source workflow, struct layouts, reference repositories and their licenses) and its tools stay in [DeCoF](https://github.com/caixax/DeCoF).

## Credits

- **Team Psykskallar** made Cry of Fear. ReCoF fixes and extends their game and ships none of its assets.
- **Valve** made the GoldSrc engine and the Half-Life SDK that Cry of Fear is built on.
- **BUzer** wrote the Paranoia renderer that Cry of Fear's client and OpenGL wrapper come from.
- **cd_n0** made RebuiltSimon. ReCoF's information panel, HUD numbers, jump speed, ducktap and autojump were written from its source and follow it closely, so that code ([src/cl_dll/rc_speedrun.cpp](src/cl_dll/rc_speedrun.cpp)) stays under the GNU GPL 3, as cd_n0 asked.
- **YaLTeR** made BunnymodXT, whose practice commands, crosshair, timer and ideas ReCoF follows, and the fork of discord-rpc that ReCoF's Discord status uses.
- **IlyaTsyganov** wrote the Cry of Fear LiveSplit script, whose timing rules ReCoF's run timer follows.
- **Discord** made discord-rpc, and **Tencent and Milo Yip** made RapidJSON; both are MIT and come in as submodules.
- **The Inter Project Authors** made Inter, the menus' font, under the SIL Open Font License 1.1; GameUI.dll carries a subset of it ([src/gameui/fonts](src/gameui/fonts)).
- **Meta** drew the controllers on the VR menu's Controls page (its controller art), under the terms beside the picture in `cryoffear/resource/rml/vr`.
- **Red Hat and Google** made Liberation Sans (from Google's Arimo), the font of the smooth HUD text, under the SIL Open Font License 1.1; it ships unchanged with its licence in `cryoffear/resource/rml/fonts`.

## License

See [LICENSE](LICENSE), which keeps DeCoF's terms and adds ReCoF's own code. In short: the code written for ReCoF (the `rc_` files, the options and server list pages, and every change ReCoF made to the game's code) and the tools and documentation are under the MIT License. The speedrun aids that come from RebuiltSimon ([src/cl_dll/rc_speedrun.cpp](src/cl_dll/rc_speedrun.cpp)) are under the [GNU GPL 3](LICENSES/GPL-3.0.txt). Code derived from the Half-Life SDK stays under the [Half-Life 1 SDK License](LICENSES/Half-Life-1-SDK.txt) (free distribution only), and code derived from Paranoia under Paranoia's terms. The code reconstructed from the Cry of Fear binaries belongs to its original authors, and no rights over it are granted.

If you use ReCoF or DeCoF in your own project, a fork or a mod, please credit them: name ReCoF and DeCoF by caixax and link to https://github.com/caixax/ReCoF in your README or credits. The MIT parts already require that the copyright notice and the license text stay with every copy.

This project is not affiliated with or endorsed by Team Psykskallar or Valve. The repository contains no game assets or retail binaries; you need your own copy of Cry of Fear.
