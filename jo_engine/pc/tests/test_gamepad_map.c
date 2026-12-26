/** @file test_gamepad_map.c
 *  @brief pc_gamepad_map.c and pc_window_map.c checked, without a gamepad or a window. Run by each build (Compiler/COMMON/jo_pc_build.sh)
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../pc_internal.h"

static int              failed = 0;
#define CHECK(X)        do { if (!(X)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #X); ++failed; } } while (0)

static pc_gamepad_held  held;

static unsigned short   stick(int x, int y)
{
    const pc_gamepad    pad = {.x = x, .y = y};

    return pc_gamepad_buttons(&pad, &held);
}

int                     main(void)
{
    int                 turns = 0;
    unsigned short      before = 0;

    /* The four ways, and the middle */
    CHECK(stick(0, 0) == 0);
    CHECK(stick(32767, 0) == PC_PAD_RIGHT);
    CHECK(stick(-32768, 0) == PC_PAD_LEFT);
    CHECK(stick(0, 32767) == PC_PAD_UP);
    CHECK(stick(0, -32768) == PC_PAD_DOWN);
    CHECK(stick(23170, 23170) == (PC_PAD_RIGHT | PC_PAD_UP));
    CHECK(stick(0, 0) == 0);

    /* A worn stick that rests off its middle does nothing */
    CHECK(stick(7000, -7000) == 0);

    /* A stick held on the edge, trembling: one press, not one each time it goes over */
    for (int i = 0; i < 100; ++i)
    {
        const unsigned short now = stick(-18000 + (i % 2 ? 1500 : -1500), 0);

        turns += (now & ~before & PC_PAD_LEFT) != 0;
        before = now;
    }
    CHECK(turns == 1);

    /* Let go, it springs past its middle: no press the other way */
    CHECK(stick(9000, 0) == 0);

    /* Pushed up (boost), up to 30 degrees off straight: no turn */
    for (int a = -30; a <= 30; ++a)
    {
        stick(0, 0);
        CHECK(stick((int)(32767 * sin(a * 3.14159265 / 180)), (int)(32767 * cos(a * 3.14159265 / 180))) == PC_PAD_UP);
    }

    /* Rolled round the edge, a step a degree: each way pressed once, never two opposite ones */
    stick(0, 0);
    before = 0;
    turns = 0;
    for (int a = 0; a < 360; ++a)
    {
        const unsigned short now = stick((int)(32767 * sin(a * 3.14159265 / 180)), (int)(32767 * cos(a * 3.14159265 / 180)));

        CHECK(now != 0);
        turns += (now & ~before & (PC_PAD_LEFT | PC_PAD_RIGHT)) != 0;
        before = now;
    }
    CHECK(turns == 2);

    /* The triggers: the same two thresholds */
    held = (pc_gamepad_held){0};
    CHECK(pc_gamepad_buttons(&(pc_gamepad){.left_trigger = 80}, &held) == 0);
    CHECK(pc_gamepad_buttons(&(pc_gamepad){.left_trigger = 120}, &held) == PC_PAD_L);
    CHECK(pc_gamepad_buttons(&(pc_gamepad){.left_trigger = 80}, &held) == PC_PAD_L);
    CHECK(pc_gamepad_buttons(&(pc_gamepad){.right_trigger = 255}, &held) == PC_PAD_R);

    /* The D-pad and the stick against each other: neither. The buttons go through */
    held = (pc_gamepad_held){0};
    CHECK(pc_gamepad_buttons(&(pc_gamepad){.buttons = PC_PAD_LEFT | PC_PAD_A, .x = 32767}, &held) == PC_PAD_A);
    CHECK(pc_pad_possible(PC_PAD_UP | PC_PAD_DOWN | PC_PAD_LEFT) == PC_PAD_LEFT);

    /* Who plays. A gamepad never pressed goes: nothing */
    pc_players p = {{{PC_KEYBOARD, 0, 0, 0}, {PC_KEYBOARD, 0, 0, 0}}, 0};
    pc_players_gone(&p, 0);
    CHECK(pc_players_there(&p, 0) && !pc_players_there(&p, 1));
    /* The one played goes, then is plugged back in */
    pc_players_pressed(&p, 1, PC_PAD_A);
    pc_players_gone(&p, 0);
    CHECK(pc_players_there(&p, 0));
    pc_players_gone(&p, 1);
    CHECK(!pc_players_there(&p, 0));
    pc_players_plugged(&p, 0);
    CHECK(pc_players_there(&p, 0) && p.player[0].who == 0);
    /* It goes, and the player takes the keyboard; a gamepad going then is a spare */
    pc_players_gone(&p, 0);
    CHECK(!pc_players_there(&p, 0));
    pc_players_pressed(&p, PC_KEYBOARD, PC_PAD_A);
    CHECK(pc_players_there(&p, 0));
    pc_players_gone(&p, 0);
    CHECK(pc_players_there(&p, 0));
    /* One player: any of them plays, all together; nothing pressed changes nothing */
    pc_players_read(&p);
    pc_players_pressed(&p, 2, PC_PAD_B);
    pc_players_pressed(&p, PC_KEYBOARD, PC_PAD_UP);
    pc_players_pressed(&p, 3, 0);
    CHECK(p.player[0].pressed == (PC_PAD_B | PC_PAD_UP) && p.player[0].who == PC_KEYBOARD);
    /* Two: the first keeps theirs; the first other one pressed joins; a third one does nothing */
    pc_players_pressed(&p, 2, PC_PAD_B);
    pc_players_count(&p, 2);
    CHECK(pc_players_there(&p, 0) && !pc_players_there(&p, 1));
    pc_players_read(&p);
    pc_players_pressed(&p, 0, PC_PAD_START);
    pc_players_pressed(&p, 2, PC_PAD_A);
    pc_players_pressed(&p, PC_KEYBOARD, PC_PAD_LEFT);
    CHECK(p.player[0].who == 2 && p.player[0].pressed == PC_PAD_A);
    CHECK(p.player[1].who == 0 && p.player[1].pressed == PC_PAD_START && pc_players_there(&p, 1));
    /* The second one's goes: the first one's buttons stay theirs, and the keyboard can take the place */
    pc_players_gone(&p, 0);
    CHECK(pc_players_there(&p, 0) && !pc_players_there(&p, 1));
    pc_players_pressed(&p, 2, PC_PAD_A);
    CHECK(!pc_players_there(&p, 1));
    pc_players_pressed(&p, PC_KEYBOARD, PC_PAD_A);
    CHECK(pc_players_there(&p, 1) && p.player[1].who == PC_KEYBOARD);
    /* Both gone, back the other way round: each gets their own */
    pc_players_count(&p, 1);
    pc_players_count(&p, 2);
    pc_players_pressed(&p, 0, PC_PAD_A);
    pc_players_gone(&p, 0);
    pc_players_gone(&p, 2);
    pc_players_plugged(&p, 0);
    pc_players_plugged(&p, 2);
    CHECK(p.player[0].who == 2 && p.player[1].who == 0 && pc_players_there(&p, 0) && pc_players_there(&p, 1));
    /* One again: the second one's gamepad plays too */
    pc_players_count(&p, 1);
    pc_players_read(&p);
    pc_players_pressed(&p, 0, PC_PAD_C);
    CHECK(p.player[0].pressed == PC_PAD_C && !pc_players_there(&p, 1));

    /* The motors: a buzz of 5 under a hit of 3. Each its own time, and the weaker hit asked meanwhile isn't played */
    /* The names on the screen: each button's own, in each set (two alike, and nobody could tell which to press) */
    static const unsigned short keys[9] = {PC_PAD_A, PC_PAD_B, PC_PAD_C, PC_PAD_X, PC_PAD_Y, PC_PAD_Z, PC_PAD_L, PC_PAD_R,
                                           PC_PAD_START};
    for (int n = PC_NAMES_SATURN; n <= PC_NAMES_L1_R1; ++n)
        for (int a = 0; a < 9; ++a)
        {
            CHECK(pc_key_name(keys[a], n)[0] != 0 && strlen(pc_key_name(keys[a], n)) <= 5);
            for (int b = 0; b < a; ++b)
                CHECK(strcmp(pc_key_name(keys[a], n), pc_key_name(keys[b], n)) != 0);
        }
    CHECK(strcmp(pc_key_name(PC_PAD_C, PC_NAMES_SATURN), "C") == 0);
    CHECK(strcmp(pc_key_name(PC_PAD_C, PC_NAMES_XBOX), "RB") == 0);
    CHECK(strcmp(pc_key_name(PC_PAD_Z, PC_NAMES_L1_R1), "L1") == 0);
    CHECK(strcmp(pc_key_name(PC_PAD_B, PC_NAMES_KEYBOARD), "S") == 0);
    CHECK(pc_key_name(PC_PAD_UP, PC_NAMES_XBOX)[0] == 0);

    pc_rumble r = {{0, 0}, {0, 0}};
    CHECK(pc_rumble_step(&r) == 0);
    pc_rumble_ask(&r, 0, 40, 5);
    pc_rumble_ask(&r, 300, 0, 3);
    CHECK(pc_rumble_step(&r) == (255 << 8 | 40));
    pc_rumble_ask(&r, 100, 0, 60);
    CHECK(pc_rumble_step(&r) == (255 << 8 | 40));
    CHECK(pc_rumble_step(&r) == (255 << 8 | 40));
    CHECK(pc_rumble_step(&r) == 40);
    /* The same one asked at each VBLANK goes on; 0 stops all */
    for (int i = 0; i < 10; ++i)
    {
        pc_rumble_ask(&r, 100, 100, 1);
        CHECK(pc_rumble_step(&r) == (100 << 8 | 100));
    }
    CHECK(pc_rumble_step(&r) == 0);
    pc_rumble_ask(&r, 200, 200, 100);
    pc_rumble_ask(&r, 0, 0, 0);
    CHECK(pc_rumble_step(&r) == 0);

    /* The picture in the window: the TV's shape, in the middle. A 1440p screen, a Steam Deck's, one on its side, none */
    pc_place w = pc_window_fit(2560, 1440);
    CHECK(w.x == 320 && w.y == 0 && w.width == 1920 && w.height == 1440);
    w = pc_window_fit(1280, 800);
    CHECK(w.x == 107 && w.y == 0 && w.width == 1066 && w.height == 800);
    w = pc_window_fit(1080, 1920);
    CHECK(w.x == 0 && w.y == 555 && w.width == 1080 && w.height == 810);
    w = pc_window_fit(960, 720);
    CHECK(w.x == 0 && w.y == 0 && w.width == 960 && w.height == 720);
    w = pc_window_fit(0, 0);
    CHECK(w.width == 0 && w.height == 0);

    /* Enter: START. With Alt, never, until it's let go and pressed again */
    _Bool used = 0;
    CHECK(pc_enter_is_start(1, 0, &used) && pc_enter_is_start(1, 0, &used));
    CHECK(!pc_enter_is_start(0, 1, &used));
    CHECK(!pc_enter_is_start(1, 1, &used));
    CHECK(!pc_enter_is_start(1, 0, &used));
    CHECK(!pc_enter_is_start(0, 0, &used));
    CHECK(pc_enter_is_start(1, 0, &used));

    printf("gamepad: %s\n", failed ? "FAILED" : "ok");
    return failed != 0;
}
