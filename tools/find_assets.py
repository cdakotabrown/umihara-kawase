#!/usr/bin/env python3
"""Write cfg/assets.txt, the catalogue of everything in the ROM that the C reads as data, and pc/assets_table.h, the same for
the program. Addresses, sizes and names only: no bytes of the ROM.

  tools/find_assets.py [--check]       --check: write nothing, exit 1 if either file is out of date

Fixed tables are listed below by hand, found from the addresses in c/*.c. Everything behind pointers (field headers and
maps, tile sets, sprite sheets, class records, recordings, texts, sound) is followed from its table. That nothing is missing is the
business of tools/check_assets.py. Kinds and parameters: docs/assets.md."""
import hashlib, os, sys

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROM = open(os.path.join(HERE, "baserom/umihara.sfc"), "rb").read()
CATALOGUE, TABLE = os.path.join(HERE, "cfg/assets.txt"), os.path.join(HERE, "pc/assets_table.h")

off = lambda a: (a >> 16 & 0x1F) << 15 | a & 0x7FFF
cpu = lambda o: (o >> 15 | 0x80) << 16 | 0x8000 | o & 0x7FFF
r8 = lambda a: ROM[off(a)]
r16 = lambda a: ROM[off(a)] | ROM[off(a) + 1] << 8
r24 = lambda a: r16(a) | ROM[off(a) + 2] << 16

entries = []


def add(address, size, kind, name, params="", comment=""):
    entries.append((off(address), size, kind, name, params, comment))


def lz_size(address):
    """packed and unpacked size of one of the game's LZ streams"""
    o = start = off(address)
    n = 0
    while True:
        flags = ROM[o]; o += 1
        for bit in range(8):
            code = ROM[o]; o += 1
            if not flags & 0x80 >> bit:
                n += 1
                continue
            length = code >> 4
            if not length:
                length = ROM[o]; o += 1
                if not length:
                    length = ROM[o] | ROM[o + 1] << 8; o += 2
                    if not length:
                        return o - start, n
            n += length + 1


def table(address, size, name, type="u8", cols=None, comment=""):
    add(address, size, "table", name, "type=%s%s" % (type, " cols=%d" % cols if cols else ""), comment)


# ------------------------------------------------------------------ tables, by the file that reads them

