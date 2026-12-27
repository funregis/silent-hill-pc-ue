Silent Hill PC: Ultimate Edition for a PlayStation 5 that runs homebrew
Version @VERSION@
=======================================================================

The fpkg is made on your own Windows computer, because it has to hold the data of your own disc. Nothing from the game
is in this download. The finished .pkg holds it: keep it for your own console and do not share it.

WARNING: you use this game on your PS5 entirely at your own risk. Running homebrew can damage your console, make it
unusable, lose its data or get it banned from online services. You alone are responsible for what happens to it: the
authors of this project accept no liability, and there is no warranty of any kind.

You need
   - a PS5 whose jailbreak installs fake packages. The game has been started on firmware 13.60 only.
   - the Windows version of this game, started once with your disc image imported, so that its folder has a gamedata
     folder with version.cfg in it.
   - free space: about four times the size of the PC game's gamedata and mods folders.

1. Make the fpkg
   - Unzip this download into a short path, for example C:\ps5.
   - Drag the PC game's folder (the one that holds gamedata) onto make-fpkg.bat. The folder is only read. Your mods
     come along with their order; config.cfg does not.
   - The .pkg appears in the fpkg folder.
   - Windows may warn about an unknown program: it is not signed. It is ultrapkg-tool of the free project
     https://github.com/knutwurst/ps5-ultrapack (version 16e1ffb), built from its source without a change.

2. Prepare the console
   - Jailbreak it as usual. On firmware 13.60, then load kstuff-ng 1.04 or newer
     (https://github.com/EchoStretch/kstuff-ng/releases) and wait for "FPKG patch installed successfully".

3. Install and play
   - Install the .pkg with the package installer you already use, then start "Silent Hill PC UE".
   - To update, install the new .pkg over the old one. Removing the title from the console also removes its saves and
     settings.
   - The touch pad's click opens the inventory, OPTIONS pauses the game.

If it does not work
   - Refused at the installation: note the error code.
   - Black screen, or the game closes: read the kernel log (klogsrv, port 3232) while it starts. The game's lines begin
     with [SilentHillPC].
   - make-fpkg.bat fails: read fpkg-log.txt beside it.
   - The PPSA91999 folder, once make-fpkg.bat has filled it, can also be copied to /data/homebrew/ and mounted with
     ShadowMountPlus instead of installing the .pkg.
   - A mod is not active: switch it on in Options > Mods, then close the game and start it again.

Not in the PS5 version: online play, split screen, ray tracing, HDR and mp4 movies of mods. The options the console
cannot change are dimmed.

Source code and licenses: https://github.com/funregis/silent-hill-pc-ue, and the licenses folder in PPSA91999.
Not affiliated with Konami or Sony Interactive Entertainment.
