# VR (work in progress)

Cry of Fear in a headset through SteamVR, on the `openvr` branch. It only switches on when the game starts with `-vr` (or `-openvr`): without it client.dll never loads `openvr_api.dll` and every VR hook returns at once, so flat play, its settings in config.cfg and the speedrun tools are unchanged. The first headset tests are with a Meta Quest 3S (2026-11-21). The bug rows are B510 to B539 in [bugs.md](bugs.md); the design is in the research report (`I:\COFPP\reports\ReCoF VR version research.md`, local).

## Starting it

1. Start Steam, then SteamVR. A Quest connects through Steam Link (free, wireless), Quest Link (cable or Air Link) with SteamVR, or Virtual Desktop in its SteamVR mode. Set the headset to 72 or 90 Hz: the game runs at most 100 frames a second.
2. In the game folder, double-click `Play ReCoF VR.bat` (windowed 1280 x 720 with `-vr -novid`). `openvr_api.dll` must be next to `cof.exe`. If Steam runs as administrator (for example started from an administrator PowerShell), start the .bat from that same shell: a game started without administrator rights cannot reach that Steam and stops with "Failed to initialize authentication interface".
3. The window on the desktop shows the left eye with the HUD over it. The console goes to `qconsole.log` next to `cof.exe`; its `ReCoF VR:` lines say what the headset reported and what went wrong.

The HUD and the menus have the window's shape in the headset, so a 16:9 window gives a 16:9 screen.

## The menu

The main menu is on a crossing of the city in the rain, with streets on every side. The game makes that map itself the first time, from your own `cryoffear/maps/c_city.bsp` (`maps/c_game_menu_vr.bsp`, about 15 MB; delete it whenever you like, it is made again). The menu hangs in the street beside you: point with the right hand (or the left one, see Main hand) and press its trigger.

- **VR settings** has the comfort settings, the hands and the picture, without the console. **Controls** shows what every button does and changes it: point at a row to see the button on the controllers, click it and choose what it should do. **Game options** opens the game's own Options.
- In a level, Y opens the same menu over the paused game: Resume, Load game, Main menu, VR settings, Controls, Game options, Quit.
- B or Y goes a step back, the right stick scrolls lists, and the right controller buzzes over a button.
- `rc_vr_menu 0` gives back Cry of Fear's picture menu on its own map, and Escape's menu on Y.

## Controls (Quest Touch layout)

These are the defaults; the VR menu's Controls page changes what the triggers, the grips, A, B, X, Y, the stick clicks and the right stick up and down do. The left stick always walks and the right one always turns. The game's hints name the controller's button; the ones that make no sense in a headset (ironsights, holding the breath) are left out or say something else, and the first time you hold each kind of gun a hint says how to load it (`resource/vr_hints.txt`; Hints in the settings shows them again).

| Control | In the game | With a menu, the inventory or the console open |
|---|---|---|
| Left stick | Move, relative to the head (`rc_vr_movehand 1`: to the left hand) | |
| Left stick click | Sprint (hold) | |
| Right stick left or right | Snap turn (`rc_vr_snapturn` degrees; 0 for smooth turning at `rc_vr_turnspeed`) | |
| Right stick up or down | Jump or crouch | Scroll |
| Right trigger | Fire; a melee weapon also attacks when its hand swings | Click where the laser points |
| Left trigger | Secondary attack (aim down the sights) | |
| Right grip | Use; at a holster, take its quick slot; at a weapon in the left hand, hold it too or take it | |
| Left grip | Dodge; at a holster, take its quick slot; with the left hand in front of the gun, hold it with both hands; at the weapon's grip, take it | |
| A | Reload (with a magazine gun: drops the magazine, or lets the slide go); held half a second in a cutscene, skips it | |
| B | Next quick slot; held 0.3 s and let go, drops or throws the weapon | Back |
| X | Inventory | Close the inventory (whichever button has it) |
| Y | The VR menu, the game paused (Y also when no button has the menu) | Back |
| Both grips held 1.5 s | Recenter (also `rc_vr_recenter`) | |

Either hand can have the weapon. To change hands, close the free hand's grip at the weapon's own and draw the hands apart, or, with both hands on it, press the grip of the hand that has it. With something in each hand, the grip of the hand with the second one, pressed beside the other, makes them change places. The two triggers go with the weapon: the hand that has it fires, the other has the left trigger's action. Main hand in the settings (`rc_vr_mainhand`) says which hand has it at first and which one points at menus.

Dropping and throwing: hold the button of the next quick slot (B) until the controller buzzes, and let it go: the weapon leaves the hand with the hand's speed, bounces and lies flat, as the game's own dropped weapon, with its rounds. What the inventory does not let you drop (the phone, the radio, some places) stays. A weapon thrown far, down a hole or out of the level comes back to where you stood. With Weapons on Hold the grip (`rc_vr_holdgrip 1`), a weapon is held by its hand's closed grip and falls, or flies, when it opens; if the other hand holds it too, it goes to that one.