def fixed_tables():
    table(0x80845C, 8, "system/boot_signature", comment="copied to $0208")
    table(0x808464, 71, "system/ppu_registers", cols=2, comment="register - $2100, value; ends with a negative register")
    table(0x8084AB, 9, "system/cpu_registers", cols=2, comment="register - $4200, value")
    table(0x82D996, 39, "system/logo_registers", cols=2, comment="the same for the publisher's logo")
    table(0x82C308, 8, "system/sram_signature")
    table(0x8089A9, 32, "sound/effect_priority")
    table(0x8089C9, 32, "sound/effect_number", comment="request -> number for the driver")

    table(0x808C7C, 129, "maths/secant", cols=16, comment="(length / long side - 1) * 256 by short / long * 128")
    table(0x808E05, 257, "maths/arctangent", cols=16, comment="by short / long * 256; 128 = an eighth of a turn")
    table(0x818000, 2048, "maths/sine", "s16", 16, "1024 steps a turn, 512 = 1.0")

    table(0x809487, 32, "player/pose_by_height", "u16", 16)
    table(0x8094A7, 32, "player/pose_by_distance", "u16", 16)
    table(0x8096AA, 40, "player/ledge_step", "s16", 4, "speed on a ledge: up x, y, down x, y")
    table(0x8096D2, 40, "player/ledge_grip", "s16", 4, "where the hands go: right x, y, left x, y")
    table(0x809DEB, 6, "player/knocked_poses")
    table(0x809E60, 128, "player/edge_height", "u16", 8, "by terrain shape")
    for i, (name, type) in enumerate((("body_y", "s16"), ("body_picture", "u16"), ("rod_picture", "u16"), ("hand_x", "s16"),
                                      ("hand_y", "s16"), ("rod_x", "s16"), ("rod_y", "s16"))):
        table(0x809F3F + 154 * i, 154, "player/pose_" + name, type, 11, "by pose / 2")
    table(0x80A451, 6, "player/flutter_pictures", "u16")
    for i, name in enumerate(("left", "right", "ladder")):
        table(0x80A775 + 20 * i, 20, "player/sprites_" + name, "u16", comment="6 sprite attributes, x, y, size bits (c/scene.c)")
    table(0x80ABFA, 8, "player/sprawl_speed_ground")
    table(0x80AC02, 8, "player/sprawl_speed_air")

    table(0x80A9C0, 48, "scenery/door_sequence", "u16", 12, "picture offsets, 8 frames each")
    table(0x80A9F0, 16, "scenery/door_style", "u16", comment="by theme")
    table(0x80B1AB, 32, "scenery/edge_shape_top", comment="terrain above the map, by shape of the first row")
    table(0x80B1CB, 32, "scenery/edge_shape_bottom")
    table(0x80B253, 8, "scenery/look_step", "s16")
    table(0x80E568, 11, "scenery/scroll_backdrop", comment="HDMA: lines, value")
    table(0x80E595, 7, "scenery/window_menu_in_game", comment="HDMA: lines, layers")
    table(0x80E59C, 7, "scenery/window_menu_on_title")
    table(0x80E5A3, 19, "scenery/layers")
    table(0x80E5B6, 21, "scenery/scroll_text")
    add(0x80E45B, 28, "backdrops", "scenery/backdrops", "", "24-bit pointer per theme")
    add(0x80E6E6, 28, "waveinfo", "scenery/waves", "", "24-bit pointer per theme, speed and pictures")

    table(0x80B429, 34, "line/rod_tip_x", "s16")
    table(0x80B44B, 34, "line/rod_tip_y", "s16")
    table(0x80B46D, 128, "line/hook_offset_x", "s16", 16)
    table(0x80B4ED, 128, "line/hook_offset_y", "s16", 16)
    table(0x80B56D, 128, "line/hook_pictures", "u16", 16, "picture and mirroring by angle")
    table(0x80BD8E, 4, "line/x_bits")
    table(0x80BE23, 16, "line/cast_direction", comment="by d-pad, eighths of a turn")
    table(0x80BE33, 32, "line/direction", "s16", 2)
    table(0x80BE53, 32, "line/cast_offset", "s16", 2)
    table(0x80CEFD, 16, "line/slope_end_right", cols=8)
    table(0x80CF84, 16, "line/slope_end_left", cols=8)
    table(0x80D116, 32, "line/edge_top", cols=16)
    table(0x80D136, 32, "line/edge_bottom", cols=16)
    table(0x80D156, 24, "line/corner_offset_x", "s16", 4)
    table(0x80D16E, 24, "line/corner_offset_y", "s16", 4)
    table(0x80D186, 16, "line/corner_kind", cols=8)
    table(0x80D196, 8, "line/sector_order")
    table(0x80D23F, 192, "line/shape_rows", cols=8, comment="solid pixels of each terrain shape, row by row, bit 7 = left")
    table(0x80D37D, 20, "line/shank_neighbours", "s16", 2)
    table(0x80D56C, 16, "line/conveyor_step", "s16", 4)
    table(0x80DC35, 256, "line/hook_circle", "s16", 2, "radius 12, 64 angles")

    table(0x81970B, 32, "terrain/slope", cols=8)
    table(0x819908, 192, "terrain/shape_columns", cols=8, comment="solid pixels of each shape, column by column, bit 0 = top")
    table(0x8199C8, 192, "terrain/shape_rows", cols=8, comment="row by row, bit 7 = left")

    walker = "wiggle_until:u16,begin:u16,fire:u16*3,shot:x16,dx:s16,dy:s16,vx:s16,vy:s16,pause:u16"
    for a, name in ((0x81A1F3, "shark"), (0x81A283, "trout"), (0x81A29E, "eel")):
        add(a, 22, "record", "enemies/attack_" + name, "fields=" + walker)
    table(0x81A639, 32, "enemies/scallop_fly_frames", "u16")
    table(0x81A659, 32, "enemies/scallop_wait_frames", "u16")
    table(0x81A679, 32, "enemies/snail_crawl", "s16", 2)
    table(0x81A699, 32, "enemies/snail_corner", "s16", 2)
    table(0x81A6B9, 16, "enemies/snail_surfaces")
    table(0x81A6C9, 16, "enemies/snail_ahead", "u16")
    for i, name in enumerate(("start_x", "start_y", "step_x", "step_y", "back_x", "back_y")):
        table(0x81A912 + 16 * i, 16, "enemies/snail_probe_" + name, "s16")
    table(0x81A972, 32, "enemies/snail_picture", cols=2)
    table(0x81A992, 16, "enemies/snail_picture_slope", cols=8)
    table(0x81A9A2, 4, "enemies/snail_probe_slope_y", "s16")
    table(0x81ADCF, 14, "enemies/pufferfish_turn", "u16")
    for i, name in enumerate(("floor", "wall_left", "wall_right", "purple")):
        add(0x81B3F1 + 12 * i, 12, "record", "enemies/anemone_" + name, "fields=" + ANEMONE)
    table(0x81B5E4, 12, "enemies/anemone_shoot_frames", "u16")
    table(0x81B7C8, 8, "enemies/catfish_ball_x", "s16", 2)
    table(0x81B87B, 14, "enemies/tadpole_speed", "s16")
    table(0x81B889, 14, "enemies/tadpole_frame_step", "u16")
    table(0x81B989, 12, "enemies/tadpole_spit_times", "u16")
    table(0x81BAB6, 16, "enemies/froglet_frames", "u16")
    table(0x81BD04, 12, "enemies/seahorse_spit_frames", "u16")
    table(0x81BE97, 10, "enemies/small_seahorse_frames", "u16")
    table(0x81BFF6, 32, "enemies/crab_leg_speed", "u16")
    table(0x81C016, 32, "enemies/crab_holes", "s16")
    table(0x81C036, 32, "enemies/crab_hole_widths", "u16")
    table(0x81C414, 64, "enemies/rubble_frames", "u16", 4)
    table(0x81C677, 174, "enemies/school", "u16", 8, "three waves for each kind (addresses, then values), turns, formations")
    table(0x81E2B7, 30, "enemies/butterfly_perches", "s16", 2, "on the girl: x, y; from the fifth row on: bit")
    table(0x81E63B, 64, "enemies/spark_step", "s16", 2)
    table(0x81E67B, 24, "enemies/spark_direction", cols=8)
    table(0x81E693, 16, "enemies/spark_velocity", "s16", 2)

    table(0x82883E, 70, "movers/partial_tiles", "u16", 1, "terrain ids of an edge at each height, 8 pixels; two overlapping views and two pillar tips")
    for i, (name, type) in enumerate((("speed", "s16"), ("highest", "u16"), ("delay", "u16"))): table(0x82A1CF + 32 * i, 32, "movers/path_" + name, type, comment="by kind of column")
    table(0x82A22F, 16, "movers/path_shapes_down", "u16"); table(0x82A23F, 16, "movers/path_shapes_up", "u16")
    table(0x829263, 17, "movers/wave_picture", comment="by stage: -8..-1 sinking, 0-7 rising, 8 up")
    table(0x829274, 34, "movers/wave_shape_up", "u16")
    table(0x829296, 34, "movers/wave_shape_down", "u16")

    table(0x82CF6B, 32, "tutorial/block_cells", "u16", 4, "2x2 tiles by neighbours")
    table(0x82D118, 192, "staffroll/tile_slots", "u16", 16)
    add(0x82E0DD, 274, "table", "gameover/sprites", "type=u8 cols=4", "x, y, tile and attributes; ends with x = y = 0")

    # the sound driver's tables, inside the sound CPU's program, which is not here otherwise (pc/native_sound.c replaces it)
    table(0x9D8808, 4, "sound/upload_program", "u16", comment="length and address")
    table(0x9D994D, 26, "sound/pitch", "u16", comment="one octave of semitones and the next C")
    table(0x9D9967, 32, "sound/echo_filters", "s8", 8)
    table(0x9D9987, 16, "sound/gate", comment="part of a note that sounds, 128ths")
    table(0x9D9997, 21, "sound/pan")
    table(0x9D99AC, 16, "sound/velocity")
    table(0x9D99BC, 16, "sound/volume_steps")
    add(0x9D880C, 0x9D994D - 0x9D880C, "blank", "sound/program1", "", "sent to the sound CPU by c/sound.c, but nothing runs it: the pak has none of it")
    add(0x9D99CC, 0x9D9DEC - 0x9D99CC, "blank", "sound/program2")
    table(0x9D9DEC, 4, "sound/upload_drums", "u16", comment="length and address")
    table(0x9D9DF0, 44, "sound/drum_kit", cols=4, comment="sample, pan, echo on, key")
    table(0x9D9E1C, 4, "sound/upload_end", "u16", comment="0 and the start address")


