# Making campaigns

How custom campaigns work in ReCoF, for the people who make them. Everything made for vanilla Cry of Fear keeps working as it is; ReCoF adds a folder of its own for each campaign, its own save slots, a skill.cfg, scripts and checks. Scripts have their own guide: [scripting.md](scripting.md). The entity definitions for the editors are in [sdk/](../sdk/README.md).

## Where a campaign lives

**The old way still works.** A campaign extracted into `cryoffear/`, with its `.custom` file in `cryoffear/maps/`, shows in the Custom Campaign list and plays as in vanilla. Its files mix with the game's and with other campaigns' files, and removing it is by hand.

**The ReCoF way: a folder of its own.** Put the campaign in `cryoffear/custom/<folder>/`, laid out like `cryoffear/`:

```
cryoffear/custom/mycampaign/
    maps/mycampaign.custom
    maps/my_map1.bsp
    maps/my_map2.bsp
    models/...
    sound/...
    gfx/env/...       (skies)
    txtfiles/...      (subtitles, phone messages)
    notes/...
    skill.cfg         (optional, see below)
    scripts/...       (optional, see scripting.md)
```

A zip made for vanilla works unchanged: extract it into its own folder in `custom/`. A zip whose top folder is `cryoffear/` works too (`custom/<folder>/cryoffear/...`).

While the campaign runs, its folder is searched before the game's, so a file it ships replaces the game's for that campaign only; nothing is written into it (settings and saves go where they always go). Notes, subtitles, phone messages and music that the game reads straight from disk are looked up in the campaign folder first too.

A few files are read once, when the game starts, and are not taken from a campaign's folder until the game restarts: sprites already loaded, `decals.wad`, `titles.txt`.

## The .custom file

The list shows every `maps/*.custom` file. It holds three quoted pairs:

```
"firstmap" "my_map1"
"description" "My Campaign"
"author" "My Name"
```

- `firstmap`: the map New Game starts, a plain map name, up to 63 characters (no spaces, `;`, `%` or quotes).
- `description`: the title in the list, up to 63 characters.
- `author`: up to 63 characters.

ReCoF's Custom Campaign browser also reads keys of its own when a file has them:

```
"version" "1.2"
"icon" "resource/icon.png"
"thumbnail" "resource/thumbnail.jpg"
"about" "A few lines on the campaign: what it is about, how long it takes."
"recof" "0.2.8"
"website" "https://example.com/my-campaign"
```

- `icon`: a small square picture beside the title in the list (128 by 128 is plenty).
- `thumbnail`: a 16:9 picture over the description (640 by 360 or more).
- `about`: up to 600 characters, shown under the title and author.
- `version`: up to 31 characters.
- `recof`: the oldest ReCoF the campaign needs (for scripts or keys added in that version). An older ReCoF still lists and plays it, with a line saying which version it was made for. A beta of that version counts as that version.
- `website`: a link, starting with `https://` or `http://`, opened in the player's browser by a Website button. A link with spaces, quotes or other characters an address does not have is left out.
- `banner`: the same as `thumbnail` (the name the campaign plan used); `thumbnail` wins when a file has both.

The pictures are TGA, PNG, JPG or BMP files, with paths from the campaign's folder (from `cryoffear/` for a campaign in `maps/`). A picture that is missing leaves an empty place. The template campaign has the first four ([sdk/template](../sdk/template/README.md)).

Other keys are ignored by vanilla and by ReCoF, so a file stays readable everywhere. A value must not be exactly `firstmap`, `author` or `description`, or the parser takes it for a key.

## Saves

