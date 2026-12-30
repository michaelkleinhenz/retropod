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
  In the list   A play, X details, L and R jump, Menu settings
  In a game     Menu opens save states, scaling, volume and quit
  Genesis       Y, B, A are A, B, C
  TG16          A and B are I and II, Start is Run

Folders
  saves         saved games (.sav) and save states (.state1 to .state5),
                named after the game file: mygame.gba.sav
  cores         optional: more emulators, see systems.yaml in the project
  .retropod     settings, picture cache and log.txt for troubleshooting
