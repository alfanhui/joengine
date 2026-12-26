/** @file pc_gamepad_map.c
 *  @brief A gamepad of today as the Saturn's pad: which button is which, and the stick as a D-pad
 *
 *  Nothing of Windows here: the same for any system, and tested without a gamepad (pc/tests/test_gamepad_map.c, run by
 *  the build).
 *
 *    Gamepad (names of the Xbox one)     Saturn
 *    D-pad, left stick                   D-pad
 *    A B X Y                             A B X Y
 *    right / left bumper                 C / Z      (the Saturn's third column)
 *    left / right trigger                L / R
 *    Menu                                START
 */
#include "pc_internal.h"

/* The same table, for the screen: "press C" means nothing to somebody holding a Steam Deck */
const char              *pc_key_name(const unsigned short key, const pc_names names)
{
    /* the Saturn's, the keyboard's (pc_window_keys()), an Xbox gamepad's, a Steam Deck's */
    static const struct { unsigned short key; const char *names[4]; } all[] = {
        {PC_PAD_A, {"A", "A", "A", "A"}}, {PC_PAD_B, {"B", "S", "B", "B"}}, {PC_PAD_C, {"C", "D", "RB", "R1"}},
        {PC_PAD_X, {"X", "Q", "X", "X"}}, {PC_PAD_Y, {"Y", "W", "Y", "Y"}}, {PC_PAD_Z, {"Z", "E", "LB", "L1"}},
        {PC_PAD_L, {"L", "1", "LT", "L2"}}, {PC_PAD_R, {"R", "3", "RT", "R2"}},
        {PC_PAD_START, {"START", "ENTER", "MENU", "MENU"}}};

    for (unsigned int i = 0; i < sizeof(all) / sizeof(all[0]); ++i)
        if (all[i].key == key)
            return all[i].names[names];
    return "";
}

/* The stick, and why it has two thresholds. A game sees a direction being pressed: in a game that turns 90 degrees a
   press, a stick held just at a single threshold trembles over it and turns twice. So a direction is pressed when the
   stick goes past ON, and released only when it comes back under OFF.
   ON is 0.55 of the way: pushed fully, a second direction joins in from 33 degrees off the first one. A thumb pushing up
   isn't exactly straight, and it mustn't turn. A stick let go springs a little past its middle: well under ON */
#define STICK_ON        18000       // of 32767
#define STICK_OFF       12500
/* The triggers are pulled, not pressed: the same */
#define TRIGGER_ON      100         // of 255
#define TRIGGER_OFF     60

static _Bool            past(const int value, const _Bool before, const int on, const int off)
{
    return value > (before ? off : on);
}

/* The buttons of the Saturn's pad that this gamepad holds down. held: its stick and triggers the time before, since a way is
   let go nearer the middle than it's pressed */
unsigned short          pc_gamepad_buttons(const pc_gamepad *const pad, pc_gamepad_held *const held)
{
    unsigned short      stick = 0;
    unsigned short      triggers = 0;

    if (past(pad->x, held->stick & PC_PAD_RIGHT, STICK_ON, STICK_OFF))
        stick |= PC_PAD_RIGHT;
    if (past(-pad->x, held->stick & PC_PAD_LEFT, STICK_ON, STICK_OFF))
        stick |= PC_PAD_LEFT;
    if (past(pad->y, held->stick & PC_PAD_UP, STICK_ON, STICK_OFF))
        stick |= PC_PAD_UP;
    if (past(-pad->y, held->stick & PC_PAD_DOWN, STICK_ON, STICK_OFF))
        stick |= PC_PAD_DOWN;
    if (past(pad->left_trigger, held->triggers & PC_PAD_L, TRIGGER_ON, TRIGGER_OFF))
        triggers |= PC_PAD_L;
    if (past(pad->right_trigger, held->triggers & PC_PAD_R, TRIGGER_ON, TRIGGER_OFF))
        triggers |= PC_PAD_R;
    held->stick = stick;
    held->triggers = triggers;
    return (pc_pad_possible((unsigned short)(pad->buttons | stick | triggers)));
}

/* The Saturn's D-pad is one piece of plastic: it can't be left and right at once, and a game needn't expect it. Here the
   D-pad and the stick, or two gamepads, can: neither then */
unsigned short          pc_pad_possible(unsigned short buttons)
{
    if ((buttons & (PC_PAD_LEFT | PC_PAD_RIGHT)) == (PC_PAD_LEFT | PC_PAD_RIGHT))
        buttons &= (unsigned short)~(PC_PAD_LEFT | PC_PAD_RIGHT);
    if ((buttons & (PC_PAD_UP | PC_PAD_DOWN)) == (PC_PAD_UP | PC_PAD_DOWN))
        buttons &= (unsigned short)~(PC_PAD_UP | PC_PAD_DOWN);
    return (buttons);
}

void                    pc_players_count(pc_players *p, int count)
{
    p->two = count > 1;
    if (!p->two)
        p->player[1] = (pc_player){PC_KEYBOARD, 0, 0, 0};
}

void                    pc_players_read(pc_players *p)
{
    p->player[0].pressed = 0;
    p->player[1].pressed = 0;
}

/* Whose it is, or whose it becomes. 0: a third one, while two play */
static pc_player        *player_of(pc_players *p, int who)
{
    if (!p->two)
        return &p->player[0];
    for (int i = 0; i < 2; ++i)
        if (p->player[i].joined && p->player[i].who == who)
            return &p->player[i];
    for (int i = 0; i < 2; ++i)
        if (!p->player[i].joined || p->player[i].away)
            return &p->player[i];
    return 0;
}

void                    pc_players_pressed(pc_players *p, int who, unsigned short buttons)
{
    pc_player * const   player = buttons ? player_of(p, who) : 0;

    if (player == 0)
        return;
    player->who = who;
    player->joined = 1;
    player->away = 0;
    player->pressed |= buttons;
}

void                    pc_players_gone(pc_players *p, int gamepad)
{
    for (int i = 0; i < 2; ++i)
        if (p->player[i].joined && p->player[i].who == gamepad)
            p->player[i].away = 1;
}

/* (first to the one who had this number: with both gone, each gets their own back) */
void                    pc_players_plugged(pc_players *p, int gamepad)
{
    for (int same = 1; same >= 0; --same)
        for (int i = 0; i < 2; ++i)
            if (p->player[i].away && (!same || p->player[i].who == gamepad))
            {
                p->player[i].who = gamepad;
                p->player[i].away = 0;
                return;
            }
}

_Bool                   pc_players_there(const pc_players *p, int player)
{
    return !p->player[player].away && (player == 0 || (p->two && p->player[1].joined));
}

void                    pc_rumble_ask(pc_rumble *r, int strong, int weak, int vblanks)
{
    const int           asked[2] = {strong, weak};

    for (int m = 0; m < 2; ++m)
        if (vblanks <= 0)
            r->left[m] = 0;
        else if (asked[m] > 0 && (r->left[m] == 0 || asked[m] >= r->level[m]))
        {
            r->level[m] = asked[m] > 255 ? 255 : asked[m];
            r->left[m] = vblanks;
        }
}

unsigned int            pc_rumble_step(pc_rumble *r)
{
    unsigned int        speeds = 0;

    for (int m = 0; m < 2; ++m)
        if (r->left[m] > 0)
        {
            speeds |= (unsigned int)r->level[m] << (m == 0 ? 8 : 0);
            --r->left[m];
        }
    return speeds;
}
