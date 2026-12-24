# What the C has been compared with

Written by `tools/coverage.py --write` from what `--collect` recorded: do not edit. A ROM instruction counts as compared when the original's own copy of it ran inside a comparison that passed: **32377 of 32667 instructions, 99.1%**. For each of the rest there is a reason below, or it is listed as open.

| check | what it compares | instructions |
|---|---|---|
| play | `functest.py`: calls captured from the real game in Mesen, registers and memory at entry and exit | 15547 |
| frames | `pclockstep.py`: the whole program against the real game in Mesen, all memory after every logic frame, scenarios of `cfg/scenarios.json` | 27445 |
| fuzz | `fuzz/run.sh`: invented and changed situations, C against ROM code in a small interpreter | 21010 |
| movers | `check_movers.py`: every class of moving platform, the same way | 6991 |
| replay | `check_replay.py`: recordings, battery memory, demos, camera, staff roll | 3226 |
| menu | `check_menu.py`: the replay menu, frame by frame | 2518 |
| leftovers | `check_leftovers.py`: placing of enemies, extra lives, sprites, the torn-off hook | 1282 |
| playermove | `check_playermove.py`: the girl's movement | 3708 |

The sound driver is SPC700 code, not in these counts: `check_spc.py` compares every DSP write of `c/spcdriver.c` with the driver in the ROM (docs/sound.md). `check_all.py` runs all of them.

## C functions

`n/m` = compared instructions of m that belong to it, found by following the branches from its address.

### c/critters.c

| function | ROM | compared | by |
|---|---|---|---|
| `noise_reset` | 81D270 | 13/13 | play frames fuzz |
| `noise_step` | 81D298 | 18/18 | play frames fuzz |
| `slow_noise` | 81D2C3 | 67/67 | play frames fuzz leftovers |
| `random2_next` | 81D361 | 14/14 | play frames fuzz replay |
| `girl_distance` | 81D209 | 35/35 | play frames fuzz |
| `girl_distance_rough` | 81D246 | 27/27 | play frames fuzz |
| `splash_cooldown_reset` | 81D397 | 3/3 | play frames fuzz |
| `splash_cooldown_reset` | 81D39D | 5/5 | play frames fuzz |
| `splash_check` | 81D3A8 | 27/27 | play frames fuzz playermove |
| `splash_init` | 81D1EF | 13/13 | play frames fuzz |
| `critters_reset` | 81D998 | 12/12 | play frames fuzz |
| `critter_slot_free` | 81D9C6 | 15/15 | play frames fuzz |
| `critter_new` | 81D9AD | 37/37 | play frames fuzz leftovers |
| `critter_new_from` | 81D9DF | 18/18 | play frames fuzz |
| `place` | 81D1C0 | 27/27 | play frames leftovers |
| `minnow_place` | 81D169 | 6/6 | play frames leftovers |
| `finish` | 81DAF9 | 65/65 | play frames fuzz |
| `dragged` | 81DD3C | 25/25 | play frames fuzz |
| `minnow_wiggle` | 81DC59 | 15/15 | play frames fuzz |
| `minnow_move` | 81DB6B | 55/55 | play frames fuzz |
| `minnow_dash` | 81DD0F | 24/24 | play frames fuzz |
| `minnow_begin` | 81DC71 | 66/66 | play frames fuzz |
| `minnow_update` | 81DBD3 | 57/57 | play frames fuzz |
| `girl_perch_position` | 81E299 | 15/15 | play frames fuzz |
| `set_perch` | 81E109 | 23/23 | play frames fuzz |
| `butterfly_place` | 81D179 | 33/33 | play frames leftovers |
| `butterfly_flutter` | 81DE49 | 17/17 | play frames fuzz |
| `butterfly_take_off` | 81DE1A | 21/21 | play frames fuzz |
| `butterfly_rest` | 81DD8B | 63/63 | play frames fuzz |
| `girl_offers_perch` | 81E276 | 15/15 | play frames fuzz |
| `butterfly_look_for_perch` | 81E16C | 140/140 | play frames fuzz |
| `butterfly_move` | 81DF60 | 61/61 | play frames fuzz |
| `sink` | 81E159 | 8/8 | play frames fuzz |
| `butterfly_land` | 81DFDF | 139/139 | play frames fuzz |
| `butterfly_update` | 81DD6D | 110/110 | play frames fuzz |
| `fall` | 81E2D5 | 10/10 | play frames fuzz |
| `egg_move` | 81DA8D | 48/48 | play frames fuzz |
| `egg_update` | 81DA6D | 6/6 | play frames fuzz |
| `egg_spinning_update` | 81DA83 | 4/4 | play frames fuzz |
| `stone_update` | 81E2EB | 18/18 | play fuzz |
| `spark_probe` | 81E60D | 25/25 | play frames fuzz |
| `spark_crawl` | 81E3D5 | 114/114 | play frames fuzz |
| `rod_tip` | 80B6AD | 106/106 | play frames fuzz |
| `spark_ride_line` | 81E4C8 | 176/176 | play fuzz |
| `spark_update` | 81E3BB | 7/7 | play frames fuzz |
| `spark_update` | 81E6A3 | 62/62 | play fuzz |
| `spark_update` | 81E3CB | 4/4 | play frames fuzz |
| `fireball_update` | 81E311 | 78/78 | play frames fuzz |
| `electric_ball_update` | 81E6A3 | 62/62 | play fuzz |
| `critters_update` | 81DA2E | 22/22 | play frames fuzz |

Parts of the above, without an address of their own: `magnitude`, `towards`, `cell_at`, `splash_cooldown_tick`, `free_critter`, `move_x`, `minnow_drag`, `girl_perch`, `perch_bit`, `set_mode`, `girl_stands_still`, `perch_view`, `rest`, `flap`, `accelerate_x`, `along`, `fly_into_terrain`.

### c/enemies.c

