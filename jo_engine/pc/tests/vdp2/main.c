/*
** VDP2 test: 4 still pictures, 3 seconds each, of what no sample shows. The same program for the Saturn and the PC
** (pc/pc_vdp2.c): the pictures must be the same. To run it: this folder copied in Samples/, as any sample.
**
**  0: RBG0 with a map of 32 bits entries, turned           (JO_VDP2_LONG_MAP_ENTRY())
**  1: the image of the VDP1 turned by the VDP2             (jo_vdp2_rotate_frame_buffer())
**  2: soft sprites, each pixel with its own transparency   (jo_sprite_add_soft())
**  3: a scroll and a zoom by line, a scroll by column      (jo_vdp2_set_line_positions(), jo_vdp2_set_column_scroll())
*/
#include <jo/jo.h>

#define CELL        64              // bytes of a cell of 256 colors
#define SIDE        64

static jo_palette   palette;
static int          sprite, soft;
static int          scene = -1;
static void         *cells_a, *map_b;
static unsigned char cells[16 * CELL];
static unsigned short pixels[SIDE * SIDE];

/* Cells with an edge, a corner and a color of their own: a cell turned, flipped or beside its place is seen */
static void         make_cells(void)
{
    for (int i = 0; i < 16; ++i)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                cells[i * CELL + y * 8 + x] = (unsigned char)(y == 0 ? 1 : x == 0 ? 2 : x < 4 && y < 4 ? 3 : 16 + i * 8 + y);
}

static void         rotation_start(void)
{
    jo_vdp2_rotation_screen screen;
    unsigned int    *map;

    cells_a = jo_vdp2_malloc_bank(0);
    map_b = jo_vdp2_malloc_bank(2);
    if (cells_a == JO_NULL || map_b == JO_NULL)
        return;
    jo_dma_copy(cells, cells_a, sizeof(cells));
    map = (unsigned int *)map_b;
    // (the number of a cell counts the ones of 16 colors: 2 for one of 256)
    for (int i = 0; i < 64 * 64; ++i)
        map[i] = JO_VDP2_LONG_MAP_ENTRY(((i / 64 + i) & 15) * 2, palette.id * 16);
    jo_memset(&screen, 0, sizeof(screen));
    screen.texture_a = cells_a;
    screen.map = (const unsigned short *)map_b;
    screen.map_pages = 1;
    screen.long_map = true;
    if (jo_vdp2_enable_rotation_screen(&screen))
        jo_set_displayed_screens(JO_SPRITE_SCREEN | JO_NBG0_SCREEN | JO_RBG0_SCREEN);
}

static void         rotation_end(void)
{
    jo_vdp2_disable_rotation_screen();
    jo_vdp2_free(cells_a);
    jo_vdp2_free(map_b);
}

static void         lines_start(void)
{
    static unsigned short numbers[40 * 32];

    for (int i = 0; i < 40 * 32; ++i)
        numbers[i] = (unsigned short)((i / 40 + i) & 15);
    jo_vdp2_move_printf_to_nbg2();
    jo_vdp2_show_cells(JO_NBG0_SCREEN, cells, 16, numbers, 40, 32, palette.id);
    jo_set_displayed_screens(JO_SPRITE_SCREEN | JO_NBG0_SCREEN | JO_NBG2_SCREEN);
}

static void         lines_draw(void)
{
    static jo_vdp2_line_position lines[JO_TV_HEIGHT];
    static int      columns[JO_VDP2_COLUMNS];

    for (int y = 0; y < JO_TV_HEIGHT; ++y)
    {
        lines[y].x = JO_INT_TO_FIXED(16) + y * JO_FIXED_1 / 4;
        lines[y].y = y * JO_FIXED_1 * 3 / 4;
        lines[y].zoom = JO_FIXED_1 / 2 + y * JO_FIXED_1 / 512;
    }
    for (int i = 0; i < JO_VDP2_COLUMNS; ++i)
        columns[i] = i * JO_FIXED_1 / 2;
    jo_vdp2_set_line_positions(JO_NBG0_SCREEN, lines, JO_TV_HEIGHT, JO_FIXED_1);
    jo_vdp2_set_column_scroll(columns, JO_VDP2_COLUMNS);
}

static void         draw(void)
{
    static jo_vdp2_rotation_parameter p;
    const int       now = JO_MIN((int)(jo_core_get_vblank_count() / 180), 3);

    if (now != scene)
    {
        if (scene == 0)
            rotation_end();
        if (scene == 1)
            jo_vdp2_disable_frame_buffer_rotation();
        scene = now;
        if (scene == 0)
            rotation_start();
        if (scene == 1 && jo_vdp2_enable_frame_buffer_rotation())
            jo_set_displayed_screens(JO_SPRITE_SCREEN | JO_NBG0_SCREEN | JO_RBG0_SCREEN);
        if (scene == 2)
        {
            jo_set_displayed_screens(JO_SPRITE_SCREEN | JO_NBG0_SCREEN);
            jo_sprite_enable_soft();
        }
        if (scene == 3)
            lines_start();
    }
    jo_printf(0, 0, "PICTURE %d", scene);
    if (scene == 0)
    {
        jo_vdp2_rotation_init(&p, JO_TV_WIDTH / 2, JO_TV_HEIGHT / 2, 0);
        jo_vdp2_rotation_set_picture(&p, JO_DEG_TO_ANGLE(30), JO_FIXED_1 / 2, JO_INT_TO_FIXED(100), JO_INT_TO_FIXED(80));
        jo_vdp2_set_rotation(&p, &p);
    }
    if (scene == 1)
        jo_vdp2_rotate_frame_buffer(JO_DEG_TO_ANGLE(20), JO_FIXED_1 * 3 / 4, JO_TV_WIDTH / 2, JO_TV_HEIGHT / 2, 0, 0);
    if (scene < 2)
        for (int i = -1; i <= 1; ++i)
            jo_sprite_draw3D(sprite, i * 90, i * 50, 200);
    if (scene == 2)
        for (int i = -1; i <= 1; ++i)
            jo_sprite_draw3D(soft, i * 70, i * 40, 200);
    if (scene == 3)
        lines_draw();
}

void                jo_main(void)
{
    static jo_color colors[JO_PALETTE_MAX_COLORS];

    jo_core_init(JO_COLOR_RGB(40, 60, 120));
    jo_create_palette(&palette);
    for (int i = 0; i < JO_PALETTE_MAX_COLORS; ++i)
        colors[i] = JO_COLOR_RGB(i * 5 & 255, i & 255, 255 - i);
    colors[0] = JO_COLOR_White;
    colors[1] = JO_COLOR_Red;
    colors[2] = JO_COLOR_Yellow;
    jo_palette_set_colors(&palette, 1, colors, JO_PALETTE_MAX_COLORS);
    make_cells();
    for (int i = 0; i < SIDE * SIDE; ++i)
        pixels[i] = (i / SIDE < 4 || i % SIDE < 4) ? JO_COLOR_White : JO_COLOR_RGB(i % SIDE * 4, i / SIDE * 4, 0);
    sprite = jo_sprite_add_rgb(pixels, SIDE, SIDE);
    // (a level of transparency for each 8 columns, a color for each line, and a hole)
    for (int i = 0; i < SIDE * SIDE; ++i)
        pixels[i] = i / SIDE > 24 && i / SIDE < 32 ? 0 : JO_SPRITE_SOFT_PIXEL(i % SIDE / 8, 1 + i / SIDE);
    soft = jo_sprite_add_soft(pixels, SIDE, SIDE, palette.id);
    jo_core_add_callback(draw);
    jo_core_run();
}