ANEMONE = "rest:u16,move:x16,aim:x16,muzzle:u8*4,shot:x16"


# ------------------------------------------------------------------ pictures

def pictures():
    p = lambda a, n, name, comment="": add(a, n, "palette", "palettes/" + name, "", comment)
    p(0x80E47A, 32, "backdrop")
    p(0x80EF01, 32, "title_backdrop")
    p(0x80EF21, 32, "title_text")
    p(0x81EC32, 32, "text")
    p(0x81EC52, 32, "girl")
    p(0x82CECB, 32, "tutorial")
    p(0x82D4AA, 32, "staffroll")
    p(0x82E1EF, 32, "gameover_sprites")
    add(0x97E640, 32, "palette", "palettes/logo", "negative=1", "stored inverted")

    def gfx(address, count, name, bpp, w, h, across, palette, comment="", **more):
        add(address, count * w * h * bpp * 8, "gfx", "graphics/" + name,
            "bpp=%d w=%d h=%d across=%d palette=%s" % (bpp, w, h, across, palette) + "".join(" %s=%s" % x for x in more.items()), comment)
    seen = {}
    for theme in range(7):
        a = r24(0x80E45B + 4 * theme)
        seen.setdefault(a, []).append(theme)
    for a, themes in sorted(seen.items()):
        gfx(a, 2, "backdrop" + "_".join(map(str, themes)), 4, 16, 28, 2, "backdrop", "256x224 in two columns, for the themes in its name")
    gfx(0x898000, 2, "backdrop_title", 4, 16, 28, 2, "title_backdrop")
    gfx(0x84F000, 8, "doors", 4, 6, 2, 2, "theme0:0", "the exit opening and closing")
    gfx(0x8F8000, 55, "girl", 4, 3, 4, 11, "girl", "24x32, facing left")
    gfx(0x99D049, 31, "rod", 4, 2, 2, 16, "girl", "rod and arm; the last three: her bag")
    gfx(0x9BD9AF, 12, "hook", 4, 2, 2, 12, "girl")
    gfx(0x9BDFAF, 8, "hook_marker", 4, 1, 1, 8, "girl")
    waves = {}
    for theme in range(7):
        a = 0x80E6E6 + 4 * theme
        waves.setdefault(r24(a), r8(a + 3) & 15)
    for i, (a, n) in enumerate(sorted(waves.items())):
        gfx(a, n, "waves%d" % i, 2, 4, 1, 1, "text", "the water's surface")
    gfx(0x9BC223, 126, "font", 2, 1, 1, 16, "text", "texts of the title, the status lines and the replay menu; the first is number 2")
    gfx(0x8ED415, 224, "title", 4, 1, 1, 16, "title_text")
    gfx(0x97E660, 102, "logo", 4, 1, 1, 16, "logo")
    gfx(0x82CEEB, 4, "tutorial_blocks", 4, 1, 1, 4, "tutorial")
    gfx(0x92CB0E, 176, "gameover1", 4, 1, 1, 16, "gameover_sprites")
    gfx(0x86F97E, 52, "gameover2", 4, 1, 1, 16, "gameover_sprites", "the game copies on past the bank's end")
    table(0x86FFFE, 2, "gameover/rest", comment="start of a tile the bank has no room for")
    gfx(0x958000, 109, "staffroll_big", 4, 2, 2, 16, "staffroll")
    gfx(0x9B8CAA, 101, "staffroll_small", 4, 1, 1, 16, "staffroll", "0-2 are voicing marks")
    add(0x82DABA, 384, "cells", "screens/logo", "cols=32", "which tile goes where")
    for i, name in enumerate(("gameover1", "gameover2", "gameover3")):
        add(0x82DE0D + 240 * i, 240, "cells", "screens/" + name, "cols=12")
    add(0x82DE07, 6, "table", "gameover/pictures", "type=u16", "addresses of the three")