| function | ROM | compared | by |
|---|---|---|---|
| `blind_update` | 81A154 | 67/67 | play frames fuzz |
| `blind_hooked` | 81A102 | 34/34 | play frames fuzz |
| `blind_dizzy` | 81A0EC | 10/10 | play frames fuzz |
| `walker_move` | 81A3C9 | 55/55 | play frames fuzz |
| `walker_walk` | 81A3BC | 6/6 | play frames fuzz |
| `goldfish_update` | 81A1D9 | 11/11 | play frames fuzz |
| `walker_look` | 81A38F | 23/23 | play frames fuzz |
| `walker_rest` | 81A374 | 11/11 | play frames fuzz |
| `walker_shoot_update` | 81A2B4 | 1/1 | play frames fuzz |
| `walker_shoot_update` | 81A299 | 87/87 | play frames fuzz |
| `shark_update` | 81A209 | 53/53 | play frames fuzz |
| `scallop_fly` | 81A4FB | 150/150 | fuzz |
| `scallop_update` | 81A43F | 87/87 | fuzz |
| `snail_picture` | 81A8E7 | 24/24 | play frames fuzz |
| `snail_turn` | 81A9A6 | 50/50 | frames fuzz |
| `snail_attach` | 81A70A | 23/23 | play frames fuzz |
| `snail_follow` | 81A7D5 | 133/133 | play frames fuzz |
| `snail_update` | 81A6F3 | 84/84 | play frames fuzz |
| `snail_dizzy` | 81A6D9 | 11/11 | play frames fuzz |
| `bucket_stand` | 81AAE2 | 20/20 | play frames fuzz |
| `bucket_picture` | 81AB0E | 15/15 | play frames fuzz |
| `bucket_throw` | 81AAA8 | 24/24 | frames fuzz |
| `fish_bucket_run` | 81AA18 | 1/1 | play frames fuzz |
| `fish_bucket_update` | 81AA0B | 31/31 | play frames fuzz |
| `fish_bucket_hooked` | 81A9FD | 5/5 | frames fuzz |
| `frog_bucket_run` | 81AA64 | 32/32 | play frames fuzz |
| `frog_bucket_update` | 81AA5B | 5/5 | play frames fuzz |
| `frog_bucket_hooked` | 81AA4D | 5/5 | play frames fuzz |
| `flying_fish_update` | 81AB28 | 37/37 | play frames fuzz |
| `frog_update` | 81AB7C | 80/80 | play frames fuzz |
| `frog_dizzy` | 81AB73 | 4/4 | fuzz |
| `lurker_update` | 81ADE8 | 112/112 | play frames fuzz |
| `lurker_dizzy` | 81ADDD | 5/5 | fuzz |
| `pufferfish_update` | 81AC2B | 196/196 | fuzz |
| `flatfish_run` | 81AEFC | 80/80 | play frames fuzz |
| `flatfish_update` | 81AEEB | 7/7 | play frames fuzz |
| `flatfish_hooked` | 81AECD | 13/13 | play frames fuzz |
| `octopus_walk` | 81B1B7 | 79/79 | play frames fuzz |
| `octopus_squirt` | 81B0EF | 52/52 | frames fuzz |
| `octopus_run` | 81B043 | 117/117 | play frames fuzz |
| `octopus_update` | 81B021 | 2/2 | play frames fuzz |
| `octopus_update` | 81B018 | 9/9 | play frames fuzz |
| `octopus_update` | 81B030 | 9/9 | play frames fuzz |
| `octopus_hooked` | 81AFCC | 32/32 | play frames fuzz |
| `octopus_floor_hooked` | 81AFB9 | 3/3 | play frames fuzz |
| `octopus_floor_hooked` | 81AFC7 | 2/2 | fuzz |
| `octopus_floor_hooked` | 81AFC0 | 3/3 | play frames fuzz |
| `octopus_wall_dizzy` | 81AFA8 | 8/8 | play frames fuzz |
| `ink_touch` | 81B287 | 20/20 | frames fuzz |
| `ink_update` | 81B2B7 | 117/117 | play frames fuzz |
| `anemone_picture` | 81B5F0 | 17/17 | play frames fuzz |
| `anemone_shoot` | 81B50F | 50/50 | frames fuzz |
| `anemone_update` | 81B428 | 3/3 | play frames fuzz |
| `anemone_update` | 81B42F | 6/6 | fuzz |
| `anemone_update` | 81B421 | 109/109 | play frames fuzz |
| `anemone_hooked` | 81B3BC | 22/22 | play frames fuzz |
| `anemone_dizzy` | 81B3A7 | 10/10 | play frames fuzz |
| `catfish_shoot` | 81B7D1 | 54/54 | fuzz |
| `catfish_run` | 81B671 | 157/157 | fuzz |
| `catfish_update` | 81B661 | 7/7 | fuzz |
| `catfish_hooked` | 81B627 | 24/24 | fuzz |
| `catfish_dizzy` | 81B614 | 8/8 | fuzz |
| `extra_life_update` | 81A02D | 2/2 | play frames fuzz |
| `tadpole_picture` | 81B9BC | 11/11 | play frames fuzz |
| `tadpole_spit` | 81B9CF | 30/30 | fuzz |
| `tadpole_update` | 81B849 | 155/155 | play frames fuzz |
| `big_splash_update` | 81BA34 | 14/14 | fuzz |
| `froglet_fall` | 81BAFC | 5/6 | fuzz |
| `froglet_update` | 81BA80 | 180/184 | fuzz |
| `froglet_dizzy` | 81BA50 | 22/22 | fuzz |
| `seahorse_spit` | 81BD2E | 46/46 | frames fuzz |
| `seahorse_big_ink` | 81BD90 | 96/96 | frames fuzz |
| `giant_seahorse_update` | 81BC3D | 108/108 | play frames fuzz |
| `seahorse_squirt` | 81BEE9 | 34/34 | fuzz |
| `seahorse_update` | 81BE54 | 69/69 | play frames fuzz |
| `baby_seahorse_update` | 81BF33 | 99/99 | play frames fuzz |
| `crab_legs` | 81C2E0 | 8/8 | frames fuzz |
| `crab_walk` | 81C24B | 29/29 | play frames fuzz |
| `crab_go_to` | 81C297 | 41/41 | play frames fuzz |
| `crab_blow_bubble` | 81C2EE | 47/47 | frames fuzz |
| `crab_break_floor` | 81C350 | 106/106 | fuzz |
| `crab_stamp` | 81C0DA | 78/78 | fuzz |
| `crab_update` | 81C056 | 158/158 | play frames fuzz |
| `rubble_update` | 81C457 | 30/30 | fuzz |
| `bubble_pop` | 81C4B8 | 22/22 | frames fuzz |
| `bubble_frog_update` | 81C5FC | 75/75 | frames fuzz |
| `bubble_update` | 81C4F7 | 107/107 | play frames fuzz |
| `bubble_hooked` | 81C4A7 | 7/7 | fuzz |
| `bubble_dizzy` | 81C490 | 4/4 | fuzz |
| `fish_steer` | 81CA59 | 64/64 | play frames fuzz |
| `fish_swim` | 81CAD1 | 48/48 | play frames fuzz |
| `fish_picture` | 81CB2A | 2/2 | play frames fuzz |
| `school_lead` | 81C86D | 30/30 | frames fuzz |
| `school_send` | 81C7EC | 60/60 | frames fuzz |
| `beakfish_school_update` | 81C725 | 83/83 | play frames fuzz |
| `beakfish_school_update` | 81C72C | 2/2 | play frames fuzz |
| `fish_follow` | 81C901 | 39/39 | frames fuzz |
| `fish_keep_formation` | 81C96D | 129/129 | play frames fuzz |
| `school_fish_update` | 81C8D2 | 19/19 | play frames fuzz |
| `school_fish_dizzy` | 81C8B0 | 15/15 | frames fuzz |
| `knock` | 819BC2 | 12/12 | frames fuzz |
| `touch_deadly` | 819B9E | 2/2 | frames fuzz |
| `touch_knock` | 819BA4 | 3/3 | fuzz |
| `touch_knock_strong` | 819BAD | 3/3 | frames fuzz |
| `touch_burst` | 819BB6 | 4/4 | frames fuzz |
| `touch_bubble` | 81C499 | 5/5 | frames fuzz |

Parts of the above, without an address of their own: `forward`, `turn_round`, `face_left`, `girl_is_left_of`, `face_girl`, `rounded`, `angle_to_girl`, `looped`, `throw_child`, `torn_off`, `cling`, `eel_update`, `trout_update`, `scallop_wait`, `picture_by_speed`, `octopus_stop`, `octopus_bump`, `octopus_up_update`, `octopus_wall_update`, `octopus_up_hooked`, `octopus_wall_hooked`, `anemone_run`, `anemone_wall_update`, `anemone_purple_update`, `tadpole_go_left`, `tadpole_go_right`, `froglet_emerge`, `froglet_swim`, `crab_next`, `crab_pause`, `bubble_steer`, `direction8`, `direction_to_girl`, `school_run`, `bass_school_update`, `behind`, `enemy_handler`.

### c/fields.c

| function | ROM | compared | by |
|---|---|---|---|
| `field_header` | 809071 | 11/11 | play frames fuzz |
| `field_header` | 809089 | 11/11 | play frames fuzz replay menu leftovers playermove |
| `field_after_door` | 8085C6 | 95/98 | frames |
| `field_final_from` | 8085FB | 11/11 | frames |
| `field_unpack` | 808F34 | 129/129 | play frames |
| `field_scan_layout` | 80B03A | 39/39 | frames |
| `cell_to_position` | 828004 | 14/14 | play frames fuzz |

### c/hud.c

| function | ROM | compared | by |
|---|---|---|---|
| `hud_draw_number` | 80E87E | 64/64 | play frames fuzz |
| `score_add` | 80E820 | 39/39 | play frames fuzz |
| `hud_draw_lives` | 80E92A | 37/37 | play frames fuzz leftovers |
| `lives_add` | 80E8F4 | 25/25 | frames fuzz leftovers |
| `countdown_init` | 80E97B | 9/9 | play frames fuzz |
| `hud_draw_time` | 80E9FF | 44/44 | play frames fuzz |
| `countdown_update` | 80E990 | 44/44 | play frames fuzz |
| `hud_tiles_load` | 80E49A | 34/34 | play frames fuzz |
| `hud_text_init` | 80E788 | 61/61 | play frames fuzz |
| `hdma_init` | 80E501 | 40/40 | play frames fuzz |
| `backdrop_load_picture` | 80E3AB | 84/84 | frames leftovers |
| `backdrop_load` | 80E3A9 | 1/1 | frames |
| `water_effect_init` | 80E5CB | 5/5 | play frames fuzz |
| `water_waves_init` | 80E706 | 18/18 | play frames fuzz |
| `water_waves_update` | 80E730 | 38/38 | play frames fuzz |
| `water_update` | 80E5D8 | 10/10 | play frames fuzz |
| `water_tide` | 80E603 | 38/38 | frames |
| `water_line_set` | 80E65C | 67/67 | play frames fuzz |
| `pause_text_show` | 80EA7B | 8/8 | play frames fuzz |
| `pause_text_show` | 80EA8D | 3/3 | play frames fuzz |
| `pause_frame` | 80EB47 | 46/46 | frames |
| `pause_check` | 80EA95 | 68/68 | play frames fuzz |
| `pause_run` | 80EA95 | 68/68 | play frames fuzz |
| `vram_strings` | 80ED8B | 17/17 | play frames fuzz leftovers |
| `title_sound_label` | 80EDA9 | 7/7 | play frames fuzz leftovers |
| `title_apply_sound_mode` | 80EDBA | 12/12 | frames |
| `title_stay_awake` | 80F023 | 6/6 | play frames fuzz |
| `title_draw` | 80EC60 | 124/124 | frames leftovers |
| `title_input` | 80EF41 | 100/100 | play frames fuzz |
| `title_screen` | 80EBC6 | 58/58 | frames |

Parts of the above, without an address of their own: `vram_words_at`, `vram_word`, `vram_fill`, `vram_copy`, `scroll`, `palette_copy`, `bcd_add`, `bcd24`, `wave_info`, `water_current`, `pause_text_hide`, `title_run`.

### c/kernel.c