A campaign in its own folder has its own five slots: `SAVE/<folder>_cofsave<n>.sav`, with `cryoffear/SAVE/<folder>_saveinfo<n>.cof` (the folder's name in lower case, other characters as `_`). A campaign in `maps/` uses the `.custom` file's name the same way. The main game's slots are not touched. A campaign that has saves gets a Load button in the list; save points and the game over screen show the running campaign's slots.

## Difficulty values: skill.cfg

A campaign can ship its own `skill.cfg` in its folder, written like the game's (`cryoffear/skill.cfg`): one variable and its value per line, such as `sk_stranger_health1 "300"` (the last digit is the difficulty, 1 to 4). When the campaign starts, its values replace the game's; another campaign or the main game puts the game's back. Only the skill variables are read (`sk_...` and the four `bullet_punch` and `blast_punch` values); any other line is left out, so the file cannot run commands or change settings. With `developer 1` the console says how many values were set (`custom/<folder>/skill.cfg: 12 skill values set`).

## Its own menu

A campaign in its own folder can have a main menu of its own, `resource/rml/menu.rml`, which the game shows when the campaign is picked: its own pictures, music, buttons and pages, written in RML and RCSS. See [campaign-menus.md](campaign-menus.md).

## Its own HUD

A campaign in its own folder can draw a HUD of its own over the game, `resource/rml/hud.rml`: bars, counts and pictures of its own look, with the game's values (health, stamina, the weapon's clip and ammo) at every picture, and values from its scripts. It can hide Cry of Fear's health bar, stamina bar, ammo display and crosshair to take their place. See [campaign-hud.md](campaign-hud.md).

## What maps may do

- `trigger_command` and `trigger_changecvar` run only what the game itself needs: the commands `map`, `changelevel`, `restart`, `reload`, `echo`, `play`, `speak`, `stopsound`, and a list of variables maps use: the movement values (`sv_gravity`, `sv_friction`, `sv_maxspeed` and the other physics values), the sky (`sv_skyname`, `sv_skycolor_*`, `sv_skyvec_*`), `sv_disablehints`, `sv_coop_music`, `map_trigger_ent`, `map_trigger_ent_map`, `mp_allowmonsters`, `mp_falldamage`, `mp_flashlight`, `mp_footsteps`, `room_type`, `v_dark` and `r_weather`. Anything else is refused with a line in the console. A player who trusts a campaign can type `rc_map_commands 0` to allow everything. A dedicated server refuses nothing.
- Configuration files (`.cfg`) in a campaign's folder are never run: `exec` reads the game's and the player's own.
- Achievements never count in custom campaigns.

## Making and testing

1. **The editor.** Load `sdk/cryoffear.fgd` in J.A.C.K., Hammer or TrenchBroom (see [sdk/README.md](../sdk/README.md)). It is made from the game's code: each key's description says how the game reads it. The template campaign in [sdk/template](../sdk/template/README.md) shows a save point, a note, a key and its door, a monster, a level change, a chapter title and an ending, with its map sources.
2. **Compile** as for any GoldSrc map, with the game's WADs.
3. **Play it from its folder** without the menu: in the console, `rc_campaign mycampaign`, then `map my_map1`. `rc_campaign ""` goes back to the main game. The console says `Campaign folder: custom/mycampaign` when the folder is mounted.
4. **Check it:** `rc_campaign_check mycampaign` lists
   - the campaign's files and size, by folder, and its `.custom` with the first map;
   - what its maps name and nobody has: models, sprites, sounds, music, pictures, the next maps of `trigger_changelevel`, the WADs and the sky faces of `worldspawn`, with the maps that name them;
   - the level changes between its maps: each `trigger_changelevel` needs its landmark in both maps, and the next map needs a `trigger_changelevel` back with the same landmark, or the game crashes as the next map starts (make that one use only, spawnflags 2, when the player must not go back);
   - the game's files it replaces;
   - files another installed campaign ships under the same name.
   It reads what the maps' entities name, not what the game's code loads for them (a monster's own model), so a monster with a model of your own still needs a play test.
5. **Scripts:** `rc_script_check mycampaign` compiles them without playing ([scripting.md](scripting.md)).

## Sharing

Zip the folder (`mycampaign/` and what is inside it). Players extract it into `cryoffear/custom/`. For vanilla Cry of Fear players, the same files extracted into `cryoffear/` work as before, without what only ReCoF does (its own slots, skill.cfg, scripts).
