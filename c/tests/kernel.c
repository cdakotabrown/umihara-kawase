#include "test.h"
#include "../kernel.h"
/* $0080-$009F is the routines' shared scratch */
#define SCRATCH "0080-009F"
TEST(0x8083EC, vram_queue_flush, "", { vram_queue_flush(); })
TEST(0x808968, sound_effect, "", { sound_effect(r->a); })
TEST(0x808A42, oam_clear, "", { oam_clear(); })
TEST(0x808A99, vram_queue_reset, "", { vram_queue_reset(); })
/* the caller pushes the source bank before a jsl: it is at S+4 on entry */
TEST(0x808AA4, vram_queue_add, "", { vram_queue_add(wram[r->s + 4] << 16 | r->a, r->x, r->y); })
TEST(0x808B34, input_step, SCRATCH, { input_step(); })
TEST(0x808BC0, pads_find_presses, "", { pads_find_presses(); })
TEST(0x808BE7, recording_close, SCRATCH, { recording_close(); })
TEST(0x808C30, vector_length, SCRATCH, { r->a = vector_length(r->x, r->y); r->check = CHECK_A; })
TEST(0x808D00, angle_of, SCRATCH, { r->a = angle_of(r->x, r->y); r->check = CHECK_A; })
TEST(0x808F0C, sine, "", { r->a = sine(r->a); r->check = CHECK_A; })
TEST(0x808F18, sine_cosine, "", { SinCos v = sine_cosine(r->a); r->y = v.sin; r->x = v.cos; r->check = CHECK_X | CHECK_Y; })
TEST(0x809022, sprites_hide_all, "", { sprites_hide_all(); })
TEST(0x809036, sprites_begin, "", { sprites_begin(); })
TEST(0x809048, sprites_end, "", { sprites_end(); })
TEST(0x809071, stage_header, "", { r->x = r->x + stage_header(); r->check = CHECK_X; })
TEST(0x809084, stage_word, "", { r->a = stage_word(r->x); r->check = CHECK_A; })
TEST(0x809089, stage_word_of, "", { r->a = stage_word_of(r->a, r->x); r->check = CHECK_A; })
TEST(0x80909D, stage_number, "", { r->a = stage_number(); r->check = CHECK_A; })
TEST(0x8090A2, stage_number_of, "", { r->a = stage_number_of(r->a); r->check = CHECK_A; })