| function | ROM | compared | by |
|---|---|---|---|
| `read_pad` | 8080E8 | 35/35 | frames |
| `pads_find_presses` | 808BC0 | 14/14 | play frames fuzz replay playermove |
| `log_forget_oldest` | 82C4A5 | 21/21 | frames fuzz replay leftovers playermove |
| `record_input` | 808B34 | 64/64 | play frames fuzz replay playermove |
| `replay_input` | 808AEB | 33/33 | play frames fuzz replay playermove |
| `input_step` | 808B34 | 64/64 | play frames fuzz replay playermove |
| `recording_close` | 808BE7 | 31/31 | play frames fuzz replay playermove |
| `vram_queue_flush` | 8083EC | 31/31 | play frames fuzz |
| `vram_queue_reset` | 808A99 | 5/5 | play frames fuzz |
| `vram_queue_add` | 808AA4 | 24/24 | play frames fuzz movers replay menu leftovers playermove |
| `nmi_handler` | 8081AC | 229/229 | frames |
| `water_line_irq` | 808433 | 15/15 | frames |
| `ppu_init` | 8084B4 | 21/21 | frames |
| `screen_on` | 808A11 | 10/10 | frames menu |
| `screen_off` | 808A2B | 11/11 | frames |
| `screen_off_after_frame` | 808A27 | 1/1 | frames |
| `oam_clear` | 808A42 | 19/19 | play frames fuzz |
| `oam_upload` | 808A63 | 15/15 | frames |
| `palette_upload` | 808A81 | 10/10 | frames |
| `sprites_hide_all` | 809022 | 11/11 | play frames fuzz |
| `sprites_begin` | 809036 | 7/7 | play frames fuzz |
| `sprites_end` | 809048 | 22/22 | play frames fuzz |
| `music_silence` | 8088E5 | 11/11 | frames replay |
| `music_start_song` | 808907 | 37/37 | frames replay |
| `sound_effect` | 808968 | 27/27 | play frames fuzz movers replay menu leftovers playermove |
| `sound_flush` | 808140 | 24/24 | frames replay |
| `vector_length` | 808C30 | 37/37 | play frames fuzz movers playermove |
| `angle_of` | 808D00 | 122/122 | play frames fuzz movers leftovers playermove |
| `sine` | 808F0C | 6/6 | play frames fuzz movers playermove |
| `sine_cosine` | 808F18 | 15/15 | play frames fuzz movers leftovers playermove |
| `unpack_put` | 808F34 | 129/129 | play frames |
| `stage_header` | 809071 | 11/11 | play frames fuzz |
| `stage_word_of` | 809089 | 11/11 | play frames fuzz replay menu leftovers playermove |
| `stage_word` | 809084 | 2/2 | play frames fuzz leftovers playermove |
| `stage_number_of` | 8090A2 | 5/5 | play frames fuzz replay menu playermove |
| `stage_number` | 80909D | 2/2 | play frames fuzz replay |
| `yield_frame` | 808178 | 18/18 | frames |
| `yield_frame` | 808197 | 2/2 | frames |
| `frame_loop` | 8080E8 | 35/35 | frames |
| `boot` | 808000 | 95/99 | frames |
| `video_reset` | 8087F6 | 26/26 | frames |
| `play_stage` | 8086FC | 87/87 | frames |
| `play_demo` | 8088B2 | 22/22 | frames |
| `replay_menu` | 808840 | 45/48 | frames |
| `next_field` | 8085C2 | 1/1 | frames |
| `play_ending` | 808618 | 85/85 | frames |

