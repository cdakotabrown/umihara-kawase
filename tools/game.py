"""Where the tools find the game: the ROM and the map of its code and data (made from cfg/code_map.txt)."""
import os

ROOT = DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = "umihara"
ROM = os.path.join("baserom", "umihara.sfc")                     # relative to DIR
CDL = os.path.join("build", "umihara.cdl")
