/* The saves on the disk (pc_backup.c): kept from a run to the next, and what a damaged file does. What the functions answer
   is compared with the Saturn's by tests/backup */
#include "../pc_backup.c"

/* (the system's file is linked too: what it calls) */
void            pc_machine_memories(void) {}
void            pc_machine_start(int argc, char **argv) { (void)argc; (void)argv; }
void            pc_gamepad_stop(void) {}
volatile unsigned int pc_vblanks;

#ifdef _WIN32
# include <windows.h>
static void     remove_folder(const char *path)
{
    wchar_t     w[PC_PATH * 2];

    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, PC_PATH * 2);
    RemoveDirectoryW(w);
}
#else
# include <unistd.h>
static void     remove_folder(const char *path) { rmdir(path); }
#endif

static int      failed = 0;
#define CHECK(X) do { if (!(X)) { printf("line %d: %s\n", __LINE__, #X); failed = 1; } } while (0)

static char     dir[PC_PATH] = "jo_saves_\u00e9\u65e5";     // (in the folder it's run from)

static void     start_again(void)
{
    device      d[3];

    bup_init(NULL, NULL, d);
}

static int      put(const char *name, const char *text)
{
    about       a = {.language = 1, .date = 5, .size = (unsigned int)strlen(text)};

    strcpy((char *)a.name, name);
    return bup_write(0, &a, (volatile unsigned char *)text, 0);
}

static bool     holds(const char *name, const char *text)
{
    unsigned char read[64] = {0};

    return bup_read(0, (unsigned char *)name, read) == OK && strcmp((char *)read, text) == 0;
}

static FILE     *open_save(const char *name, const char *mode)
{
    char        path[PC_PATH * 2];

    snprintf(path, sizeof(path), "%s/%s", dir, name);
    return pc_file_open(path, mode);
}

static int      files;
static void     count_file(const char *name) { files += name[0] != '.'; }

int             main(void)
{
    FILE        *f;
    about       list[4];

    CHECK(pc_system_map(0x06000000, 0x10000));

    /* In memory only: kept while the program runs */
    pc_backup_open("");
    CHECK(put("A", "one") == OK);
    start_again();
    CHECK(holds("A", "one"));
    CHECK(bup_format(0) == OK && !holds("A", "one"));

    /* In a folder (its name not only in English letters) that isn't there yet */
    pc_backup_open(dir);
    start_again();
    CHECK(put("A", "one") == OK && put("a", "two") == OK && put("B/\\:*?", "three") == OK && put("CON", "four") == OK);
    start_again();
    CHECK(holds("A", "one") && holds("a", "two") && holds("B/\\:*?", "three") && holds("CON", "four"));
    CHECK(put("A", "five") == OK && bup_delete(0, (unsigned char *)"a") == OK);
    start_again();
    CHECK(holds("A", "five") && !holds("a", "two"));
    CHECK(bup_directory(0, (unsigned char *)"", 4, list) == 3 && bup_directory(0, (unsigned char *)"", 2, list) == -3);

    /* The power went while a save was written: its .tmp, never put in place. The old one's there */
    f = open_save("save_A.tmp", "wb");
    fputs("half", f);
    fclose(f);
    start_again();
    CHECK(holds("A", "five"));

    /* A byte changed: that one's lost, not the others, and it can be saved again */
    f = open_save("save_A.sav", "r+b");
    fseek(f, -1, SEEK_END);
    fputc('X', f);
    fclose(f);
    f = open_save("save_Z.sav", "wb");   // (an empty file)
    fclose(f);
    fprintf(stderr, "(two saves that can't be read, then one that can't be written: the test's)\n");
    start_again();
    CHECK(!holds("A", "five") && holds("CON", "four"));
    CHECK(put("A", "six") == OK);
    start_again();
    CHECK(holds("A", "six"));

    /* It can't be written (a folder has the name of its new file): said so, and the old one stays */
    {
        char    path[PC_PATH * 2];

        snprintf(path, sizeof(path), "%s/save_A.tmp", dir);
        CHECK(pc_file_delete(path));
        pc_folder_make(path);
        CHECK(put("A", "seven") == WRITE_PROTECTED && holds("A", "six"));
        remove_folder(path);
    }

    /* Each day to 2099, there and back */
    for (unsigned int day = 0; day < 43830; ++day)
    {
        date    d;

        bup_get_date(day * 1440 + 754, &d);
        if (bup_set_date(&d) != day * 1440 + 754)
        {
            CHECK(!"a day");
            break;
        }
    }

    CHECK(bup_format(0) == OK);
    {
        char    path[PC_PATH * 2];

        snprintf(path, sizeof(path), "%s/save_Z.sav", dir);
        CHECK(pc_file_delete(path) && pc_file_delete(path));    // (gone already: gone)
    }
    pc_folder_list(dir, count_file);
    CHECK(files == 0);
    remove_folder(dir);
    printf("saves: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