Parts of the above, without an address of their own: `hw_read16`, `dma`, `dma_to_vram`, `read_pads`, `log_mark_end`, `pack_buttons`, `unpack_buttons`, `needs_upload`, `upload_tile_rows`, `upload_line_tiles`, `hide`, `sound_send`, `divide`, `magnitude`, `unpack`, `header_of`, `frame_logic`, `prepare_field`, `stage_run`, `replay_menu_run`, `ending_run`, `play_game`, `play_fields`, `game_finished`, `main_task`, `main_loop`, `task_resume` (the program's own switching between tasks), `host_resume_point`.

### c/line.c

| function | ROM | compared | by |
|---|---|---|---|
| `terrain_id_at` | 8188A6 | 23/23 | play frames fuzz |
| `play_sound` | 808968 | 27/27 | play frames fuzz movers replay menu leftovers playermove |
| `direction_of` | 808D00 | 122/122 | play frames fuzz movers leftovers playermove |
| `sine` | 808F18 | 15/15 | play frames fuzz movers leftovers playermove |
| `vector_length` | 808C30 | 37/37 | play frames fuzz movers playermove |
| `object_freed_sound` | 819D45 | 15/15 | play frames fuzz |
| `line_clear` | 80DDE9 | 662/662 | play frames fuzz |
| `insert_after` | 80CBC9 | 47/47 | frames fuzz |
| `close_gap` | 80C9ED | 50/50 | frames fuzz |
| `close_gap` | 80D869 | 33/33 | fuzz |
| `side_of_old_segment` | 80D19E | 86/86 | frames fuzz |
| `side_of_old_segment` | 80DD35 | 91/91 | frames fuzz |
| `past_diagonal` | 80CB29 | 46/46 | play frames fuzz |
| `past_diagonal` | 80CAF0 | 12/12 | frames fuzz |
| `past_diagonal` | 80CB06 | 19/19 | play frames fuzz |
| `must_pair` | 80CB06 | 19/19 | play frames fuzz |
| `make_pair` | 80C8FB | 42/42 | frames fuzz |
| `cross_product_term` | 80C976 | 64/64 | play frames fuzz |
| `still_bent` | 80C94B | 89/89 | play frames fuzz |
| `follow_slope` | 80CE86 | 56/56 | frames fuzz |
| `follow_slope` | 80CF0D | 56/56 | frames fuzz |
| `follow_slope` | 80CEED | 6/7 | frames fuzz |
| `follow_slope` | 80CF74 | 6/7 | frames fuzz |
| `mirrored_rom` | 80CCDB | 44/44 | frames fuzz |
| `find_corner` | 80CC20 | 401/401 | frames fuzz |
| `shank_fits` | 80D2FF | 68/68 | play frames fuzz |
| `trail_hook` | 80DA41 | 109/109 | play frames fuzz |
| `swing_eye` | 80DB23 | 116/116 | play frames fuzz |
| `let_go` | 80D4F7 | 10/10 | fuzz |
| `face_anchor` | 80D6AD | 24/24 | frames fuzz |
| `convey_hook` | 80D521 | 168/168 | play frames fuzz |
| `carry_hook` | 80D3B5 | 138/138 | play frames fuzz |
| `update_corner` | 80D709 | 176/176 | frames fuzz |
| `update_corner` | 80D8B4 | 160/160 | play frames fuzz |
| `carry_line` | 80D391 | 72/72 | play frames fuzz |
| `cut_line_at` | 80CB82 | 31/31 | fuzz |
| `line_update` | 80C84B | 81/81 | play frames fuzz |
| `line_init` | 80C829 | 13/13 | play frames fuzz |
| `loose_hook_start` | 80C734 | 23/23 | frames fuzz leftovers |
| `loose_hook_tear` | 80C6FE | 27/27 | frames fuzz leftovers |
| `loose_hook_fling` | 80C6DD | 13/13 | leftovers |
| `loose_hook_fling` | 80C612 | 0/3 | cannot be reached, see below |
| `loose_hook_update` | 80C76A | 102/102 | frames fuzz leftovers |
| `give_up` | 80BE93 | 7/7 | frames fuzz |
| `line_done` | 80C0CA | 5/5 | play frames fuzz |
| `line_was_cut` | 80BFBB | 14/14 | play frames fuzz |
| `detach` | 80C389 | 17/17 | play frames fuzz |
| `release` | 80C378 | 6/6 | play frames fuzz |
| `catch_corner` | 80BFDC | 89/98 | frames fuzz |
| `scale_to_length` | 80C667 | 62/62 | play frames fuzz |
| `state_returning` | 80C0D7 | 135/135 | play frames fuzz |
| `hook_terrain` | 80C3C9 | 45/45 | play frames fuzz |
| `hook_object` | 80C446 | 68/68 | frames fuzz |
| `state_flying` | 80C22D | 161/161 | play frames fuzz |
| `reel` | 80C54C | 118/120 | play frames fuzz |
| `state_hooked` | 80C4E6 | 49/49 | play frames fuzz |
| `line_state` | 80C21A | 7/7 | play frames fuzz |
| `line_state` | 80BEA2 | 115/115 | play frames fuzz |

Parts of the above, without an address of their own: `dir_vector`, `endless`, `was_endless`, `platform_dy`, `conveyor_dx`, `slot_flags`, `node_slot`, `set_node_slot`, `probe`, `solid`, `cosine`, `tile_shape`, `column_solid`, `segments`, `copy_end`, `sector_of`, `sector_distance`, `shape_row`, `map_tile`, `slope_misread`, `walk_to_corner`, `shank_end`, `set_hook_angle`, `place_eye`, `way_out`, `carry_node`, `update_and_relax`, `set_hooked`, `button_held`, `set_hook_free_of_platform`, `clamp_abs`.

### c/metasprites.c

| function | ROM | compared | by |
|---|---|---|---|
| `draw_pieces` | 81E811 | 232/236 | play frames fuzz movers |
| `draw_piece` | 81EAFE | 139/143 | play frames fuzz movers |
| `star_draw` | 81EA43 | 63/63 | play frames fuzz |
| `dizzy_stars_draw` | 81EA0B | 29/29 | play frames fuzz |
| `object_draw` | 81E791 | 64/64 | play frames fuzz |
| `objects_draw` | 81E72A | 37/37 | play frames fuzz |
| `critter_draw` | 81EABE | 31/31 | play frames fuzz |
| `critters_draw` | 81E770 | 20/20 | play frames fuzz |
| `sprite_palette_load` | 81EC72 | 6/6 | play frames fuzz |
| `slot_sheet` | 81EE5D | 78/78 | play frames fuzz |
| `sheet_load_palette` | 81EF1E | 88/88 | play frames fuzz |
| `sheet_load_big_tiles` | 81EFB8 | 70/70 | play frames fuzz |
| `sheet_load_small_tiles` | 81F031 | 60/60 | play frames fuzz |
| `sheet_build_frames` | 81F09A | 200/200 | play frames fuzz |
| `sheets_load` | 81ED87 | 103/103 | play frames fuzz |
| `stage_objects_load` | 81EC81 | 111/111 | play frames fuzz |

Parts of the above, without an address of their own: `put_sprite`, `slot_frames`, `vram_words`.

### c/movers.c

| function | ROM | compared | by |
|---|---|---|---|
| `marker_slot` | 82815D | 13/13 | play frames movers |
| `take_row` | 828177 | 24/24 | play frames movers |
| `take_column` | 8281A7 | 26/26 | play frames movers |
| `free_column` | 828347 | 18/18 | play frames movers |
| `loop_lift_register` | 82866A | 53/53 | play frames movers |
| `shaft_register` | 8286C7 | 38/38 | play frames movers |
| `shutter_register` | 828CBC | 30/30 | play frames movers |
| `pillar_register` | 828E4A | 46/46 | play frames movers |
| `wave_register` | 8290AB | 19/19 | play frames movers |
| `bridge_register` | 8292E8 | 49/49 | play frames movers |
| `bridge_register` | 828177 | 24/24 | play frames movers |
| `firm_bridge_register` | 8292BB | 7/7 | play frames movers |
| `breakable_bridge_register` | 8292CB | 14/14 | play frames movers |
| `falling_floor_register` | 829AF1 | 8/8 | movers |
| `surface_deadly` | 828599 | 5/5 | play frames fuzz movers |
| `surface_ice` | 8285A4 | 5/5 | play frames fuzz movers |
| `surface_deadly_no_hook` | 8285AF | 5/5 | play frames fuzz movers |
| `surface_wet` | 829E57 | 5/5 | frames movers |
| `conveyor_right` | 8285BA | 5/5 | play frames movers |
| `conveyor_left` | 8285C5 | 5/5 | frames movers |
| `conveyor_fast` | 8285D0 | 5/5 | frames movers |
| `conveyor_deadly` | 8285DB | 8/8 | frames movers |
| `conveyor_update` | 8285EE | 31/45 | play frames movers |
| `surface_shift_update` | 8280F3 | 30/30 | play frames movers |
| `stamp_wide` | 828884 | 65/65 | play frames movers |
| `erase_wide` | 828902 | 42/42 | play frames movers |
| `stamp_block` | 828957 | 74/75 | play frames movers |
| `stamp_block` | 82895E | 2/2 | play frames movers |
| `erase_block` | 8289E7 | 27/27 | play frames movers |
| `erase_block` | 8289EE | 2/2 | play frames movers |
| `loop_lift_place` | 828755 | 7/7 | frames movers |
| `loop_lift_place` | 828766 | 32/32 | play frames movers |
| `loop_lift_stamp` | 8287FB | 27/27 | play frames movers |
| `loop_lift_up` | 828799 | 25/25 | play frames movers |
| `loop_lift_down` | 8287CD | 21/21 | play frames movers |
| `pull_from_sines` | 8282C4 | 31/31 | frames fuzz movers |
| `line_pull_on` | 82821F | 78/78 | play frames fuzz movers |
| `girl_line_pull` | 828309 | 26/26 | play frames movers |
| `girl_is_squashed` | 828B3B | 27/27 | play frames movers |
| `lift_erase` | 828C82 | 30/30 | play frames movers |
| `lift_stamp` | 828C48 | 23/30 | play frames movers |
| `counterweight_move` | 828B72 | 103/103 | play frames movers |
| `counterweight_update` | 828A87 | 38/38 | play frames movers |
| `counterweight_update` | 828ADB | 43/43 | play frames movers |
| `counterweight_rising` | 828A70 | 6/6 | play frames movers |
| `counterweight_level` | 828A7E | 4/4 | movers |
| `counterweight_sinking` | 828ADB | 43/43 | play frames movers |
| `counterweight_init` | 828A32 | 5/5 | play frames movers |
| `counterweight_init_deadly` | 828A1D | 9/9 | frames movers |
| `counterweight_place` | 828A3C | 32/32 | play frames movers |
| `shutter_wanted` | 828D56 | 109/109 | play frames movers |
| `shutter_update` | 828CF9 | 36/36 | play frames movers |
| `pillar_init` | 828E2D | 8/8 | frames movers |
| `pillar_place` | 828E3E | 5/5 | frames movers |
| `pillar_place` | 828EF0 | 0/25 | cannot be reached, see below |
| `pillar_place` | 828F5A | 0/1 | cannot be reached, see below |
| `floor_pillar_place` | 828F87 | 6/6 | frames movers |
| `pillar_move` | 829013 | 71/71 | play frames movers |
| `pillar_update` | 828EA1 | 33/71 | play frames movers |
| `pillar_update` | 828FAF | 33/43 | play frames movers |
| `redraw_cells` | 8283FF | 112/112 | play frames fuzz movers playermove |
| `wave_init` | 82908C | 13/13 | play frames movers |
| `wave_row_update` | 829178 | 119/119 | play frames movers |
| `wave_upright` | 829131 | 36/36 | play frames movers |
| `wave_hanging` | 829138 | 2/2 | play frames movers |
| `blank_cells` | 8284C2 | 108/108 | fuzz movers |
| `bridge_tear` | 8296E2 | 38/39 | frames movers |
| `plank_with_hook` | 82968F | 46/46 | play frames movers |
| `bridge_loads` | 829532 | 176/176 | play frames movers |
| `bridge_swing` | 8293E3 | 177/177 | play frames movers |
| `bridge_break` | 829725 | 92/92 | frames movers |
| `loose_chain_pull` | 829A0E | 113/113 | movers |
| `loose_planks_update` | 8297D9 | 294/294 | frames movers |
| `bridge_update` | 829391 | 59/59 | play frames movers |
| `bridges_update` | 829335 | 24/24 | play frames movers |
| `girl_on_span` | 8283B2 | 40/40 | movers |
| `falling_floor_step` | 829B52 | 169/169 | movers |
| `falling_floor_update` | 829B0A | 2/2 | movers |
| `falling_floor_update` | 829B03 | 38/38 | movers |
| `crumbling_floor_place` | 829C84 | 24/24 | movers |
| `block_touch` | 829E19 | 34/34 | movers |
| `crumbling_floor_step` | 829CFB | 149/149 | movers |
| `crumbling_floor_update` | 829CAF | 2/2 | movers |
| `crumbling_floor_update` | 829CA8 | 40/40 | movers |
| `boss_exit_update` | 82A382 | 33/33 | play frames movers |
| `loop_lift_draw` | 82A3FC | 30/30 | play frames movers |
| `loop_lift_draw` | 82A3C3 | 32/32 | frames movers |
| `lift_draw` | 82A484 | 28/28 | play frames movers |
| `pillar_draw` | 82A6A0 | 47/47 | play frames movers |
| `pillar_draw` | 82A6F8 | 53/54 | play frames movers |
| `planks_draw` | 82A5A8 | 36/36 | play frames movers |
| `planks_draw` | 82A659 | 38/38 | movers |
| `loose_planks_draw` | 82A5EB | 39/39 | frames movers |
| `loop_lift_init_96` | 82870A | 7/7 | frames movers |
| `loop_lift_init_384` | 828719 | 7/7 | frames movers |
| `loop_lift_init_128` | 828728 | 7/7 | play frames movers |
| `loop_lift_init_128` | 828737 | 7/7 | play frames fuzz movers |
| `loop_lift_init_160` | 828746 | 7/7 | frames movers |
| `bridge_init` | 8292B8 | 1/1 | frames movers |
| `bridge_init` | 828584 | 7/7 | play frames movers |
| `movers_init` | 828037 | 47/47 | play frames fuzz movers |
| `movers_register` | 828593 | 4/4 | play frames movers |
| `movers_register` | 80B03A | 39/39 | frames |
| `movers_place` | 828097 | 24/24 | play frames movers |
| `movers_update` | 8280C5 | 25/25 | play frames movers |
| `movers_draw` | 828132 | 24/24 | play frames movers |

Parts of the above, without an address of their own: `owned`, `asr`, `clamp`, `descriptor`, `clear_shaft`, `loop_lift_place_deadly`, `line_tension`, `downward`, `girl_stands_on`, `pillar_from_ceiling`, `pillar_from_floor`, `upload_cells`, `wave_update`, `cell_left`, `cell_top`, `plank_under`, `hook_to_plank`, `to_link_length`, `block_with_node`, `pulled_hard`, `block_fall`, `mover_picture`, `screen_x`, `screen_y`, `loop_lift_draw_plain`, `loop_lift_draw_deadly`, `ceiling_pillar_draw`, `floor_pillar_draw`, `bridges_draw`, `firm_bridges_draw`, `breakable_bridges_draw`, `sprite_floors_draw`, `tile_floors_draw`, `tile_blocks_draw`, `lift_slow`, `falling_tiles_update`, `falling_sprites_update`, `crumbling_tiles_update`, `crumbling_sprites_update`, `mover_class`, `class_in`.

### c/objects.c

| function | ROM | compared | by |
|---|---|---|---|
| `object_pool_clear` | 819A88 | 13/13 | play frames fuzz |
| `object_pool_update` | 819AA0 | 21/21 | play frames fuzz |
| `object_release_slot` | 819C22 | 14/14 | play frames fuzz |
| `object_remove` | 819BF7 | 15/15 | play frames fuzz |
| `object_to_puff` | 81A0A7 | 18/18 | play frames fuzz |
| `touches_girl` | 819B4E | 44/44 | play frames fuzz |
| `object_catch` | 819BD7 | 11/11 | frames fuzz |
| `object_update` | 819AC3 | 21/21 | play frames fuzz |
| `object_finish` | 819AEF | 51/51 | play frames fuzz |
| `object_dizzy_sound` | 819D45 | 15/15 | play frames fuzz |
| `object_reel_in` | 819C9E | 86/87 | play frames fuzz |
| `object_pulled` | 819DAA | 149/150 | play frames fuzz |
| `object_dizzy` | 819C70 | 20/20 | play frames fuzz |
| `object_shake_off` | 819C5C | 10/10 | play frames fuzz |
| `object_friction` | 819F12 | 61/61 | play frames fuzz |
| `object_gravity` | 819F90 | 10/10 | play frames fuzz |
| `object_wall_gravity` | 819FA6 | 17/17 | play frames fuzz |
| `object_drift` | 819FCD | 10/10 | play frames fuzz |
| `object_stop_at` | 81A018 | 11/11 | play frames fuzz |
| `object_land` | 819FFB | 13/13 | play frames fuzz |
| `object_step` | 819FF3 | 4/4 | play frames fuzz |
| `object_fall` | 819FDE | 9/9 | play frames fuzz |
| `body_drift` | 81972B | 91/91 | play frames fuzz |
| `body_move_as_point` | 819748 | 4/4 | play frames fuzz |
| `puff_update` | 81A033 | 53/53 | play frames fuzz |
| `splash_update` | 81A0D0 | 14/14 | play frames fuzz |
| `spawn_reset` | 81CB6D | 38/38 | play frames fuzz |
| `spawn_noise` | 81CBBF | 11/11 | play frames fuzz |
| `spawn_update` | 81CBD0 | 71/71 | play frames fuzz |
| `spawn_find_place` | 81CD23 | 103/103 | play frames fuzz |
| `object_allocate` | 81CCB4 | 46/46 | play frames fuzz playermove |
| `face_girl_at_birth` | 81CE88 | 11/11 | frames fuzz |
| `appear_tall` | 81CE49 | 31/31 | play frames fuzz |
| `appear_small` | 81CEC1 | 29/29 | play frames fuzz |
| `object_create` | 81CC76 | 11/11 | play frames fuzz playermove |
| `object_create` | 81CC72 | 2/2 | frames fuzz playermove |
| `object_create_child` | 81CC8A | 20/20 | play frames fuzz |
| `object_place_common` | 81CEFD | 52/52 | play frames fuzz leftovers |
| `object_place_marker` | 81CF66 | 13/13 | play frames leftovers |
| `object_place_marker` | 81D168 | 1/1 | play frames leftovers |

Parts of the above, without an address of their own: `object_call`, `object_move`, `object_begin`, `object_be_born`.

### c/pathmovers.c

| function | ROM | compared | by |
|---|---|---|---|
| `look_around` | 829ED6 | 139/140 | movers |
| `take_marker` | 829FEB | 61/61 | movers |
| `paths_register` | 829E62 | 51/51 | movers |
| `paths_place` | 82A075 | 25/25 | movers |
| `column_start` | 82A147 | 31/34 | movers |
| `walker_step` | 82A0D3 | 59/59 | movers |
| `paths_update` | 82A0A3 | 28/28 | movers |
| `column_grow` | 82A24F | 150/150 | movers |
| `growing_columns_update` | 82A185 | 39/39 | movers |

Parts of the above, without an address of their own: `kind_speed`, `kind_highest`, `kind_delay`, `kind_searches_up`, `step_kind`, `read_path`.

### c/placements.c

| function | ROM | compared | by |
|---|---|---|---|

Parts of the above, without an address of their own: `object_place`.

### c/playermove.c

| function | ROM | compared | by |
|---|---|---|---|
| `player_init` | 8090AF | 61/61 | play frames playermove |
| `player_store_pixels` | 809E43 | 19/19 | play frames fuzz playermove |
| `begin_death` | 8091AB | 17/17 | play frames fuzz playermove |
| `player_touch_deadly` | 80914E | 13/13 | play frames fuzz playermove |
| `fall_out` | 809170 | 5/5 | frames |
| `crushed` | 80917E | 17/17 | fuzz playermove |
| `player_knock_down` | 8091D4 | 26/26 | play frames fuzz playermove |
| `player_stun` | 809241 | 20/20 | frames fuzz playermove |
| `knockdown_step` | 809752 | 51/51 | play frames fuzz playermove |
| `knockdown_pose` | 809DBD | 30/30 | play frames fuzz playermove |
| `check_splash` | 81D3A8 | 27/27 | play frames fuzz playermove |
| `finish` | 809E00 | 29/29 | play frames fuzz playermove |
| `ladder_top_distance` | 8093A2 | 39/39 | play frames fuzz playermove |
| `ladder_pose` | 80936E | 33/33 | play frames fuzz playermove |
| `ladder_leave` | 8093FA | 61/61 | play frames fuzz playermove |
| `ladder_step` | 8092C2 | 85/85 | play frames fuzz playermove |
| `take_ladder_or_door` | 809276 | 34/34 | frames fuzz playermove |
| `try_ladder_or_door` | 8097C6 | 112/112 | play frames fuzz playermove |
| `ledge_leave` | 80967E | 17/17 | frames fuzz playermove |
| `ledge_blocked` | 809666 | 8/8 | fuzz playermove |
| `ledge_step` | 809521 | 163/163 | play frames fuzz playermove |
| `try_ledge` | 809CC4 | 125/125 | play frames fuzz playermove |
| `slope_push` | 809EE0 | 40/40 | play frames fuzz playermove |
| `steer_in_air` | 80984D | 72/72 | play frames fuzz playermove |
| `walk` | 8098E9 | 282/282 | play frames fuzz playermove |
| `on_ground` | 809BD2 | 59/59 | play frames fuzz playermove |
| `move_and_collide` | 809B69 | 88/88 | play frames fuzz playermove |
| `player_update` | 80972F | 15/15 | play frames fuzz playermove |

Parts of the above, without an address of their own: `towards_zero`, `clamp`, `map_pixel_y`, `room_id`, `untouchable`, `drop_line`, `sliding`, `ladder_tile`, `ledge_drop`, `ledge_move`, `downhill`, `slippery`, `face`.

### c/replay.c

| function | ROM | compared | by |
|---|---|---|---|
| `ring_reset` | 82C3BD | 8/8 | play frames fuzz replay leftovers playermove |
| `ring_drop_oldest` | 82C4A5 | 21/21 | frames fuzz replay leftovers playermove |
| `ring_drop_oldest` | 82C4A1 | 2/2 | frames fuzz replay leftovers playermove |
| `ring_start_take` | 82C4D9 | 32/32 | play frames fuzz replay leftovers |
| `take_begin` | 82C43E | 45/47 | play frames fuzz replay |
| `take_begin_recording` | 82C5BC | 28/28 | play frames fuzz replay |
| `take_cleared` | 82C51F | 26/26 | play frames fuzz replay leftovers |
| `take_missed` | 82C53D | 9/9 | play frames fuzz replay |
| `take_mark_new_game` | 82C57A | 30/30 | play frames fuzz replay |
| `take_count` | 82C334 | 22/23 | play frames fuzz replay menu |
| `take_find` | 82C366 | 47/47 | frames replay menu |
| `ring_is_valid` | 82C155 | 73/73 | replay |
| `sram_unlock` | 82C2BA | 5/5 | frames replay menu |
| `sram_seal` | 82C2C5 | 17/17 | frames replay menu |
| `sram_seal` | 82C2EB | 12/12 | frames replay menu |
| `sram_open` | 82C1E5 | 85/88 | frames replay menu |
| `sram_count` | 82C310 | 16/16 | frames replay menu |
| `sram_find` | 82C73E | 21/21 | frames replay menu |
| `sram_delete` | 82C6DB | 54/54 | frames replay menu |
| `sram_save` | 82C5FE | 96/96 | frames replay menu |
| `attract_pick` | 82AA9A | 54/57 | frames replay |
| `field_title_hide` | 82C7D1 | 8/8 | play frames fuzz replay |
| `field_title_show` | 82C7E3 | 42/42 | play frames fuzz replay |
| `camera_target` | 82C768 | 24/24 | play frames fuzz replay |
| `camera_pan_begin` | 82C83D | 122/122 | frames replay |
| `camera_pan_begin` | 82C838 | 2/2 | frames replay |
| `camera_pan_step` | 82C9E5 | 64/64 | play frames fuzz replay |
| `camera_to_scroll` | 82CA7E | 17/17 | play frames fuzz replay |
| `map_fill_row` | 80B3D6 | 43/43 | play frames fuzz replay |
| `field_intro_draw` | 82C98B | 13/13 | frames replay |
| `field_intro_draw` | 82C9BF | 18/18 | frames replay |
| `field_intro` | 82C838 | 2/2 | frames replay |
| `demo_build_map` | 82CB34 | 232/232 | frames replay |
| `demo_build_map` | 82CAA4 | 63/63 | frames replay |
| `demo_pad` | 82CD66 | 22/22 | play frames fuzz replay |
| `tutorial_show` | 82CAA4 | 63/63 | frames replay |
| `palette_fade_row` | 82CF98 | 36/36 | frames replay |
| `palette_fade_row` | 82CF8C | 7/7 | frames |
| `ending_fade` | 82CF8C | 7/7 | frames |
| `staff_roll_begin` | 82CFE0 | 32/32 | frames replay |
| `glyph_slot_tile` | 82D490 | 16/16 | frames replay |
| `staff_roll_line` | 82D298 | 238/238 | frames replay |
| `staff_roll_frame` | 82D02B | 89/89 | frames replay |
| `game_over_background` | 82DDAD | 34/34 | frames replay |
| `game_over_load` | 82DCD7 | 86/86 | frames replay |
| `game_over_screen` | 82DC3A | 61/61 | frames replay |
| `logo_screen` | 82D9BD | 101/101 | frames replay |

Parts of the above, without an address of their own: `ring_add`, `would_hit_oldest`, `take_finish`, `ring_close_open_take` ($82C3D6: called by nothing, so not in the disassembly; `check_replay.py ring` compares it), `sram_sum`, `sram_link_to`, `clamp_camera`, `panning`, `draw_everything`, `skip_pressed`, `vram_copy`, `vram_clear`, `slot_holds`, `copy_glyph`, `glyph_slot`.

### c/replaymenu.c

| function | ROM | compared | by |
|---|---|---|---|
| `menu_upload` | 82ADDF | 37/37 | play frames fuzz movers menu |
| `menu_frame` | 82AD8F | 30/30 | frames movers menu |
| `menu_new_keys` | 82ADD3 | 5/5 | play frames fuzz movers menu |
| `menu_clear_next` | 82AEF6 | 8/8 | play frames fuzz movers menu |
| `box_draw` | 82AE4F | 88/88 | play frames movers menu |
| `box_open` | 82AF07 | 144/144 | frames movers menu |
| `narrow` | 82B00A | 14/14 | frames movers menu |
| `narrow` | 82B022 | 16/16 | frames movers menu |
| `width_over_height` | 82AFFB | 7/7 | frames movers menu |
| `box_close` | 82B03E | 95/97 | frames movers menu |
| `menu_scroll_in` | 82B113 | 42/42 | frames movers menu |
| `menu_scroll_out` | 82B167 | 26/26 | frames movers menu |
| `text_number4` | 82B275 | 40/40 | frames movers menu |
| `text_number2` | 82B2C0 | 25/25 | frames movers menu |
| `text_print` | 82B1A2 | 102/102 | play frames fuzz movers menu |
| `message_box` | 82B303 | 4/4 | frames movers menu |
| `message_box` | 82B30B | 3/3 | frames movers menu |
| `message_box` | 82B2FB | 83/83 | frames movers menu |
| `list_draw` | 82B4B8 | 67/67 | frames movers menu |
| `list_choose` | 82B3F8 | 73/73 | frames movers menu |
| `list_choose` | 82B3EA | 6/6 | frames menu |
| `list_restore` | 82B52B | 10/10 | frames movers menu |
| `list_usual_place` | 82B3EA | 6/6 | frames menu |
| `list_usual_place` | 82B4AA | 6/6 | frames menu |
| `main_page_row` | 82B566 | 10/10 | frames movers menu |
| `main_page_list` | 82B58A | 11/11 | frames movers menu |
| `main_page_draw` | 82B53D | 14/14 | frames movers menu |
| `main_page_run` | 82B5A7 | 23/23 | frames movers menu |
| `stop_page_row` | 82B60E | 5/5 | frames menu |
| `stop_page_list` | 82B619 | 10/10 | frames menu |
| `stop_page_draw` | 82B5EE | 11/11 | frames menu |
| `stop_page_run` | 82B635 | 23/23 | frames menu |
| `recording_text` | 82B6C0 | 20/20 | frames menu |
| `file_text` | 82B793 | 13/13 | frames menu |
| `print_free` | 82B3A5 | 23/23 | frames menu |
| `print_free` | 82B3DB | 6/6 | frames menu |
| `recent_text` | 82B6A5 | 13/13 | frames menu |
| `recent_row` | 82B6A2 | 4/4 | frames menu |
| `recent_page_list` | 82B6F7 | 5/5 | frames menu |
| `recent_page_draw` | 82B675 | 14/14 | frames menu |
| `recent_page_show` | 82B704 | 8/8 | frames menu |
| `recent_page_choose` | 82B71E | 8/8 | frames menu |
| `saved_text` | 82B76B | 24/24 | frames menu |
| `saved_text` | 82BA8E | 37/37 | frames menu |
| `saved_text` | 82BD2A | 36/36 | frames menu |
| `saved_row` | 82B76B | 24/24 | frames menu |
| `saved_page_list` | 82B7C4 | 6/6 | frames menu |
| `saved_page_draw` | 82B730 | 14/14 | frames menu |
| `saved_page_show` | 82B7D2 | 8/8 | frames menu |
| `saved_page_choose` | 82B7EC | 17/17 | frames menu |
| `name_cursor_unpack` | 82B8BA | 20/20 | frames menu |
| `name_cursor_unpack` | 82BA0D | 17/17 | frames menu |
| `name_line_draw` | 82B817 | 19/19 | frames menu |
| `keys_draw` | 82B86D | 33/33 | frames menu |
| `name_page_draw` | 82B84A | 12/12 | frames menu |
| `name_page_show` | 82B8E4 | 5/5 | frames menu |
| `key_code` | 82BA2A | 36/36 | frames menu |
| `name_entry` | 82B8F3 | 124/124 | frames menu |
| `say_no_files` | 82BC1E | 6/6 | frames menu |
| `command_replay` | 82BA76 | 14/14 | frames menu |
| `propose_name` | 82BB60 | 28/28 | frames menu |
| `name_and_save` | 82BB9F | 56/56 | frames menu |
| `command_save` | 82BB1D | 44/44 | frames menu |
| `rename_file` | 82BC81 | 59/59 | frames menu |
| `command_rename` | 82BC35 | 29/29 | frames menu |
| `command_delete` | 82BD12 | 14/14 | frames menu |
| `hide_front_sprites` | 82AB42 | 20/20 | frames menu |
| `hide_front_sprites` | 82AB66 | 1/1 | frames menu |
| `darken_screen` | 82AB6A | 26/26 | frames menu |
| `darken_screen` | 82ABAC | 1/1 | frames menu |
| `menu_screen_open` | 82ABAE | 53/53 | frames menu |
| `menu_screen_open` | 82AC3B | 26/26 | frames menu |
| `menu_screen_close` | 82AC85 | 72/72 | frames menu |
| `menu_screen_close` | 82AD39 | 13/13 | frames menu |
| `menu_run` | 82AB2A | 10/10 | frames menu |
| `page_on_title` | 82AD77 | 6/6 | frames menu |
| `page_in_game` | 82AD5B | 10/10 | frames menu |
| `replay_menu_screen` | 82AB1E | 3/3 | frames menu |
| `replay_save_menu` | 82AB25 | 2/2 | frames menu |
| `replay_menu_in_replay` | 82AB17 | 3/3 | frames menu |
| `replay_menu_in_replay` | 82AD8A | 2/2 | frames menu |

Parts of the above, without an address of their own: `flatten`, `put`, `list_position`, `go_back_to`, `said_no`, `name_as_text`, `ring_free`, `name_cursor_pack`, `key_position`, `key_draw`, `name_cursor_move`, `key_press`, `take_data_length`, `menu_clear_screens`.

### c/scene.c

| function | ROM | compared | by |
|---|---|---|---|
| `line_pull_player` | 80A37C | 110/110 | play frames fuzz playermove |
| `draw_fluttering` | 80A457 | 50/50 | frames fuzz |
| `player_draw` | 80A4E1 | 290/290 | play frames fuzz |
| `exit_picture_tile` | 80A946 | 9/9 | play frames fuzz playermove |
| `save_door_picture` | 80A958 | 29/29 | play frames fuzz playermove |
| `show_animated_door` | 80A907 | 30/30 | play frames fuzz playermove |
| `exit_begin` | 80A7EA | 42/42 | play frames fuzz playermove |
| `exit_tick` | 80A84B | 82/82 | play frames fuzz playermove |
| `exit_clear_door` | 80A7B1 | 22/22 | play frames fuzz |
| `player_update_pixels` | 80AB07 | 20/20 | play frames fuzz playermove |
| `death_flutter` | 80AA32 | 67/67 | play frames fuzz playermove |
| `death_start_flutter` | 80AAD0 | 21/21 | frames fuzz playermove |
| `death_fall` | 80AB26 | 88/88 | play frames fuzz |
| `free_pixels` | 80AC84 | 23/23 | play fuzz playermove |
| `death_squash` | 80AC0A | 54/54 | play fuzz playermove |
| `death_tick` | 80AA00 | 23/23 | play frames fuzz playermove |
| `squash_picture` | 80ACAE | 188/188 | play fuzz playermove |
| `sink_tiles` | 80AF38 | 36/36 | frames |
| `sink_palettes` | 80AEE8 | 41/41 | frames |
| `field_load` | 80AF87 | 73/73 | play frames |
| `map_extend_edges` | 80B15B | 36/36 | play frames fuzz |
| `marker_door` | 80B08A | 21/21 | frames |
| `marker_start_or_enemy` | 80B0B7 | 67/67 | frames |
| `marker_start_or_enemy` | 80B0D0 | 7/7 | frames |
| `map_draw_screen` | 80B1EB | 53/53 | play frames fuzz |
| `camera_update` | 80B25B | 179/179 | play frames fuzz |
| `pen_new_sprite` | 80BCB7 | 107/107 | play frames fuzz |
| `line_raster` | 80B86E | 469/469 | play frames fuzz |
| `draw_hook` | 80B78C | 98/98 | play frames fuzz |
| `line_draw_enable` | 80B5ED | 4/4 | play frames fuzz |
| `line_draw` | 80B604 | 85/85 | play frames fuzz |
| `line_reset` | 80BE73 | 13/13 | play frames fuzz |
| `line_check_cut` | 80BFBB | 14/14 | play frames fuzz |
| `line_cast` | 80BEA2 | 115/115 | play frames fuzz |
| `line_frame` | 80BEA2 | 115/115 | play frames fuzz |

Parts of the above, without an address of their own: `swap`, `divide`, `screen_row`, `show_picture`, `aim_rod`, `choose_rod_pose`, `sink_to_set`, `sink_to_scenery`, `field_scan_markers`, `camera_axis`.

### c/smallbody.c

| function | ROM | compared | by |
|---|---|---|---|
| `small_body_blocked` | 8194FC | 193/208 | play frames fuzz |
| `small_body_move` | 819324 | 208/208 | play frames fuzz |
| `small_body_ground` | 819636 | 103/103 | play frames fuzz |
| `small_body_place` | 81930A | 11/11 | play frames fuzz |
| `point_move` | 8197CA | 164/164 | play frames fuzz |

Parts of the above, without an address of their own: `pixel`, `lowest_bit`, `highest_bit`, `magnitude`, `overlap`, `settle`, `clamp_to_field`, `free_above`, `free_below`.

### c/sound.c

| function | ROM | compared | by |
|---|---|---|---|
| `sound_rom_addr` | 9D87C9 | 18/28 | play frames fuzz replay |
| `load` | 9D8236 | 613/676 | play frames replay |
| `sound_command` | 9D80DA | 46/46 | play frames replay |
| `sound_command` | 9D8004 | 2/2 | frames replay |
| `sound_init` | 9D8008 | 99/99 | frames replay |
| `sound_init` | 9D8000 | 2/2 | frames |

Parts of the above, without an address of their own: `data8`, `data16`, `data24`, `apu_wait`, `send`, `send_next`, `send_next_nonzero`, `send_word`, `ports_clear`, `use_set`, `keep_samples`, `send_missing_samples`, `music_control`.

### c/terrain.c

| function | ROM | compared | by |
|---|---|---|---|
| `random_next` | 81D346 | 14/14 | play frames fuzz leftovers |
| `terrain_probe` | 818858 | 42/42 | play frames fuzz playermove |
| `terrain_solid_at` | 818858 | 42/42 | play frames fuzz playermove |
| `terrain_solid_at` | 818800 | 45/45 | play frames fuzz movers playermove |
| `terrain_id_at` | 8188A6 | 23/23 | play frames fuzz |
| `terrain_probe_sub` | 8188CF | 47/47 | play frames fuzz playermove |
| `terrain_row_solid` | 818924 | 71/71 | play fuzz leftovers playermove |
| `terrain_rows_across` | 81906F | 52/52 | play frames fuzz movers playermove |
| `body_blocked` | 8189C0 | 184/184 | play frames fuzz playermove |
| `body_move` | 818B82 | 614/620 | play frames fuzz movers playermove |
| `body_place` | 818B6C | 10/10 | play frames fuzz playermove |
| `terrain_id_for_line` | 80DDE9 | 662/662 | play frames fuzz |
| `terrain_id_for_line` | 80E283 | 1/1 | frames fuzz |
| `terrain_id_for_line` | 80E29E | 41/41 | play frames fuzz |
| `terrain_id_for_line` | 80E300 | 30/30 | play frames fuzz |

Parts of the above, without an address of their own: `probe`, `clamp_to_field`, `field_tile`, `pixel`, `columns_of`, `lowest_bit`, `highest_bit`, `distance`, `top_row`, `free_row_below`, `slope_bits`, `ground_under`, `gap_under_middle`, `push_out_sideways`, `fit_vertically`.

### c/view.c

| function | ROM | compared | by |
|---|---|---|---|

Parts of the above, without an address of their own: `view_begin`, `view_piece`, `view_slot`.

## ROM code that is no C function of its own

Jump targets, data mixed with code and code that the C has inside another function.

| ROM | name | compared | by |
|---|---|---|---|
| 8084DF | PpuInit | 10/10 | frames |
| 8089E9 | MusicFadeOutSlow | 6/6 | frames |
| 808A04 | CallNearBank80 | 9/9 | frames menu |
| 808CFD | WaitForDivision | 3/3 | play frames fuzz movers leftovers playermove |
| 8096FA | PlayerLedgeMove | 27/27 | play frames fuzz playermove |
| 80AEBE | LoadSinkScenery | 9/9 | frames |
| 80AED3 | LoadSinkSet | 9/9 | frames |
| 80B156 | MarkerStartOrEnemyRight | 3/3 | frames |
| 80B8D9 | LineFirstStripe | 63/63 | play frames fuzz |
| 80B944 | LineNextStripe | 30/30 | play frames fuzz |
| 80BC8A | LineNextColumn | 22/22 | play frames fuzz |
| 80CCA1 | FollowSlopeRightEnds | 19/19 | frames fuzz |
| 80CD95 | FollowSlopeLeftEnds | 19/19 | frames fuzz |
| 80E602 | WaterStill | 1/1 | play frames fuzz |
| 80FFA1 | NativeNMI | 1/1 | frames |
| 80FFA5 | Reset | 4/4 | frames |
| 80FFAC | NativeIRQ | 1/1 | frames |
| 819C1C | ObjectReleaseOwnSlot | 3/3 | play frames fuzz |
| 819C3F | ObjectHooked | 13/13 | frames fuzz |
| 819D64 | ObjectOnHook | 29/29 | frames fuzz |
| 819EDD | ObjectClampSpeed | 21/21 | play frames fuzz |
| 81B26A | ObjectBrakeY | 15/15 | play frames fuzz |
| 81B484 | AnemoneAimUp | 15/15 | frames fuzz |
| 81B4A0 | AnemoneAimWall | 21/21 | frames fuzz |
| 81B4E7 | AnemoneMoveFloor | 5/5 | play frames fuzz |
| 81B4F1 | AnemoneMoveWall | 11/11 | fuzz |
| 81B99B | TadpoleAirPicture | 6/6 | play frames fuzz |
| 81C285 | ObjectFaceGirl | 9/9 | fuzz |
| 81CA22 | FishSteerLeader | 8/8 | fuzz |
| 81CA35 | FishSteerFollow | 8/8 | frames fuzz |
| 81CA48 | FishSteerAlone | 7/7 | play frames fuzz |
| 81CB4D | FishDirectionToGirl | 1/1 | frames fuzz |
| 81CB50 | FishDirectionTo | 18/18 | frames fuzz |
| 81CD0E | BirthAtParent | 10/10 | play frames fuzz |
| 81CDEE | SpawnFindPlace | 2/2 | play frames fuzz |
| 81CDF0 | AppearPuff | 21/21 | play frames fuzz |
| 81CE17 | AppearWalkerOnce | 6/6 | play frames fuzz |
| 81CE23 | BirthOnce | 6/6 | play frames fuzz |
| 81CE2F | AppearWalkerTwice | 6/6 | play frames fuzz |
| 81CE3B | BirthTwice | 6/6 | frames fuzz |
| 81CEA0 | AppearScallop | 9/9 | play frames fuzz |
| 81CEB3 | AppearSmallCrawler | 6/6 | frames fuzz |
| 81CF81 | PlaceExtraLife | 13/13 | play frames leftovers |
| 81CF9C | BirthExtraLife | 11/11 | fuzz |
| 81CFB2 | PlaceFish | 8/8 | play frames leftovers |
| 81CFC3 | PlaceScallop | 11/11 | leftovers |
| 81CFDB | PlaceSnail | 8/8 | play frames leftovers |
| 81CFEC | AppearFrogBucket | 11/11 | fuzz |
| 81D004 | PlaceBucketA | 24/24 | play frames leftovers |
| 81D03B | PlaceBucketB | 24/24 | play frames leftovers |
| 81D068 | PlaceBlowfish | 5/5 | leftovers |
| 81D073 | PlaceTinyFish | 4/4 | play frames leftovers |
| 81D07C | PlaceBigFish | 16/16 | play frames leftovers |
| 81D09D | PlaceOctopus | 12/12 | play frames leftovers |
| 81D0B8 | PlaceWallOctopus | 10/10 | play frames leftovers |
| 81D0CE | PlaceWallAnemone | 4/4 | leftovers |
| 81D0D8 | PlaceAnemone | 15/15 | play frames leftovers |
| 81D0FA | PlaceCatfish | 8/8 | leftovers |
| 81D10B | PlaceGiantTadpole | 12/12 | play frames leftovers |
| 81D126 | PlaceGiantSeahorse | 11/11 | play frames leftovers |
| 81D13E | PlaceSeahorse | 5/5 | play frames leftovers |
| 81D149 | PlaceGiantCrab | 9/9 | play frames leftovers |
| 81D15E | PlaceInvisibleSpawner | 4/4 | play frames leftovers |
| 81D37C | ObjectFindFree | 14/16 | play frames fuzz leftovers |
| 81D469 | ClassCannotBePlaced | 0/1 | see below |
| 81D46A | ClassCannotBeSpawned | 2/2 | fuzz |
| 81DA52 | EggTumble | 13/13 | play frames fuzz |
| 81E130 | ApproachVelocity | 10/10 | play frames fuzz |
| 81E144 | ApproachVelocityX | 11/11 | play frames fuzz |
| 81E9F7 | OamPairMasks | 2/2 | frames fuzz |
| 81E9F9 | ObjectStarsDraw | 9/9 | play frames fuzz |
| 828000 | CellToPosition | 2/2 | play frames fuzz |
| 8281DB | CellToScreen | 18/18 | play frames movers |
| 8281FA | MoverFirstPicture | 16/16 | play frames movers |
| 828363 | BridgeFreeEntry | 16/16 | play frames movers |
| 82837D | BridgePoolAlloc | 12/12 | play frames movers |
| 828395 | WaveRowsAlloc | 8/8 | play frames movers |
| 8283A7 | WaveRowsTrim | 5/5 | movers |
| 8283FB | func_8283FB | 2/2 | play frames fuzz playermove |
| 8284BE | func_8284BE | 2/2 | fuzz |
| 82882B | func_82882B | 10/10 | play frames movers |
| 828C37 | func_828C37 | 3/3 | play frames movers |
| 828C76 | func_828C76 | 0/2 | see below |
| 828CB0 | func_828CB0 | 2/2 | play frames movers |
| 828E24 | func_828E24 | 2/2 | play frames movers |
| 828F5B | func_828F5B | 24/24 | play frames movers |
| 828F96 | func_828F96 | 14/14 | frames movers |
| 829E15 | func_829E15 | 4/4 | movers |
| 82A17E | ColumnsInit | 4/4 | movers |
| 82A431 | func_82A431 | 19/19 | play frames movers |
| 82A454 | func_82A454 | 22/22 | play frames movers |
| 82A4B5 | func_82A4B5 | 0/30 | see below |
| 82A4EC | BridgesDraw | 20/20 | play frames movers |
| 82A50E | BreakableBridgesDraw | 35/36 | play frames movers |
| 82A554 | FallingFloorDraw | 23/23 | movers |
| 82A57D | FallingTilesDraw | 24/24 | movers |
| 82A630 | CrumblingTilesDraw | 23/23 | movers |
| 82A7DB | MoverNothing | 1/1 | play frames movers |
| 82B2EF | TextDigit | 6/6 | frames movers menu |
| 82B49C | ListCursorOffset | 11/11 | frames movers menu |
| 82D0E3 | StaffRollUpload | 36/36 | frames replay |
| 9D812A | SoundLoadSong | 16/16 | frames replay |
| 9D814E | SoundEffectSend | 14/14 | play frames replay |
| 9D8170 | SoundControl | 21/21 | play frames replay |
| 9D81B1 | SoundControlFade | 1/1 | frames replay |
| 9D81B4 | SoundControlOther | 1/1 | frames replay |
| 9D81B5 | SoundControlStereo | 2/2 | frames replay |
| 9D81B9 | SoundControlMono | 3/3 | frames replay |
| 9D81BF | SoundLoadEffects | 22/28 | play frames replay |
| 9D81F8 | SoundUseEffectSet | 8/8 | play frames replay |
| 9D8206 | SoundUseSongSet | 9/9 | frames replay |
| 9D8217 | SoundSwapSets | 16/16 | frames replay |

## Not compared, with the reason

| ROM | in | instructions | why |
|---|---|---|---|
| 808031-80803C | Boot | 4 | start after a reset with intact memory. The program always starts cold: a reset clears its memory |
| 80850F-808514 | TitleLoop | 3 | the replay menu never answers with bit 14 ($82BAE7 stores the recording's field and flags without it), "start in this field" was given up |
| 808872-808876 | ReplayMenu | 3 | the same: bit 14 of the menu's answer |
| 80C0AF-80C0B8 | LineCatchCorner | 4 | a corner whose platform the hook does not hold on is refused before the hook is put there; it would have to change its platform in that very frame |
| 80C0BB-80C0C7 | LineCatchCorner | 5 | $80C074 has just asked for the same flag (line cut by terrain) and taken it away |
| 80C60C-80C618 | LineHookedTrace | 5 | $80C5FA has just asked for the same flag (line cut by terrain) and taken it away |
| 80CEFB-80CEFB | FollowSlopeRight | 1 | the row table of shape 0 ($D23F) is all empty |
| 80CF82-80CF82 | FollowSlopeLeft | 1 | the row table of shape 0 ($D23F) is all empty |
| 818F47-818F47 | BodyMoveGap | 1 | bits 7 and 6 together: a slope is $90 or $60, and $818EE1 takes bit 7 away where there is a $60 and bit 6 where there is a $90 |
| 818F53-818F53 | BodyMoveGap | 1 | neither $80 nor $40, shifted by one bit and swapped, has bit 1 |
| 818FCB-818FCE | BodyMoveGap | 2 | only from $818F47 |
| 819046-819048 | BodyPushOutSideways | 2 | to be free on both sides the body's old place would have to be left of one point and right of another further right |
| 8194D4-8194E0 | SmallBodyMove | 7 | `(id & 7) + 3` is never negative |
| 819576-819584 | SmallBodyOverlap | 8 | `(id & 7) + 3` is never negative |
| 819CD6-819CD6 | ObjectReelIn | 1 | the timer starts at $200 ($819BDA) and at least 1 has been taken off |
| 819EAA-819EAA | ObjectPulled | 1 | a pulled creature moves at most 1.5 pixels per frame on each axis ($819DDF), the limit here is 16 |
| 81BA9B-81BAA1 | FrogletUpdate | 4 | `lda $08` instead of `$A8`: the word at $0008 is always 0, only $80BD31 writes it |
| 81BB06-81BB06 | FrogletUpdate | 1 | froglets move as a single point ($819748), which is pushed out of terrain but never crushed |
| 81D395-81D396 | ObjectFindFree | 2 | no free place for a creature of the field itself: the original then stops for good ($81CF00) |
| 81D469-81D469 | ClassCannotBePlaced | 1 | the draw routine of classes that no field places |
| 81E80F-81E810 | ObjectDraw | 2 | the sprite table is full: the original returns with `rts` from a routine called with `jsl` and crashes. The C stops drawing |
| 81E903-81E904 | DrawPieces | 2 | the sprite table is full, see $81E80F |
| 81EAFC-81EAFD | CritterDraw | 2 | the sprite table is full, see $81E80F |
| 81EB9D-81EB9E | OamPairMasks16 | 2 | the sprite table is full, see $81E80F |
| 82860C-828637 | BeltUpdate | 14 | a belt to the left has no update routine in its class record; the one to the right always has a positive speed |
| 8289E4-8289E4 | StampBlock5 | 1 | only the shutter uses this block, and it stops 17 pixels above the foot of its shaft |
| 828C76-828C81 | func_828C76 | 9 | called by nothing |
| 828EE0-828F5A | CeilingPillarUpdate | 64 | pillars drawn with map tiles: needs a value other than $FFFF in the mover's sixth word, which $828E45 always sets |
| 828FEE-829005 | FloorPillarUpdate | 10 | pillars drawn with map tiles, see $828EE0 |
| 8296FE-8296FE | BridgeTear | 1 | bit 15 of a bridge's third word is set for every bridge that can break ($8292CB) |
| 82A15F-82A161 | func_82A147 | 3 | a ninth column of class 36, which no field has |
| 82A4B5-82A4EB | func_82A4B5 | 30 | called by nothing |
| 82A553-82A553 | BreakableBridgesDraw | 1 | three breakable bridges in one field; with more than one the original hangs (docs/movers.md) |
| 82A70E-82A70E | FloorPillarDraw | 1 | a pillar in the floor never gets lower than its shaft ($828E43 with 1 in A) |
| 82AAA2-82AAA5 | AttractPick | 2 | only if the battery memory does not keep what is written to it |
| 82AAC0-82AAC0 | AttractPick | 1 | more than 252 recordings: 2 KiB hold about a hundred |
| 82B060-82B062 | BoxClose | 2 | a box higher than wide: there is none |
| 82C2B7-82C2B9 | SramOpen | 3 | only if the battery memory does not keep what is written to it |
| 82C364-82C364 | TakeCount | 1 | links of the recordings that lead in a circle; the original would crash (`jsr` to a routine that ends with `rtl`) |
| 82C45A-82C45E | TakeBegin | 2 | no recording left to drop: then the ring is empty and there was room |
| 9D81E3-9D81EA | SoundLoadEffects | 6 | all 16 samples of a list used: no list in the ROM is full |
| 9D8287-9D87C8 | SoundLoad | 63 | the data crosses into the next bank here, or a sample list is full: not with the ROM's data, of which every song has been loaded |
| 9D87EC-9D8801 | SoundRomAddress | 10 | table numbers from $160 on: there are not so many |
| 829FE0 | | 1 | the original stops here for good: its checks for mistakes in a field |

## Open

Nothing.

## Known differences

- **Scratch and stacks** are not compared: `$80-$FF` and the tasks' stacks, except where the original reads there what an earlier routine left. Those cases are in the C.
- **A bucket that is crushed on the hook in the very frame it throws** (field `34` only, where slot 1 is empty): the original takes the thrown thing from slot 1 and jumps into low RAM. The C makes an object of the empty class, which vanishes as a puff.
- **The birth routine `$CDF0`** takes its slot from what is left at `$82`. The C reads the same address, but not every routine before it leaves the same there. No field has a class that is born so (`check_leftovers.py birth_slots` goes through all of them).
- **A full sprite table**: the original crashes (`rts` from a `jsl` routine), the C stops drawing. 128 sprites are never reached in the recorded play.
- **`$8C-$8F` when the torn-off hook falls off the map**: in that one frame its picture is made from what earlier routines left there. The C keeps what moving and drawing the girl and the creatures leaves; not what the movers of bank `$82`, a breakable bridge drawn last and a few creatures (`$81AC4E`, `$81C3A9`, `$81C97D`, `$81E73A`) leave. Seen by no comparison of whole frames.
- **A line left without any segment** by terrain that changes while it is cast: the original overwrites all of low memory and is dead, the C has no line (`fuzz/line.c`).
- **A hook crushed in the frame it is cast below the map**: its angle depends on what is left at `$86`, which the C does not keep (docs/line.md).
- **Fields with mistakes** (too many movers, planks, enemies): the original stops for good at a `bcs *`; the C leaves out what does not fit.
