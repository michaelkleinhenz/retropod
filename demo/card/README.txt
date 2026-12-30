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
    type: GBA
    rom: roms/mygame.gba

  Put a text in quotes if it contains a colon:  title: "Game: The Sequel"
  Games have to be unpacked, not in a zip file.

Buttons
  In the list   A play, X details, L and R jump, Menu settings
  In a game     Menu opens save states, scaling, volume and quit

Folders
  saves         saved games (.sav) and save states (.state1 to .state5)
  cores         optional: more emulators, see systems.yaml in the project
  .retropod     settings, picture cache and log.txt for troubleshooting