# ------------------------------------------------------------------ behind pointers

OBJECTS = {1: "common", 2: "splash", 3: "blind", 4: "goldfish", 5: "eel", 6: "scallop", 7: "snail", 8: "bucket", 10: "flying_fish",
           11: "small_frog", 12: "pufferfish", 13: "blue_fish", 15: "trout", 16: "shark", 17: "thin_fish", 18: "flat_fish", 19: "octopus",
           20: "octopus_wall", 21: "ink", 22: "minnow", 23: "butterfly_red", 24: "butterfly_blue", 28: "anemone", 29: "anemone_wall",
           30: "stone", 31: "fireball", 32: "anemone_purple", 33: "snail_dark", 34: "octopus_up", 35: "catfish", 47: "extra_life",
           48: "giant_tadpole", 49: "froglet", 50: "giant_seahorse", 51: "seahorse", 52: "baby_seahorse", 53: "big_ink", 54: "big_splash",
           55: "giant_crab", 56: "rubble", 57: "school_beakfish", 58: "beakfish", 59: "school_bass", 60: "bass", 61: "bubble", 9: "frog_bucket"}
MOVERS = {8: "loop_lift", 11: "hanging_block", 12: "shutter", 14: "pillar", 24: "bridge", 25: "bridge_loose", 40: "boss_door",
          44: "loop_lift_spikes", 48: "loop_lift_metal", 53: "lift_stone", 54: "loop_lift_wood", 56: "lift_metal", 57: "lift_spikes"}


