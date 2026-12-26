/*
** Backup test: what the save functions of jo answer, written on the screen. The same program for the Saturn (its BIOS
** answers) and the PC (pc/pc_backup.c): the two screens must be the same.
*/
#include <jo/jo.h>

#define DEV     JoInternalMemoryBackup

static int      line = 0;
static unsigned char data[20000];

static int      blocks(const char *name)
{
    unsigned int bytes = 0, count = 0;

    return (jo_backup_get_file_size(DEV, name, &bytes, &count) ? (int)count : -1);
}

static bool     save(char *name, const unsigned int size)
{
    return (jo_backup_save_file_contents(DEV, name, "TEST", data, size));
}

/* The contents read back: 1 if they're the ones saved */
static int      same(const char *name, const unsigned int size)
{
    unsigned int    length = 0;
    unsigned char   *read = (unsigned char *)jo_backup_load_file_contents(DEV, name, &length);
    int             ok;

    if (read == JO_NULL)
        return (-1);
    ok = length == size;
    for (unsigned int i = 0; i < size && ok; ++i)
        ok = read[i] == data[i];
    jo_free(read);
    return (ok);
}

void            jo_main(void)
{
    static const unsigned short sizes[] = {1, 28, 29, 30, 31, 86, 87, 88, 144, 145, 1000, 1682, 1683, 4096, 16000};
    jo_list         names;
    jo_node         *node;
    jo_backup       file;
    jo_datetime     date;
    char            comment[JO_BACKUP_MAX_COMMENT_LENGTH + 1];
    unsigned char   language;
    unsigned int    stamp, bytes, count;
    int             a, b, c;            // (each call on its own: the order of a call's arguments isn't the same on both)

    jo_core_init(JO_COLOR_Black);
    for (int i = 0; i < (int)sizeof(data); ++i)
        data[i] = (unsigned char)(i * 7 + (i >> 8));

    a = jo_backup_mount(DEV);
    b = jo_backup_mount(JoExternalDeviceBackup);
    jo_printf(0, line++, "mount %d ext %d", a, b);
    a = jo_backup_format_device(DEV);
    jo_printf(0, line++, "format %d status %d", a, jo_backup_get_last_status(DEV));
    jo_printf(0, line++, "blocks %d free %d", jo_backup_get_total_block_count(DEV), jo_backup_get_free_block_count(DEV));

    /* The blocks taken by saves of each size, and those left */
    for (int i = 0; i < (int)(sizeof(sizes) / sizeof(sizes[0])); ++i)
    {
        const int   ok = save("SIZE", sizes[i]);

        jo_printf((i % 2) * 20, line + i / 2, "%d:%d b%d f%d r%d", sizes[i], ok, blocks("SIZE"), jo_backup_get_free_block_count(DEV), same("SIZE", sizes[i]));
    }
    line += 8;
    /* Too big for what's left: refused. Over an old one too: is the old one still there? */
    a = save("MORE", 14000);
    jo_printf(0, line++, "too big %d st %d b%d f%d", a, jo_backup_get_last_status(DEV), blocks("MORE"), jo_backup_get_free_block_count(DEV));
    a = save("MORE", 9000);
    jo_printf(0, line++, "fits %d st %d b%d f%d", a, jo_backup_get_last_status(DEV), blocks("MORE"), jo_backup_get_free_block_count(DEV));
    a = save("MORE", 19000);
    b = jo_backup_get_last_status(DEV);
    c = jo_backup_get_free_block_count(DEV);
    jo_printf(0, line++, "over too big %d st %d b%d f%d r%d", a, b, blocks("MORE"), c, same("MORE", 9000));
    a = save("MORE", 13000);
    jo_printf(0, line++, "over fits %d b%d f%d r%d", a, blocks("MORE"), jo_backup_get_free_block_count(DEV), same("MORE", 13000));
    jo_backup_delete_file(DEV, "SIZE");
    jo_backup_delete_file(DEV, "MORE");

    /* Names that start the same: 10 written before the short one */
    {
        char        name[] = "SLOT10";

        for (int i = 0; i < 10; ++i, ++name[5])
            jo_backup_save_file_contents(DEV, name, "TEN", data + i, 10);
    }
    jo_printf(0, line++, "slot1 %d", jo_backup_file_exists(DEV, "SLOT1"));
    save("SLOT1", 20);
    jo_printf(9, line - 1, "%d %d r%d", jo_backup_file_exists(DEV, "SLOT1"), jo_backup_file_exists(DEV, "slot1"), same("SLOT1", 20));
    a = jo_backup_delete_file(DEV, "SLOT1");
    b = jo_backup_delete_file(DEV, "SLOT1");
    jo_printf(0, line++, "del %d again %d st %d", a, b, jo_backup_get_last_status(DEV));
    a = jo_backup_delete_file(DEV, "SLOT");
    jo_printf(0, line++, "del SLOT %d st %d", a, jo_backup_get_last_status(DEV));
    jo_printf(0, line++, "load none %d", same("NONE", 1));
    jo_list_init(&names);
    jo_backup_read_device(DEV, &names);
    jo_printf(0, line++, "names %d", names.count);
    count = 10;
    for (node = names.first; node != JO_NULL; node = node->next, ++count)
        jo_printf(((count - 10) % 5) * 8, line + (count - 10) / 5, "%s", node->data.ptr);
    line += 2;

    /* Everything about a file, at a date of its own */
    jo_backup_init_file(&file);
    file.backup_device = DEV;
    file.fname = "ELEVEN_CHAR";
    file.comment = "TEN__CHARS";
    file.contents = data;
    file.content_size = 100;
    file.language_num = 4;
    file.save_datetime.year = 2004;
    file.save_datetime.month = 2;
    file.save_datetime.day = 29;
    file.save_datetime.week = 0;
    file.save_datetime.hour = 23;
    file.save_datetime.minute = 58;
    a = jo_backup_save(&file);
    b = jo_backup_get_file_info(DEV, "ELEVEN_CHAR", comment, &language, &stamp, &bytes, &count);
    jo_printf(0, line++, "info %d %d", a, b);
    jo_printf(10, line - 1, "%s l%d d%d %d b%d", comment, language, stamp, bytes, count);
    jo_backup_get_file_last_modified_date(DEV, "ELEVEN_CHAR", &date);
    jo_printf(0, line++, "date %d-%d-%d w%d %d:%d", date.year, date.month, date.day, date.week, date.hour, date.minute);
    file.save_datetime.year = 2026;
    file.save_datetime.month = 12;
    file.save_datetime.day = 31;
    jo_backup_save(&file);
    jo_backup_get_file_info(DEV, "ELEVEN_CHAR", comment, &language, &stamp, &bytes, &count);
    jo_backup_get_file_last_modified_date(DEV, "ELEVEN_CHAR", &date);
    jo_printf(0, line++, "date %d-%d-%d w%d %d:%d d%d", date.year, date.month, date.day, date.week, date.hour, date.minute, stamp);
    jo_printf(0, line++, "end f%d", jo_backup_get_free_block_count(DEV));
    jo_core_run();
}
