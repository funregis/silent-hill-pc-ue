# Split screen

*MULTIPLAYER > Split Screen* starts a game for two players on one computer and one display. Each plays Harry in a half of the screen; player 2 wears other clothes (a red jacket and beige trousers) so the two are told apart. Nothing goes to the network, and no master server is needed.

## Playing

- **The halves**: side by side or one above the other, *Options > Graphics > Split Screen* or on the page itself (`split_screen` in `config.cfg`: 0 or 1). A change during a game moves both halves at once.
- **The controls**: the keyboard and the mouse are always player 1's. With one gamepad, the gamepad is player 2's; with two, the first is player 1's and the second player 2's. A gamepad plugged in during the game is handed out the same way.
- **Beginning**: a new game starts where every shared game of the base story does (`new_game` in `coop.json`), or pick a save. Only player 1 saves, as a room's host does.
- **Sound**: the music, the voices and the movies play once. Player 2's effects fade out with the distance between the two players when they stand on the same map, since player 1's game plays the same ones.
- **Ending**: when either window closes or player 1 leaves the game from the session's menu, the other half ends too; player 1's window takes back its own mode and size.

## Staying together

The two players stay together where the story needs it. In `gamedata/scripts/game.lua` the `coop.event` handler holds, while `sh.coop.split_screen()` is `"on"`:

- every scene (whatever plays as `gather`), and
- every way to another map, which then takes both players along (`play = "door"`), besides the one-way places of the table `STORY_GATES`,

until both stand within 10 m of each other. The player who got there first reads that the other is awaited. An event with a trigger area on the ground keeps him at the edge of that area, so he cannot walk past a scene alone; an event without an area waits without blocking the others, so a door between the two still opens.

A door that closed between the players must not end the game: an event that has been asked for without a break for two minutes starts with whoever is there, and the rules of [rules.md](rules.md#3-events) bring the other along.

## How it works

The second half is a second process of the same game (`src/features/coop/coop_split.cpp`, `src/engine/app/partner_process.cpp`), started with `--split-partner`, which carries the port, the room's code, the display's rectangle and the first game's window. Player 1's game hosts a room whose port answers on `127.0.0.1` only and which no list names; the second game joins it at once, says *Ready*, and the game starts. From there on it is a session as every other: [architecture.md](architecture.md).

The second game reads the same `config.cfg` and mods, and writes neither `config.cfg` nor `mods_config.cfg`. Its window has no frame and never takes the keyboard, so typing stays with player 1. Both games lower their texture cache to a third of `texture_cache_mb` and scale textures down to `split_texture_size` (2048 pixels on the longest side, 0 = no limit), because they share one graphics card: a mod's 4096x4096 picture takes 85 MB of video memory, a quarter of that at 2048. Neither compares the other's data and mods, which are the same folders.

The pure rules (the halves, the pads, the sound, the command line's text) are in `src/engine/coop/split_screen.h` and tested in `tests/coop/split_screen_test.cpp`.

Split screen needs a system where a game may start a second process: Windows, Linux and macOS, not Android.