def sheet_size(address):
    o = off(address)
    w = lambda at: ROM[at] | ROM[at + 1] << 8
    frames = o + 6 + w(o) + w(o + 2) + w(o + 4)
    end = frames + 2 + 4 * w(frames)
    for f in range(w(frames)):
        end = max(end, frames + w(frames + 2 + 4 * f) + 6 * (w(frames + 4 + 4 * f) & 0x7FFF))
    return end - o


def frame_count(a):
    if not a & 0xFFFF: return 0
    return r16(a + 6 + r16(a) + r16(a + 2) + r16(a + 4))


def classes():
    add(0x81D3E9, 128, "table", "classes/objects", "type=u16 cols=8", "class number -> record in bank $81")
    add(0x82A75B, 128, "table", "classes/movers", "type=u16 cols=8", "class number -> record in bank $82")
    sheets = {0x81EF16: "empty"}
    objects, movers = {}, {}
    for c in range(63, -1, -1):
        objects[r16(0x81D3E9 + 2 * c)] = c
        movers[r16(0x82A75B + 2 * c)] = c
    objects[0xD47C] = 1
    ends = sorted(objects) + [0xD96E]
    for a, end in zip(ends, ends[1:]):
        c = objects[a]
        sheets.setdefault(r24((0x810000 | a) + 8), OBJECTS[c])
        add(0x810000 | a, end - a, "record", "objects/%s" % OBJECTS[c], "sheet=%s frames=%d fields=%s" % (sheets[r24((0x810000 | a) + 8)], frame_count(r24((0x810000 | a) + 8)), OBJECT_FIELDS), "class %d" % c)
    for i, name in enumerate(("egg_tumbling", "egg", "minnow", "butterfly", "stone", "fireball", "electric_ball")):
        add(0x81D96E + 6 * i, 6, "record", "critters/" + name, "fields=update:x16,flags:x16,half_h:u8,half_w:u8")
    for a, c in sorted(movers.items()):
        p = r24((0x820000 | a) + 10)
        if p & 0xFFFF: sheets.setdefault(p, MOVERS.get(c, "mover%02d" % c))
        add(0x820000 | a, 15, "record", "movers/class%02d" % c,
            "sheet=%s frames=%d fields=%s" % (sheets[p] if p & 0xFFFF else "none", frame_count(p), MOVER_FIELDS))
    for a, name in sorted(sheets.items()):
        add(a, sheet_size(a), "sheet", "sprites/" + name, "" if r16(a) else "fixed=1")


