# Silent Hill PC: Ultimate Edition

[![Build Windows](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-windows.yml/badge.svg?branch=detailed-characters)](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-windows.yml)
[![Build Linux](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-linux.yml/badge.svg?branch=detailed-characters)](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-linux.yml)
[![Build macOS](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-macos.yml/badge.svg?branch=detailed-characters)](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-macos.yml)
[![Build Android](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-android.yml/badge.svg?branch=detailed-characters)](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-android.yml)
[![Build PS5](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-ps5.yml/badge.svg?branch=detailed-characters)](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-ps5.yml)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-say_thanks-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/funregis)

**This is a fork** of [Silent Hill PC](https://github.com/keklick1337/silent-hill-pc) by [keklick1337](https://github.com/keklick1337), a from-scratch engine that plays **Silent Hill** (PlayStation, 1999) from **your own disc image**. *[En français](#en-français)*

It is the version of the game I would have liked to have when it came out: the same town, the same fog and the same story, with today's picture, livelier fights, monsters that hunt together and a friend on the other half of the screen. **Some people will love it, others will not**, and that is fine:

- if you want the game as it was, about 1:1, play the [original project](https://github.com/keklick1337/silent-hill-pc): that is its goal, and it does it very well;
- if you like some of the changes only, each of them is an option you can switch off.

The engine, the import of the disc, the tools, the translations and the online co-op are the work of keklick1337 and the contributors of the original project. Without them there would be nothing here to add to.

There is also a [PlayStation 5 build](#on-a-playstation-5) for consoles that run homebrew, **tested on firmware 13.60 only**.

If this version gave you a good evening, you can say thanks on **[ko-fi.com/funregis](https://ko-fi.com/funregis)**. It is a tip and nothing else: the game is free, complete, and nothing is sold or kept back.

[![Support me on Ko-fi](https://img.shields.io/badge/Ko--fi-ko--fi.com%2Ffunregis-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/funregis)

## What this fork adds

Everything below is on by default unless it says otherwise. What changes the rules of the game is marked `GAMEPLAY CHANGE` in `config.cfg`.

### Playing

| Addition | What it does | Switch in `config.cfg` |
| --- | --- | --- |
| **Side hop** | LB or RB pressed twice makes Harry hop to that side and lets a blow pass. | `dodge` |
| **Blows you can feel** | A hit that lands holds the picture for an instant, shakes it and pushes the monster back, more for a hammer than for a knife. | `hit_feel` |
| **Quick keys** | Turn round, heal and take the next weapon without opening the inventory. | their keys |
| **Weapon wheel** | Hold a key: time slows down, and weapons and healing items are picked with the mouse or the stick. | `weapon_wheel` |
| **Stealth** | Flashlight off, radio off and walking, Harry is noticed from much nearer. | `stealth` |
| **Guns that reach** | Harry's guns strike, and his aim finds a target, three times as far. | `gun_reach` |
| **Shots that go home** | A shot at the enemy the aim is locked on goes straight to it, in fog and past thin trees. | `sure_aim` |
| **Blows that land** | A swing that misses strikes the monster pressed against Harry. | `melee_assist` |
| **Easier to pick up and open** | The action button reaches a little farther and wider. | `easy_interact` |
| **More in the pockets** | Harry carries up to 999 of each health item and ammunition, instead of 100 and 200. | `large_stacks` |
| **Detailed items** | The items of the inventory in fine models, lit as they turn, when a mod brings them. | `detailed_items` |
| **A taller Harry** | Harry stands 1.85 m instead of 1.68 m beside doors and furniture; staged cutscenes keep his size. | `harry_size` |
| **Monsters that hunt as a pack** | One that sees or hears Harry remembers where he is for a while and brings the others nearby with it. | `smart_enemies` |
| **Two players on one screen** | *Multiplayer > Split Screen*, side by side or one above the other. Both play Harry, the second in other clothes; scenes and ways out wait for both. [How it works](docs/coop/split-screen.md). | `split_screen` |
| **Helping a partner up** | In a shared game, hold the action button beside a fallen partner to bring them back on the spot. | |

In a multiplayer game the weapon wheel and the blows never slow the clock down, so the players stay together.

### PlayStation 5 controller

- **The controller's speaker**: the pocket radio's static, Harry's breath, the crying and meowing in the distance, the telephone, his shots, the siren of the nightmare, the chime of an item taken and his heartbeat when he is hurt come out of the DualSense in your hands (`pad_speaker`).
- **Haptics**: steps, blows, shots, doors and machines are felt as waves of their own, on the side they come from, instead of two motors turning (`pad_haptics`).
- **The light bar**: it shows Harry's health, from green through yellow and orange to red (`pad_light`).

It works over USB and Bluetooth, all three are in *Options > Controls*, and mods choose the sounds (`gamedata/config/pad_audio.json`). See [docs/PLAYING.md](docs/PLAYING.md#playstation-5-controller).

### Picture

- **Ray tracing**: a new denoiser that follows moving objects, steadier light from the lamps of the map, relief on surfaces and damp ground.
- **NVIDIA DLSS and DLAA, AMD FSR**, chosen in the quick setup, which downloads their files from NVIDIA and AMD (Windows, Vulkan). See [docs/PLAYING.md](docs/PLAYING.md#nvidia-dlss-and-amd-fsr).
- **Sharp text**: messages, memos and menus are written with smooth letters at the screen's resolution, each in the place of the original's, instead of letters of 12 by 16 pixels (`sharp_text`).
- **Ground relief**: the floors get real depth from their pictures.
- **Large replacement textures and detailed character models** of mods stay sharp and calm in the distance.

### Smoothness

- Pictures, models and characters load in the background, and the rest of the map is prepared ahead, to avoid stutters.
- Large replacement textures are packed for the graphics card and take about a quarter of the video memory.
- A texture cache that survives a change of map, work spread over more processor cores, and a priority setting for a busy PC.
- Mods no longer slow down the start of the game or the multiplayer menu.

### For people who make mods

Lua can now set the reach of the fog, the light of the world, the power of the flashlight and the health of monsters, preload a character model, and take over the use of an item; a paper map holds up to 1024 strokes. See the [Lua API reference](docs/modding/lua-api.md).

### Removed

The AI texture upscaler of the original project. Texture packs made beforehand work as mods.

## The mod this version was made for

The fork grew together with the mod I play it with, **Silent Hill Ultimate Mod**, and most of the work on loading, video memory and detailed models was done to run it smoothly. It used to be several mods and is now a single one. **It cannot be downloaded**: much of it is made from the pictures and models of the game, which belong to Konami, so it stays for my personal use. It is not in this repository nor in the builds, and the game does not need it.

What is in it:

- **Open houses**: the closed doors of the town open. 97 houses and 116 shops, bars, offices and motel rooms of Old Silent Hill, Central Silent Hill and the resort area can be entered, each furnished after its front, without a loading screen.
    - Inside: monsters, harmless shades, ammunition and first aid, a voice weeping or screaming somewhere, notes to read, safes to open, telephones that ring.
    - A flashlight that weakens and batteries to find (one lasts 30 minutes), a fog that closes in and lifts, buildings that turn into the other side for a minute.
    - A story of its own, the trail of the missing Garland family over seven places, with its own ending.
    - The paper map marks the places already searched, and a *Survival* choice of the new game makes supplies rarer and monsters tougher.
- **Textures**: more than a thousand pictures of the scenery redone in high definition, up to 2048 x 2048, with the blood and the pictures Harry looks at up close.
- **Characters**: the characters and the monsters with rounder models and repainted in high definition.
- **Streets and school**: real trees in 3D, awnings and the doors of the school redone.

What it asked of the engine: decoding pictures in the background, packed textures and mip chains, models drawn by several threads, up to 1024 strokes on the paper map, and the new Lua functions for the fog, the light, the flashlight and the health of monsters.

## Screenshots

This version with its mod, Vulkan renderer with ray tracing, 1920x1080. The views were framed with the free camera, in the clearest of its changing fogs, with volumetric fog off and the textures at half their size.

<table>
  <tr>
    <td width="50%"><img src="docs/images/mods-cafe.jpg" alt="Shop front under torn red awnings behind a street tree"><br>A street of the old town: the 3D trees, the rebuilt awnings and the new textures on the shop fronts.</td>
    <td width="50%"><img src="docs/images/mods-street.jpg" alt="Street corner with trees and a boarded building in the fog"><br>The same corner from further away: every tree has a real trunk and crown, and the fog still closes the street.</td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/mods-trees.jpg" alt="Street trees along a pavement in the fog"><br>Trees along the pavement: bark, leaves and grass at the foot, in place of the flat pictures of 1999.</td>
    <td width="50%"><img src="docs/images/mods-kitchen.jpg" alt="Kitchen of an added house"><br>The kitchen of one of the 97 houses that can now be entered.</td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/images/mods-diner.jpg" alt="Bar with tables and a counter in an added building"><br>A bar, one of the 116 shops and public places added behind doors that used to stay shut.</td>
    <td width="50%"><img src="docs/images/mods-shop.jpg" alt="Grocery shelves in an added shop"><br>A grocery with its shelves, where supplies, notes and monsters may wait.</td>
  </tr>
</table>

## What it keeps from the original project

- **No game files included.** The first start reads your disc image and converts its models, textures, sound, video and font into `gamedata/` beside the game. Only the English game text is in the repository ([COPYRIGHT.md](COPYRIGHT.md), section 3). Without a disc image there is nothing to play.
- **Not an emulator, not a decompilation build.** The game's behaviour is written anew, with the community decompilation [silent-hill-decomp](https://github.com/shdecompilations/silent-hill-decomp) read as a description.
- **Instant loading**, 60 fps, widescreen, any resolution, windowed or borderless fullscreen, with renderers for OpenGL 3.3, Vulkan and SDL3 GPU and presets from `original` (the console's look) to `ultra_rtx`.
- **Keyboard, mouse, controllers and touch**, all rebindable.
- **Mods** made of data and sandboxed Lua, plus built-in modding tools (F2).
- **Online co-op**, and **14 languages**: Arabic, Chinese (Simplified and Traditional), English, French, German, Italian, Japanese, Korean, Polish, Portuguese, Russian, Spanish, Turkish.

Status: in development. I play and test this fork on Windows; the other systems are compiled but hardly tried. A bug of this version goes to [its own issues](https://github.com/funregis/silent-hill-pc-ue/issues), not to the original project.

## What you need

- A disc image of **Silent Hill, NTSC USA, version 1.1 (`SLUS-007.07`)** made from your own disc: `.bin` + `.cue`, a `.bin` alone or a raw `.iso`, always with full 2352-byte sectors, or a `.zip` of them. An ordinary 2048-byte `.iso` does not work: it has lost the audio and video. PAL and Japanese discs are untested.
- Windows 10/11 (64-bit), Linux with glibc 2.39 or newer, macOS 13.3 or newer, or Android with Vulkan. The [PlayStation 5 build](#on-a-playstation-5) needs a console that runs homebrew and is tested on firmware 13.60 only.
- A GPU with OpenGL 3.3, or Vulkan for the newer graphics. Without a GPU the game still runs, slowly, on the CPU.
- About 2 GB of free disk space.

## Download and play

1. Get the latest build from the [Windows builds page](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-windows.yml?query=branch%3Adetailed-characters): open the newest run with a green mark and take `SilentHillPC-windows-x86_64` under *Artifacts* (GitHub asks you to sign in). [Linux](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-linux.yml?query=branch%3Adetailed-characters), [macOS](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-macos.yml?query=branch%3Adetailed-characters) and [Android](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-android.yml?query=branch%3Adetailed-characters) are built the same way, and there is a version for a [PlayStation 5 that runs homebrew](#on-a-playstation-5).
2. Unpack it anywhere you can write to, and put your disc image beside the executable (or in a `data/` folder next to it).
3. Start `SilentHillPC-ue`. The first start asks for language and graphics, then imports the disc once (from half a minute to a few minutes).

**Updating:** unpack the new build over the old folder. Settings, saves, mods and the imported data stay. The game no longer looks for updates by itself: its notice announced the releases of the original project, which do not contain what this fork adds. A `config.cfg` from before this change keeps `check_updates = 1`; set it to 0 there, or switch it off in *Options > Interface > Check for Updates*.

macOS, Android, command-line options, the Linux menu entry and more: **[docs/PLAYING.md](docs/PLAYING.md)**.

### On a PlayStation 5

For a console that already runs homebrew and installs fake packages. **It is tested on firmware 13.60 only**; it may not work on another one. Nothing here unlocks a console.

> [!WARNING]
> **You use this game on your PS5 entirely at your own risk.** Running homebrew can damage your console, make it unusable, lose its data or get it banned from online services. You alone are responsible for what happens to it: the authors of this project accept no liability, and there is no warranty of any kind.

1. On a Windows computer, play this version once so that your disc is imported.
2. Take `SilentHillPC-ps5` from the newest green run of [Build PS5](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-ps5.yml?query=branch%3Adetailed-characters), under *Artifacts*, and unzip it into a short path.
3. Drag the PC game's folder onto `make-fpkg.bat`. It adds your imported data and your mods, and writes the `.pkg` into the `fpkg` folder.
4. On a jailbroken 13.60 console, load [kstuff-ng](https://github.com/EchoStretch/kstuff-ng/releases) 1.04 or newer, install the `.pkg` and start *Silent Hill PC UE*.

The `.pkg` holds the data of your disc: keep it for your own console. The [full instructions](tools/ps5/title/kit/README.txt) are also in the download, with what to look at when something fails. Online play, split screen, ray tracing and HDR are not in this version.

## Controls

Everything can be rebound in *Options > Controls*. The controller uses the PlayStation layout. On a controller, hold the left stick pressed in (L3) for a second for the weapon wheel and press the right stick in (R3) to change the camera; LB or RB pressed twice hops to that side. Controller and touch controls: [docs/PLAYING.md](docs/PLAYING.md).

| Action | Keyboard and mouse |
| --- | --- |
| Move / turn | arrow keys or W A S D |
| Run (hold) | Shift |
| Interact, confirm | Space, Enter |
| Ready weapon (hold) / attack | Right mouse button or Z / left mouse button or Left Ctrl |
| **Turn round** | C |
| **Heal** / **next weapon** | H / X |
| **Weapon wheel** (hold) | G |
| Flashlight / reload | F / R |
| Inventory / map | Tab or I / M |
| Pause, back | Pause / Esc |
| Console / modding tools | `` ` `` / F2 |

## Settings

Most settings are in the in-game *Options*. All of them, with explanations, are in `config.cfg` beside the executable (defaults: [assets/config.cfg](assets/config.cfg)). Renderers, differences from the original and troubleshooting: [docs/PLAYING.md](docs/PLAYING.md).

**Something went wrong?** Set `log_file = 1` in `config.cfg`, reproduce the problem and attach the newest file of `logs/` to an [issue](https://github.com/funregis/silent-hill-pc-ue/issues).

## Mods

Import a mod in *Options > Mods > Import mods* (a folder or a `.zip`), switch it on and let the game restart. Mods made for the original project work here too.

- Modding guide: [docs/modding/](docs/modding/README.md), with the [Lua API reference](docs/modding/lua-api.md) and the [modding tools](docs/modding/tools.md).
- Example mods: [examples/mods/](examples/mods/README.md).

## Building and contributing

On Linux:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
cd build && ./SilentHillPC-ue --image "/path/to/Silent Hill (v1.1).cue"
```

Dependencies, Windows, macOS and Android builds: [docs/BUILDING.md](docs/BUILDING.md). Running the checks: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md). Code, testing, translations and mods are welcome: start with **[CONTRIBUTING.md](CONTRIBUTING.md)**. [docs/README.md](docs/README.md) lists every document.

## En français

**Ceci est un fork** de [Silent Hill PC](https://github.com/keklick1337/silent-hill-pc) de keklick1337, un moteur réécrit de zéro qui fait tourner Silent Hill (PlayStation, 1999) à partir de **votre propre image disque**.

C'est la version du jeu que j'aurais aimé avoir quand il est sorti : la même ville, le même brouillard et la même histoire, avec une image d'aujourd'hui, des combats plus vivants, des monstres qui chassent ensemble et un ami sur l'autre moitié de l'écran. **Ça va plaire à certains, à d'autres non**, et c'est très bien ainsi. Pour retrouver le jeu tel qu'il était, prenez le [projet d'origine](https://github.com/keklick1337/silent-hill-pc). Et si seuls certains changements vous plaisent, chacun se désactive dans les options.

**Ce que ce fork ajoute :**

- **Jeu** : petit saut de côté (deux appuis sur LB ou RB), coups qui portent, demi-tour (C), soin (H) et changement d'arme (X) rapides, roue des armes qui ralentit le temps (G ou L3 maintenu), discrétion quand la lampe et la radio sont éteintes et que l'on marche, monstres qui chassent en meute.
- **À deux** : écran partagé horizontal ou vertical, le deuxième joueur dans d'autres vêtements, les scènes et les sorties qui attendent les deux joueurs, et un partenaire tombé que l'on relève sur place.
- **Image** : ray tracing plus stable, relief des surfaces, sol humide, relief du sol, DLSS, DLAA et FSR.
- **Fluidité** : chargements en arrière-plan, textures compressées dans la mémoire vidéo, cache de textures, meilleur partage entre les cœurs du processeur.
- **Mods** : brouillard, lumière du monde, puissance de la lampe et santé des monstres réglables en Lua.
- **PlayStation 5** : une version pour les consoles qui lancent des homebrews, **testée sur le firmware 13.60 uniquement**, à prendre dans [Build PS5](https://github.com/funregis/silent-hill-pc-ue/actions/workflows/build-ps5.yml?query=branch%3Adetailed-characters). Son mode d'emploi en français est le fichier `LISEZMOI.txt` du téléchargement. **Attention : vous êtes entièrement responsable de l'utilisation de ce jeu sur votre PS5. Cela peut abîmer la console, la rendre inutilisable, effacer ses données ou la faire bannir des services en ligne.** Les auteurs du projet déclinent toute responsabilité et ne donnent aucune garantie.

**Le mod pour lequel cette version a été optimisée** s'appelle **Silent Hill Ultimate Mod**. C'étaient plusieurs mods, il n'y en a plus qu'un. **Il n'est pas à télécharger** : une grande partie est tirée des images et des modèles du jeu, qui appartiennent à Konami, et il reste à mon usage personnel. Il n'est ni dans ce dépôt ni dans les versions à télécharger, et le jeu s'en passe très bien. Il contient :

- **Maisons ouvertes** : les portes fermées de la ville s'ouvrent. 97 maisons et 116 magasins, bars, bureaux et chambres de motel à visiter sans écran de chargement, avec leurs monstres, leurs munitions, des pleurs et des cris, des notes, des coffres et des téléphones qui sonnent. La lampe faiblit et il faut trouver des piles (30 minutes chacune), le brouillard change, certains bâtiments basculent de l'autre côté pendant une minute. Il y a aussi l'histoire de la famille Garland, disparue, avec sa propre fin, une carte qui marque les lieux fouillés et un mode *Survival*.
- **Textures** : plus de mille images des décors refaites en haute définition, jusqu'à 2048 x 2048, avec le sang et les images que Harry regarde de près.
- **Personnages** : les personnages et les monstres avec des modèles plus fins, repeints en haute définition.
- **Rues et école** : de vrais arbres en 3D, des auvents et les portes de l'école refaits.

Le moteur, l'import du disque, les outils, les traductions et le jeu en ligne sont l'œuvre de keklick1337 et des contributeurs du projet d'origine : merci à eux.

Si cette version vous a fait passer un bon moment, vous pouvez me remercier sur **[ko-fi.com/funregis](https://ko-fi.com/funregis)**. C'est un pourboire, rien d'autre : le jeu est gratuit et complet, et rien n'est vendu.

[![Me soutenir sur Ko-fi](https://img.shields.io/badge/Ko--fi-ko--fi.com%2Ffunregis-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white)](https://ko-fi.com/funregis)

## License and credits

Free software under the **GNU General Public License, version 3 or later** ([LICENSE](LICENSE)), like the project it comes from. [COPYRIGHT.md](COPYRIGHT.md) says which part is whose and under which terms.

Thanks to [keklick1337](https://github.com/keklick1337), the author of Silent Hill PC, and, with the original project, to [boygo2239](https://github.com/boygo2239) for the Traditional Chinese translation, [fmil95](https://github.com/fmil95) for testing the game a lot and helping to find bugs, the contributors of [silent-hill-decomp](https://github.com/shdecompilations/silent-hill-decomp), and the authors of the libraries, fonts and data the engine uses (listed in [COPYRIGHT.md](COPYRIGHT.md), section 2).

## Legal

An unofficial, non-commercial fan project, not affiliated with, endorsed or sponsored by Konami. Silent Hill is a trademark of Konami Digital Entertainment. The project distributes no part of the game other than its English text: to play, you need your own copy of the game.
