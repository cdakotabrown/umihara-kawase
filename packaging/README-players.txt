UMIHARA KAWASE ON THE PC
========================

This is the program only. The game itself, its pictures, music and fields, comes
from your own Umihara Kawase ROM (Super Famicom, Japan, 1994), which is not included.


STARTING
--------
Windows   Unpack the whole ZIP into a folder of your own, for instance on the
          desktop, not into "Program Files". Start umihara.exe. Windows may say
          that it does not know the publisher: More info, Run anyway.
          Windows 10 (version 1903) or later, 64 bits.
Linux     tar xf umihara-linux.tar.gz, then start umihara/umihara
          64-bit PC (x86-64) with glibc 2.34 or later: Ubuntu 22.04, Debian 12,
          Fedora 35 and newer. Nothing else has to be installed.

At the first start, drop your ROM file (.sfc or .smc, unpacked) on the window, or
press Enter to choose it. The program writes what it needs from it into the folder
"assets" and does not need the ROM again. To play on another computer, copy that
folder along with the program.


PLAYING
-------
Reach the door of each field. Throw the line in the direction you hold; the hook
sticks in walls and creatures. While you hang, up lets the line out, down pulls it
in. A hooked creature gets dizzy; reel it in and it goes into the rucksack.
To work the line while you also hold left or right: menu (Esc), Game, Reel while
steering.

                          Keys                 Controller (by position)
  walk, aim               arrows               direction pad, left stick
  jump                    Z, S or W            lower or upper button
  throw the line          X, A or D            left or right button
  pause                   Enter                Start
  keep a recording        right Shift          Select (while paused)
    (while paused)          or Backspace
  look left, right (hold) Q, E                 shoulder buttons

  menu                    Esc                  Guide, or Select + Start held
  help                    F1
  quick save, quick load  F5, F7
  rewind (hold)           R                    left trigger
  fast forward (hold)     Tab                  right trigger
  retry this field        F2                   press the right stick
  freeze, one frame       P, N
  screenshot              F12
  fullscreen              F11 or Alt+Enter
  reset (asks first)      F9

The program saves at each new field and when you close it, and offers to go on there.
Prefer it as on the console, without a wide view, retry or rewind? Menu, Game,
Play style: Original.

Build your own stages: menu, Extras, Stage editor. Drag blocks, ladders and creatures
into the stage, drop Umihara where you like, and she plays from there. Esc brings you
back.

Change the game: "assets" holds its pictures, sounds and stages as ordinary files.
Copy one into a folder of your own in "mods", under the same name, and change the
copy, for instance mods/Red girl/graphics/girl.png. Menu, Extras, Mods turns mods
on and off.

Everything can be changed in the menu: keys, buttons, a wider picture, scaling, sound
and more. A second controller does the same as the first, for taking turns.


YOUR FILES
----------
They are next to the program, or in your user folder if the program's folder cannot
be written to (menu, Extras, "Open the folder with your files").

  assets/         what was taken from your ROM. Please do not pass it on: it
                  belongs to the game's makers, just like the ROM
  mods/           your changes and your own stages
  umihara.srm     the cartridge's battery memory: your recordings
                  (.bak: the copy from the last start)
  umihara.ini     settings
  states/  screenshots/


IF SOMETHING IS WRONG
---------------------
  Crackling sound             menu, Sound, Sound delay: Safe
  Buttons feel late           menu, Video, Wait for the display: off
  Controller not recognised   put a gamecontrollerdb.txt next to the program
  Nothing can be saved        move the program to a folder of your own


LICENCES
--------
The folder "licences" holds the licences of the parts written by others. Umihara
Kawase belongs to its makers; this program is not connected with them.