OBJECT_FIELDS = ("update:x16,appear:x16,move:x16,dizzy:x16,sprites:x24,palette:x8,hook_dx:u8,hook_dy:u8,weight:s16,score:h16,stars_dy:s16,"
                 "place:x16,birth:x16,half_h:u8,half_w:u8,on_hook:x16,touch:x16")
MOVER_FIELDS = "update:x16,init:x16,place:x16,register:x16,draw:x16,sprites:x24,palette:x8,first_picture:u8"


def fields():
    add(0x81F218, 128, "fieldlist", "stages/list", "", "field id -> header")
    headers, maps = {}, {}
    for i in range(63, -1, -1):
        headers[r16(0x81F218 + 2 * i)] = i
    for a, i in sorted(headers.items(), key=lambda x: x[1]):
        add(0x810000 | a, 37, "field", "stages/%02X" % i, "", "FIELD %d" % r8((0x810000 | a) + 4))
        m = r24(0x810000 | a)
        size, unpacked = lz_size(m)
        assert unpacked == 0x3108
        add(m, size, "map", "stages/%02X" % i)
    add(0x80AE80, 56, "themes", "themes/list", "", "two 24-bit pointers and two zeros for each of 7 themes")
    seen = {}
    for t in range(7):
        a, b = r24(0x80AE80 + 8 * t), r24(0x80AE83 + 8 * t)
        if a in seen: continue
        seen[a] = t
        for address, part, want in ((a, "a", 0x8000 + 480), (b, "b", 0x8000)):
            size, unpacked = lz_size(address)
            assert unpacked == want
            add(address, size, "tileset", "themes/theme%d" % t, "part=%s themes=%s" % (part, ",".join(str(k) for k in range(7) if r24(0x80AE80 + 8 * k) == a)))


def recordings():
    add(0x82AA8E, 12, "replaylist", "replays/list", "", "24-bit pointer, field")
    for i in range(3):
        a = r24(0x82AA8E + 4 * i)
        n = 2                                       # runs { buttons, frames }; the first is empty, the last has count 0
        while r8(a + n + 1): n += 2
        shares = off(a) + n == off(0x9C9CDC)        # one takes the zeros at the start of the waves for its last run
        add(a, n + (0 if shares else 2), "replay", "replays/demo%d" % (i + 1), "open=1" if shares else "")
    a, n = 0x82CD95, 0
    scripts = {}
    while not r16(a + n) & 0x8000:
        scripts.setdefault(0x820000 | r16(a + n + 2), r16(a + n)); n += 4
    table(a, n + 2, "tutorial/list", "u16", 2, "field, script address; ends with a negative field")
    ends = sorted(scripts) + [0x82CECB]
    for s, end in zip(ends, ends[1:]):
        add(s, end - s, "tutorial", "tutorial/field%02X" % scripts[s], "", "blocks, starting places, buttons")