Picking up: a hand within 20 cm of a weapon, a clip or a key buzzes, and its grip takes it. A weapon goes into that hand, and back into the quick slot it was dropped from if that is still empty.

Reloading by hand, for the guns with a magazine (Glock, P345, VP70, TMP, M16, FAMAS, MP5, G43):

1. Magazine out: A drops it, and its rounds are lost, as in the game's own reload; or close the free hand's grip at the magazine and pull it down, and it stays in that hand. Let go behind the shoulder, it goes back into the backpack with its rounds; anywhere else it falls.
2. A new one: the free hand behind its own shoulder (a buzz), and its grip.
3. In: bring it up to the gun; it goes in by itself.
4. If the gun was empty, the slide or the charging handle: take it with the free hand's grip, pull it back and let go. A does it too.

The round in the chamber stays, so a gun with its magazine out still fires once. Weapon models with other bones reload with the button.

The guns that are loaded round by round take their rounds from the backpack too: the free hand behind its own shoulder, its grip closed, gets a handful, and with it held at the gun one goes in every half second.

- Shotgun: hold the pump with the free hand (its grip in front of the gun), pull it back and push it forward after each shot; the empty shell flies out as it goes back. Shells go in under it, at any time. The first shell of an empty gun has to be pumped in.
- Rifle: take the bolt with the free hand's grip, pull it back and push it forward after each shot. Left back, the rifle is open for its rounds.
- Revolver: A swings the cylinder out and the empty cases fall; the rounds go in; A, a flick of the gun to the side or a push of the free hand shuts it.

A works the pump and the bolt too, and until they are worked the trigger only clicks. With Pump and bolt on By itself (`rc_vr_pump 0`) the gun does it after each shot, as in the flat game. Reload in the settings (`rc_vr_reload 0`) gives the button's reload to all of them.

A weapon in each hand: take the second one from its holster, or from the floor, with the free hand. The two that go together are the game's own pairs (pistols, the switchblade, the nightstick, the branch, one light); any other weapon replaces the one in use. Each trigger fires, or swings, what its own hand has, and the shots go where that hand points. With two pistols, or one beside a light, there is no free hand to reload with: A drops the magazines of those that are not full, and a hand taken to a hip or behind its shoulder comes back with its pistol loaded. (The flat game reloads neither.) B held and let go drops the one in the right hand.

Holsters: a hand at the right hip, the left hip or over the right shoulder, then its grip, takes quick slot 1, 2 or 3 into that hand; the controller buzzes when the hand comes into one. The same grip puts it back when the hand has that slot's weapon. Any weapon let go in a holster (B held and let go, or the grip opened with Hold the grip) goes into its quick slot, and what was in it changes places. With everything put away both hands are free. Crouching for real crouches the player. On a ladder and under water the head gives the way up and down.

## What it does

