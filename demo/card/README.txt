RetroPod games card
===================

Add a game
  1. Copy the game file into "roms" and its pictures into "art".
  2. Copy an entry in games.yaml and change it. Only "type" and "rom" are
     required; everything else makes the list nicer.

  - title: My Game
    publisher: Someone
    year: 2003
    description: What it is about.
    logo: art/mygame-logo.png          wide picture with the name, best with a
                                       transparent background
    box: art/mygame-box.jpg            front of the box
    screenshot: art/mygame-screen.png
    type: GBA                          GBA, GB, GBC, NES, SNES, GENESIS, SMS,
                                       GG, TG16, NEOGEO or PICO8
    rom: roms/mygame.gba

  Or let the script "addgame.py" from the project do it: it looks the game up
  on ScreenScraper and adds pictures, text and the entry.

  Put a text in quotes if it contains a colon:  title: "Game: The Sequel"
  Games have to be unpacked, not in a zip file. Neo Geo games are the exception:
  their zip files stay as they are.

  Neo Geo games also need the BIOS: put neogeo.zip into "bios". A game gets
  unpacked when you start it for the first time. The large ones take a while.
  PICO-8 carts work as .p8.png or .p8. A .p8.png needs no box picture: it is one.
  If a SNES game stutters, try the type SNES-LIGHT.

Over USB
  Connect the device to a computer while it shows your games, and press A. This
  drive appears on the computer. Eject it there when you are done.
  To update RetroPod, copy retropod-update.zip onto this drive.

Buttons
  A is the lower, B the right, X the left and Y the upper button. RetroPod asks
  for them once. "Set up buttons" in the settings asks again.

  On the shelf  Left and Right browse, A plays, X shows the details,
                Y marks a favorite with a star, Up shows all games or only
                the favorites, L and R jump, Select picks a surprise,
                Menu has the settings
  In details    Up and Down scroll, L and R turn the box, B goes back
  In a game     Menu opens save states, scaling, volume, speed and quit. What
                you change there belongs to this game alone. You can also
                just switch off: the next start offers to continue

  Inside games the letters are always the game's own:
  GBA           A and B are A and B; X and Y press them rapidly
  Genesis       A and B are A and B; Y or R is C
  TG16          A is I, B is II, Start is Run
  SNES          A, B, X, Y, L and R are the same
  NES, Game Boy A and B are A and B
  SMS, GG       A is 1, B is 2
  Neo Geo       A, B, X, Y are A, B, C, D. Select inserts a coin
  PICO-8        A or Y is O, B or X is X. Start opens the cart's own menu

Folders
  saves         saved games (.sav) and save states (.state1 to .state5),
                named after the game file: mygame.gba.sav
                PICO-8 carts keep their records in saves/pico-8
  bios          neogeo.zip, for Neo Geo games
  cache         unpacked Neo Geo games. May be deleted at any time
  cores         optional: more emulators, see systems.yaml in the project
  .retropod     settings, also those of single games (folder "games"),
                favorites, picture cache and log.txt for troubleshooting