def texts():
    text = lambda a, end, name, params="", comment="": add(a, end - a, "cells", "screens/" + name, params, comment)
    table(0x80E4DD, 24, "screens/status_glyphs", comment="font numbers of the status tiles from $88 on")
    table(0x80E4F5, 12, "screens/menu_glyphs", comment="font numbers of tiles $88-$8F, $9C-$9F")
    text(0x80EA63, 0x80EA6F, "pause"); text(0x80EA6F, 0x80EA7B, "pause_blank")
    table(0x80EDDB, 0x80EE55 - 0x80EDDB, "screens/title_logo", "u16", 3, "VRAM address, first tile, count; ends with 0")
    text(0x80EE55, 0x80EEA7, "title", "strings=1", "VRAM address, tiles..., 0; ends with another 0")
    table(0x80EEA7, 6, "screens/title_cursor", "u16", comment="VRAM addresses")
    text(0x80EEAD, 0x80EEC7, "title_stereo", "strings=1"); text(0x80EEC7, 0x80EEE1, "title_monaural", "strings=1")
    text(0x80EEE1, 0x80EEF1, "title_secret_blank"); text(0x80EEF1, 0x80EF01, "title_secret")
    text(0x80F032, 0x80F034, "title_cursor_blank"); text(0x80F034, 0x80F036, "title_cursor_tile")
    text(0x82C7A1, 0x82C7AD, "field"); text(0x82C7AD, 0x82C7BD, "field_blank"); text(0x82C7BD, 0x82C7D1, "field_digits")
    text(0x82DDED, 0x82DE07, "gameover_text", "strings=1")

    table(0x82B578, 8, "menu/lines_in_game", "u16", comment="addresses of texts")
    table(0x82B580, 10, "menu/lines_on_title", "u16")
    table(0x82B615, 4, "menu/lines_in_replay", "u16")
    table(0x82B6E7, 16, "menu/recent_texts", "u16", comment="by theme, cleared, unfinished")
    table(0x82B7B4, 16, "menu/saved_texts", "u16")
    table(0x82B8AA, 16, "menu/keyboard_rows", "u16")
    table(0x82BA6D, 6, "menu/keyboard_pictures", "u16", comment="colour and character")
    add(0x82BD90, 0x82C155 - 0x82BD90, "menutext", "menu/texts", "", "the replay menu's strings, one after the other")

    lines, a = [], 0x82D4CA
    first = min(r16(a + 4 * i + 2) for i in range(4))
    while 0x820000 | a + 4 * len(lines) & 0xFFFF < 0x820000 | first:
        lines.append(r16(a + 4 * len(lines) + 2))
        first = min([first] + [t for t in lines if t])
    add(a, 0x82D996 - a, "staffroll", "staffroll/lines", "lines=%d" % len(lines), "{ pixels to the line above, text }, then the texts")


def fixed_form(o, size, kind, params):
    """The bytes of an entry that an edited pak must leave alone, the rest as zeros; None if all may change. The same as
    fixed_form in pc/assets.c."""
    b = bytearray(ROM[o:o + size])
    word = lambda i: b[i] | b[i + 1] << 8
    if kind in ("table", "backdrops", "waveinfo", "fieldlist", "replaylist", "tutorial") or "fixed=1" in params: return b
    if kind == "record":
        i = 0
        for field in params.split("fields=")[1].split(","):
            name, type = field.split(":")
            type, _, times = type.partition("*")
            n = int(type[1:]) // 8 * int(times or 1)
            if type[0] != "x" or name == "sprites": b[i:i + n] = bytes(len(b[i:i + n]))
            i += n
        return b
    if kind == "cells" and "strings=1" in params:       # { VRAM address, cells..., 0 }..., 0: addresses and ends stay
        i, start = 0, True
        while i < size:
            if start: start = False
            elif word(i): b[i] = b[i + 1] = 1
            else: start = True
            i += 2
        return b
    if kind == "menutext":                              # characters may change, codes and lengths stay
        return bytearray(c if c >= 0x80 else 0 for c in b)
    if kind == "staffroll":                             # glyphs may change; lines, spaces and ends stay
        lines = int(params.split("lines=")[1])
        for i in range(4 * lines, size, 2):
            if 0 < word(i) < 0x8000: b[i], b[i + 1] = 1, 0
        return b
    return None


