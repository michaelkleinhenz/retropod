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
    type: GBA                          GBA, GENESIS or TG16
    rom: roms/mygame.gba

  Or let the script "addgame.py" from the project do it: it looks the game up
  on ScreenScraper and adds pictures, text and the entry.

  Put a text in quotes if it contains a colon:  title: "Game: The Sequel"
  Games have to be unpacked, not in a zip file.

Buttons
  A is the lower, B the right, X the left and Y the upper button. RetroPod asks
  for them once. "Set up buttons" in the settings asks again.

  On the shelf  Left and Right browse, A plays, X shows the details,
                Y marks a favorite with a star, Up shows all games or only
                the favorites, L and R jump, Select picks a surprise,
                Menu has the settings
  In details    Up and Down scroll, L and R turn the box, B goes back
  In a game     Menu opens save states, scaling, volume and quit. You can also
                just switch off: the next start offers to continue

  Inside games the letters are always the game's own:
  GBA           A and B are A and B; X and Y press them rapidly
  Genesis       A and B are A and B; Y or R is C
  TG16          A is I, B is II, Start is Run

Folders
  saves         saved games (.sav) and save states (.state1 to .state5),
                named after the game file: mygame.gba.sav
  cores         optional: more emulators, see systems.yaml in the project
  .retropod     settings, favorites, picture cache and log.txt for troubleshooting
