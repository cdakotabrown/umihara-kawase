/* run with --deps kernel,critters,playermove,terrain (not sound: its driver waits for the sound CPU to answer) */
#include "test.h"
#include "../hud.h"

/* title_apply_sound_mode ($80EDBA) has no test here: the sound driver clears its request before returning, and running it
 * needs the sound CPU's answers. */

TEST(0x80E820, score_add, "", { score_add(r->a); })
TEST(0x80E87E, hud_draw_number, "", { hud_draw_number(&wram[r->x], RAM_AT(u16, r->y)); })
TEST(0x80E8F4, lives_add, "1A04-1A07", { lives_add(); })      /* sound request: depends on the APU's port */
TEST(0x80E92A, hud_draw_lives, "", { hud_draw_lives(); })
TEST(0x80E97B, countdown_init, "", { countdown_init(); })
TEST(0x80E990, countdown_update, "1A04-1A07", { countdown_update(); })
TEST(0x80E9FF, hud_draw_time, "", { hud_draw_time(); })
TEST(0x80E49A, hud_tiles_load, "", { hud_tiles_load(); })
TEST(0x80E788, hud_text_init, "", { hud_text_init(); })
TEST(0x80E501, hdma_init, "0080-0081", { hdma_init(); })      /* $80: scratch */
/* scratch: $90 picture pointer. With $90 = 0 it waits a frame, so only the title's call can be compared whole */
TEST(0x80E3AB, backdrop_load_picture, "0090-0093", { backdrop_load_picture(RAM16(0x90) ? RAM16(0x90) | RAM8(0x92) << 16 : 0); })
TEST(0x80E5CB, water_effect_init, "0080-0081", { water_effect_init(); })
TEST(0x80E706, water_waves_init, "", { water_waves_init(); })
TEST(0x80E730, water_waves_update, "0080-0081", { water_waves_update(); })
TEST(0x80E5D8, water_update, "0080-0083", { water_update(); })
TEST(0x80E65C, water_line_set, "0080-0083", { water_line_set(); })
TEST(0x80EA7B, pause_text_show, "", { pause_text_show(); })
TEST(0x80EA8D, pause_text_hide, "", { pause_text_hide(); })
TEST(0x80EA95, pause_check, "", { pause_check(); })           /* the pause itself takes many frames: never compared */
TEST(0x80EC60, title_draw, "0080-0081,0090-0093", { title_draw(); })
TEST(0x80ED8B, vram_strings, "0090-0091", { vram_strings(r->dbr, r->y); })
TEST(0x80EDA9, title_sound_label, "", { r->y = title_sound_label(); r->check = CHECK_Y; })
TEST(0x80EF41, title_input, "1A04-1A07", { title_input(); })
TEST(0x80F023, title_stay_awake, "", { title_stay_awake(); })