def sound():
    base = 0x9DA000
    linear = lambda o: cpu(off(base) + o)
    end = r24(base + 18) + 6 * ((r24(base + 15) - r24(base + 12)) // 3)
    add(base, end, "sound", "sound/data", "", "songs, effects and samples; its own offsets inside")


def far_angles():
    """$808D00 looks up $808E05 + short * 256 / long, but divides by the low 8 bits of long only: for vectors of 256 pixels
    and more it reads bytes of the program that follows the table as angles, and play depends on it. These are the
    indices that vectors of up to FAR_LIMIT pixels each way can have; how the limit was found: docs/assets.md."""
    found = set()
    for long in range(256, FAR_LIMIT + 1):
        if not long & 255: found.add(0xFFFF); continue          # what the divider gives for a zero divisor
        for short in range(long + 1):
            index = ((short << 8 | short >> 8) & 0xFFFF) // (long & 255)
            at = 0x808E05 + index
            if index > 256 and (at < 0x810000 or at >= 0x818800): found.add(index)      # between: RAM, registers, the sine table
    held = set()
    for o, size, kind, *_ in entries: held.update(range(o, o + size))
    return sorted(i for i in found if off(0x808E05 + i) not in held)        # some fall into tables that are here anyway


FAR_LIMIT = 1344
# More tables that are read past their end: { address, bytes, step, name, comment }. Only what can be reached (docs/assets.md)
LOOSE = [
    (0x808CFD, 127, 1, "maths/far_secants", "lengths of vectors over 255 pixels: the index has 8 bits"),
    (0x80AC0A, 4, 2, "player/far_sprawl1", "speed of the dying poses, read with poses after the last"),
    (0x80AC68, 77, 2, "player/far_sprawl2", "the same with any other pose: she falls out of the map in one"),
    (0x80D2FF, 64, 1, "line/far_shape_rows", "terrain ids from $C0 on do not exist, but the line meets them outside the map, where other memory is"),
    (0x819A88, 64, 1, "terrain/far_shape_rows", "the same for the girl and the creatures below the map"),
]


def catalogue():
    fixed_tables(); pictures(); classes(); fields(); recordings(); texts(); sound()
    entries.sort()
    for a, b in zip(entries, entries[1:]):
        if a[0] + a[1] > b[0]:
            sys.exit("overlap: %06X %s and %06X %s" % (cpu(a[0]), a[3], cpu(b[0]), b[3]))
    far = far_angles()
    out = ["# What the C reads from the ROM as data. Written by tools/find_assets.py: addresses and names, no contents.",
           "# CPU address, size, kind, name, parameters ; comment. Kinds and parameters: docs/assets.md", ""]
    for o, size, kind, name, params, comment in entries:
        line = "%06X %6d %-10s %-34s %s" % (cpu(o), size, kind, name, params)
        out.append((line.rstrip() + (" ; " + comment if comment else "")).rstrip())
    out.append("%06X %6d %-10s %-34s limit=%d ; %s" % (0x808E05, len(far), "far", "maths/far_angles", FAR_LIMIT,
               "single bytes, not a range: angles of vectors over 255 pixels"))
    for a, n, step, name, comment in LOOSE: out.append("%06X %6d %-10s %-34s step=%d ; %s" % (a, n, "far", name, step, comment))
    c = ["/* Written by tools/find_assets.py: do not edit. Offset in rom[], size, kind, name, parameters, and the first 8 bytes of the",
         " * SHA-1 of what an edited pak must leave alone (0 = nothing). */", "static const Asset catalogue[] = {"]
    short = lambda b: "0x" + hashlib.sha1(b).hexdigest()[:16]
    for o, size, kind, name, params, comment in entries:
        fixed = fixed_form(o, size, kind, params)
        c.append('    { 0x%05X, %d, A_%s, "%s", "%s", %s },' % (o, size, kind.upper(), name, params, "0" if fixed is None else short(fixed)))
    c += ["};", "enum { FAR_LIMIT = %d, FAR_COUNT = %d };" % (FAR_LIMIT, len(far)),
          "static const Loose loose_list[] = {"]
    c += ['    { 0x%05X, %d, %d, "%s" },' % (off(a), n, step, name) for a, n, step, name, _ in LOOSE]
    c += ["};", "enum { LOOSE_BYTES = %d };" % sum(l[1] for l in LOOSE),
          "static const uint64_t far_check = %s;" % short(bytes(ROM[off(0x808E05 + i)] for i in far) + bytes(ROM[off(a) + k * step] for a, n, step, _, _ in LOOSE for k in range(n))), ""]
    return "\n".join(out) + "\n", "\n".join(c)


if __name__ == "__main__":
    texts_ = catalogue()
    stale = [p for p, t in zip((CATALOGUE, TABLE), texts_) if not os.path.exists(p) or open(p).read() != t]
    if "--check" in sys.argv:
        print("out of date: " + ", ".join(stale) if stale else "cfg/assets.txt and pc/assets_table.h are up to date")
        sys.exit(bool(stale))
    for p, t in zip((CATALOGUE, TABLE), texts_):
        open(p, "w").write(t)
    kinds = {}
    for e in entries:
        k = kinds.setdefault(e[2], [0, 0]); k[0] += 1; k[1] += e[1]
    for k, (n, b) in sorted(kinds.items()): print("%-10s %4d entries %7d bytes" % (k, n, b))
