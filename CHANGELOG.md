# Changelog

## 1.1.0

### Before you update
- The game is now 64-bit and uses SDL3. Unpack it into a new folder.
- Your old save is imported the first time you start. The old file is kept, but new progress is saved to `Data/Saves/midas.sav`.

### New: Multiplayer
- Added King of the Hill, Pad Intentions, Capture the Flag and Swop'n'Pop.
- Added up to four teams, with Green and Gold.
- Added mirrored versions of every arena.
- Added a Random Arenas page to choose which arenas Random can pick.
- Added a Music page to choose the multiplayer music.
- Added a head picker on character select.
- Added a Cheats page with the solo cheats.
- Added names above players and radar height arrows.

### New: Everything else
- Added Co-Op: play the solo missions with 2 to 4 players in split screen.
- Added more split-screen layouts, and a separate window for each player.
- Added gyro aiming, touchpad support, adjustable rumble and controller lights.
- Added Vulkan rendering and HDR.
- Added License to Kill and Dark LTK difficulty options.
- Added Cheat Hints, Skip Intro, Cutscene Actions, More Guard Heads and More Bullet Holes.
- Added Mouse Acceleration and an outer deadzone setting.
- Added HD Font: use your own font files for the game's text.
- Added best times to the hundredth of a second.
- Added Random Blood for the Paintball cheat (thanks Nyxem64).

### Fixed
- Fixed guards thinking too often at high frame rates, which made them harder than on the N64.
- Fixed grenades sliding the wrong distance at high frame rates.
- Fixed see-through surfaces such as foliage drawing in the wrong order.
- Fixed Jungle ignoring its special room visibility settings.
- Fixed the wrong animation when strafing with two guns.
- Fixed driving the tank with a keyboard while an N64 controller is player 1.
- Fixed W, A, S and D in menus while an N64 controller is player 1.
- Fixed the watch's abort choice ignoring the keyboard's watch keys.
- Fixed a new controller getting the previous controller's layout.
- Fixed the sound playing too fast or too slow on some sound devices. The game now corrects it by itself.
- Fixed a crash when a texture could not be loaded.
- Added a Fixes page: Shoot-Through Fix now covers guards, Trevelyan no longer floats at the end of Cradle (thanks Wreck), and killing Xenia on Train gives the longer timer.

## 1.0.2b

### New
- Added a Weapon FOV option to keep the gun at its normal size at any FOV.
- Added a HUD Scale option.
- Added an Armor Pickup HUD option.
- Added a Setting Help box that explains the selected option.
- Added an FPS counter option.
- Added an option to mute audio when the window isn't focused.
- Added an option to keep controllers working when the window isn't focused.
- Added an option to stop Aim + Down from crouching.
- Added look up/down settings for mouse and keyboard.
- Added bindable watch up/down keys.
- Added Fast Pause for a faster watch.
- Added support for Project64 save files.

### Fixed
- Fixed auto aim not centring when pressing aim.
- Fixed the Dam truck getting stuck.
- Fixed Bond getting stuck on guards and objects at high frame rates.
- Fixed crackling and uneven gunfire audio (thanks JayBeest).
- Fixed audio not starting on some systems.
- Fixed the crosshair moving in big steps.
- Fixed aim and sniper zoom stuttering at high frame rates.
- Fixed debris, glass and screen animations stuttering at high frame rates.
- Fixed the Wide HUD drifting.
- Fixed Classic Mode on the end credits.
- Fixed Classic Mode N64 AA turning off other Classic Mode parts.
- Fixed level scripts not starting after skipping the intro swirl.
- Fixed the watch inventory skipping items with keys or the D-pad.
- Fixed zoom and lean controls with N64-style pads (thanks JayBeest).
- Fixed target time cheats not saving with Unlock All.
- Fixed building with GCC 15 (thanks Paul Grandperrin).
- Fixed high memory use at startup.
