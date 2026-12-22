# Multiplayer

Silent Hill PC can be played by several players together: four by default, up to 16 (the host sets the room's number in *Create*; `max_players` in `gamedata/config/coop.json` is the most a room may allow, and more than four is untested by the story and warned about). One player hosts: his game is the authority over the story, the flags and the save. Every player simulates his own character and the world locally and is corrected smoothly towards the host; nothing waits for the network.

| Document | What it covers |
| --- | --- |
| [architecture.md](architecture.md) | how the engine, the network layer and the servers fit together; what runs where; what is synchronised and how |
| [protocol.md](protocol.md) | the game protocol (messages, handshake, channels), the master server's API (rooms, the room browser, relays) and the invitation codes and room passwords |
| [rules.md](rules.md) | `gamedata/config/coop.json` and `maps/<map>/coop.json`: characters, starting kit, item roles, events, revival |
| [api.md](api.md) | `sh.coop.*` for menus and scripts, the console commands, the config keys |
| [split-screen.md](split-screen.md) | two players on one display: the halves, the controls, what waits for both, how the second game runs |
| [security.md](security.md) | the invitation code and room key, what 8 symbols protect against, room passwords, what the master and the relays can and cannot see, the checks of a host's mods, rate limits, what is not protected |
| [deployment.md](deployment.md) | running the master server: Docker or systemd, its settings, the nginx site and Cloudflare |
| [relay.md](relay.md) | relays: the static `shpc-relay` binary, or coturn and the agent (Docker or systemd); naming by GeoIP, approval, revocation, what players see |

## Playing

The title's *MULTIPLAYER* (between *START* and *OPTION*; Options > Interface > Show Multiplayer hides it) opens the room browser, `gamedata/menus/multiplayer.lua`. Back (Esc, the phone's Back key, the pad's Circle or the Back row) leaves every page of it.

1. **The browser** is a dense table of rooms on one screen, like a server browser's: a padlock for a password, players / most, the room's name, the map (or *Waiting* / *In game*), a green check when the room plays with mods, the game's version (other versions are greyed and cannot be joined) and the ping (the round trip to the room's relay). A click or a tap on a column's caption sorts by it (again: the other way round; Left / Right on the caption row with keys or a pad). The tabs *Internet* (the master server's public rooms) and *LAN* (hosts on the local network, found by their broadcast) sit at the top (the shoulder buttons, Q / E, a click or a tap), *Filter* keeps the rooms whose name has what is typed, and the buttons *Create*, *Connect*, *Refresh*, *Settings* and *Back* the bottom. When the master server cannot be reached the table says so in red ("Could not connect to the master server: ... Press Refresh to try again."); the LAN tab works without it. Choosing a room opens a dialog over the browser with its details: state, map, players and their characters, story, difficulty, its mods (and whether you have them), version and relay, the password when the room has one, and *Join* / *Cancel*.
2. **Create**: the room's name (up to 32 characters), *Public* (in the list, an optional password) or *Private* (not listed: the lobby shows an invitation code like `ABCD-EFGH` to send to friends; *Invitation code* copies it), the number of players (2–16), the relay (*Automatic* takes the one with the lowest ping the game measured, or pick one; *None* is direct only), the story (when mods add stories), the difficulty, and *Begin from* a new game or a saved one, picked on the game's own load screen. Without a master server a room is private and reached on the local network or by its address.
3. **Connect**: by invitation code (the default: through the master server, which finds the room; the players then connect directly or, behind routers that do not allow it, through a relay, so nobody needs an address), or by address (`192.168.1.5:37017` or `host:port`: straight to the host, no code). A password is asked only when the room has one.
4. **Split Screen**: two players on this display, without a network ([split-screen.md](split-screen.md)).
5. **Settings**: the nickname (empty: your character's name; two players of the same name become *Harry 1*, *Harry 2*), the voice chat and its microphone, the master server's address, relay only and the port.
6. In the lobby every player picks a character (each one once while there are enough of them) and says *Ready*; the host picks the difficulty, the story and whether cheats are allowed, then *Start the game*. The base story starts in the cafe, a room made from a save in that save's world.

The master server a build uses by default is the project's own, `https://shpcmasterserver.trustcrypt.com`, set in one place: the CMake option `SH_COOP_MASTER_URL` (empty: the project's; another URL; `off`: none). `coop_master_url` in `config.cfg` (Multiplayer > Settings > Master Server) overrides it: empty means the build's default, `off` means none.

All platforms play together (Windows, Linux, macOS, Android) as long as the game versions, the base data and the mods are the same.

## What a session changes

- No pause: the pause button opens the session's menu over the running game. The inventory, map and option screens and the messages do not stop the world either: monsters still attack, and a player who dies with a screen open has it closed.
- Players collide with each other.
- A door to another map and the places `coop.json` marks need every living player near ("Wait for your partner"); cutscenes gather everyone; dialogue choices are the host's.
- Weapons are per player, consumables are taken once (the one who picks them up has them) and can be handed over with the console's `coop_give` (or `sh.coop.give`), story items too.
- A dead player is out until a living partner revives him at a save point; he stands up where his reviver stands, and the two pass through each other as ghosts until they step apart. He loses his consumables and keeps his weapons; his story items go to the nearest living player in the room, else the host. The game is over only when every player is dead.
- Only the host saves.
- Console cheats and debug tools are off unless the host allows them in the lobby.

Single player is unchanged: nothing of the multiplayer code runs until a session is opened.
