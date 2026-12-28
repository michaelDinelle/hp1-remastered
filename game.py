"""What is particular to this game. Everything else in tools/, src/ and remaster.py is the same as in hp2-remastered."""

NAME = "Philosopher's Stone"
TITLE = "Harry Potter and the Philosopher's Stone"
YEAR = '2001'
FILE = 'philosopher'  # part of the name of a disc image
KEY = 'stone'  # the program, the bundle identifier
# The engine's libraries, and where each one goes. Those with a free address of their own keep it.
LIBRARIES = {
    'Core': 0x10100000,
    'Engine': 0x10300000,
    'Fire': 0x10A00000,
    'Render': 0x10B00000,
    'D3DDrv': 0x10C00000,
    'Galaxy': 0x10C80000,
    'Editor': 0x10E00000,
    'Window': 0x11000000,
    'WinDrv': 0x11100000,
}
FIRE_LOOPS = 0x15780  # Fire's inner loops lie among its data from here on, because they rewrite themselves while they run
KNOWN = '95f74ecf6fb281729189340c77b7dcd7f800b79c28031906935c369d77ccabf8'  # the checksum of those libraries in the edition that is understood
ICON = None
SKIN = True  # our menus are made of its parchment: tools/skin.py
STORY = '''/Lev_Tut1 /Lev_Tut1b /Lev_Tut2 /Lev_Tut3 /Lev_Tut3b /Lev2_HogFront /Lev2_Inc_A /Lev2_Inc_B /Lev2_HogFront_2 /Lev2_RemChase
/Lev2_HogFront_3 /Lev2_Fire2 /Lev2_fire1 /Lev2_Quid1 /Lev3_Intro /Lev3_Lumos /Lev3_PreDungeon /Lev3_Dungeon /Lev3_DungeonB /Lev3_PreTroll
/Lev3_Troll /Lev3_Quid2 /Lev4_Sneak /Lev4_Sneak2 /Lev5_fluffy /Lev5_Snare /Lev5_FlyKeys /Lev5_Chess /Lev5_Final /Quid_HuffleA'''  # tests/story.py