- Each eye is drawn on its own with the headset's projection, through the engine's own view loop; 4x multisampling; the second eye repeats the first one's picture without running the frame's effects again.
- The head moves the eyes from where the game puts the player's eye (leaning stays a lean; after a step of about 20 cm in the room the body walks under the head, and stops at walls). The stick turns the world round the head; a scene's camera turns the world while the head looks round in it.
- The hands and the weapons are separate. Both hands are always the same ones, from `v_actions.mdl` (the doctor's in his campaign): open, closed or pointing as the fingers are on the trigger and the grip. Each weapon model is drawn without the hands that are part of it, held still at the grip while its slide, magazine, bolt or blade still move, and the hand closes round it as in the weapon's own resting animation. A gun points along the aim; an axe, a knife or the phone stands in the fist; the lantern hangs from the hand. Nothing is copied or shipped: the game's own models are split as they are drawn.
- The palm sits where SteamVR says each kind of controller is held. The free hand has its own controller, with the flashlight, the lantern or the second weapon in it.
- With the free hand's grip held in front of a gun, that hand goes on the gun where its model has it (the right one on the other side, as in a mirror); right beside a pistol it holds the pistol without turning it; with an axe or a hammer the handle runs through both hands.
- Shots leave from the gun in the hand, on its barrel's line, and go where it points (the server takes the gun's position from each command and never fires through a wall between the eye and the hand): a red dot marks the spot. No 2D crosshair or sniper scope overlay in VR.
- The HUD hangs in front of the head with its dark parts see-through; menus, the inventory and the console are on a fixed panel, used with a laser from the main hand. The VR menu is glass: the street, or the level, shows between its panels. With the game's own menu, its dialogs or the console open in a level, the panel shows the game flat with the menu over it, in a dark room.
- Keypads, the computer, the telephones, the fuse box, the statues and the questions (saving, giving something away) and the list of saved games stand in the world, 17 to 44 cm wide, before the thing that was used and within reach. The weapons are put away while one is open and both hands point: a fingertip that goes through a key presses it, with a buzz, and a dot shows the place under the finger. The laser and the trigger work from further away. B or Y closes it.
- The computer that asks for a user name and a password has a keyboard under its screen, pressed the same way: Tab changes between the two fields, Enter goes from the user name to the password and then logs on, the arrow deletes a letter.
- The combination padlock hangs before the player, 20 cm wide, in the level itself (the flat game shows it in a room of its own): a fingertip on a dial turns it by one, and so do its four buttons under it.
- Hands and weapons are scaled to a real palm (Cry of Fear's are drawn far bigger than life, for the eye). The fire axe, the sledgehammer, the pickaxe and the shotgun, which are small for their hands, are drawn 1.25 to 1.7 times longer.
- No screen noise or zoom blur in VR.
- A button still held when a menu or a panel opens or closes counts only after it is let go (X that closes the inventory does not open it again, the trigger that clicks a menu does not fire).
- The VR textures take their names from the client's own range, so a level change or a loaded save cannot overwrite them.
- The grayscale of the black and white scenes and the screen fades are drawn in both eyes.
- The near plane is 5 cm, so a gun raised to the eye is not cut.
- Closing SteamVR during a game switches VR off and the game goes on flat.

## Settings

| Setting | Default | What it does |
|---|---|---|
| `rc_vr_aimpitch` | 35 | Degrees the gun points under the controller's own forward; change it if shots go above or under the controller's line |
| `rc_vr_hand_fwd`, `rc_vr_hand_right`, `rc_vr_hand_up` | 0, 0, 0 | Moves the hands from where SteamVR says the controller is held, in cm |
| `rc_vr_scale` | 37.5 | Game units a metre (the world's size) |
| `rc_vr_roomscale` | 1 | The body walks to where the head is in the room; 0: it stays, and the head only leans |
| `rc_vr_lean` | 24 | How far the head may lean away from the body, in units |
| `rc_vr_snapturn`, `rc_vr_turnspeed` | 45, 180 | Snap turn degrees (0: smooth), smooth turn degrees a second |
| `rc_vr_movehand` | 0 | 1: move towards where the left hand points |
| `rc_vr_hidearms` | 1 | 0 shows the hands' arms |
| `rc_vr_handscale` | 1 | The size of the hands and of what they hold (1: a palm of 9.7 cm) |
| `rc_vr_bind_lt`, `_lg`, `_x`, `_y`, `_ls`, `_rt`, `_rg`, `_a`, `_b`, `_rs`, `_ru`, `_rd` | see Controls | What a control does (left trigger, left grip, X, Y, left stick click, right trigger, right grip, A, B, right stick click, right stick up, right stick down): attack, attack2, attack3, use, reload, jump, duck, sprint, dodge, inventory, objectives, toggle, nextslot, slot1, slot2, slot3, flashlight, menu or none |
| `rc_vr_mainhand` | 1 | The hand that has the weapon at first and points at menus: 1 right, 0 left |
| `rc_vr_holdgrip` | 0 | 0: a weapon stays in the hand; 1: it is held by the closed grip and falls when that opens |
| `rc_vr_reload` | 1 | 1: guns are reloaded by hand; 0: with the button |
| `rc_vr_pump` | 1 | 1: the hand works the shotgun's pump and the rifle's bolt after each shot; 0: they work by themselves |
| `rc_vr_hints` | 0 | The loading hints already shown, one bit each; 0 shows them again |
| `rc_vr_lefthand` | 1 | Shows the hand without the weapon |
| `rc_vr_twohand` | 1 | Both hands on the gun with the free hand's grip |
| `rc_vr_handshots` | 1 | Shots leave from the gun; 0: from the eye, aimed at the point the gun points at (and nothing can be dropped, picked up or reloaded by hand) |
| `rc_vr_swing` | 2.2 | Metres a second a swing needs to hit with a melee weapon (0: off) |
| `rc_vr_holsters`, `rc_vr_hip_drop` | 1, 0.6 | The holsters, and how far under the eyes the hips are, in metres |
| `rc_vr_physcrouch` | 1 | Crouching for real crouches the player |
| `rc_vr_hud_dist`, `rc_vr_hud_width` | 1.6, 1.5 | The HUD screen's distance and width, in metres |
| `rc_vr_menu_dist`, `rc_vr_menu_width` | 1.8, 2.2 | The menu panel's |
| `rc_vr_renderscale` | 1 | The eye size against SteamVR's recommended one (read at start) |
| `rc_vr_msaa` | 4 | Multisampling samples (read at start; 0 for none) |
| `rc_vr_menu` | 1 | The VR menu and its street; 0: the game's own menu |
| `rc_vr_mirror` | 1 | The left eye in the desktop window |
| `rc_vr_vignette` | 0 | Darkens the edges of the view while the sticks move or turn the player (up to 1) |
| `rc_vr_debug` | 0 | 1 prints a line a second (frame rate, hands, pointer or game, the right stick, jump and crouch) |

`rc_vr_info` prints the state.

## Not done yet

- The screen blur (damage, under water) is off in VR.
- No wrist HUD, no OpenXR backend (OpenVR only, so SteamVR is needed).
- The game window takes the focus back every 2 s when another window has it, because the engine slows down while it is inactive.
