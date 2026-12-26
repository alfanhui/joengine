/* The CD's music (pc_cd_audio.c): a cue sheet and its tracks, written here, then played. Each sample says where it's from:
   left, the track; right, the sector in it. (Its own files; run in the folder of the build) */
#include "../pc_cd_audio.c"

FILE            *pc_file_open(const char *path, const char *mode) { return fopen(path, mode); }
void            pc_audio_lock(void) {}
void            pc_audio_unlock(void) {}

static int      failed = 0;
#define CHECK(X) do { if (!(X)) { printf("line %d: %s\n", __LINE__, #X); failed = 1; } } while (0)

static void     sectors_of(FILE *f, int number, int count)
{
    for (int s = 0; s < count; ++s)
        for (int i = 0; i < SECTOR / 4; ++i)
        {
            const unsigned char four[4] = {(unsigned char)number, 0, (unsigned char)s, 0};

            fwrite(four, 1, 4, f);
        }
}

/* The next sector heard: track * 100 + sector. -1: no music */
static int      heard(void)
{
    short       out[SECTOR / 2];

    if (!pc_cd_audio(out, SECTOR / 4))
        return -1;
    return out[0] * 100 + out[1];
}

int             main(void)
{
    unsigned int fad = 0;
    FILE        *f;

    /* Track 2: a WAV with a chunk before its samples; 3 and 4: in one file, 3 sectors then 2 */
    f = fopen("test_cd_2.wav", "wb");
    fwrite("RIFF\0\0\0\0WAVEfmt \4\0\0\0abcddata\x60\x12\0\0", 1, 32, f);     // (0x1260: 2 sectors)
    sectors_of(f, 2, 2);
    fclose(f);
    f = fopen("test_cd.bin", "wb");
    sectors_of(f, 3, 3);
    sectors_of(f, 4, 2);
    fclose(f);
    f = fopen("test_cd.cue", "w");
    fputs("FILE \"test_cd.iso\" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n"
          "FILE \"test_cd_2.wav\" WAVE\n  TRACK 02 AUDIO\n    INDEX 01 00:00:00\n"
          "FILE \"test_cd.bin\" BINARY\n  TRACK 03 AUDIO\n    INDEX 01 00:00:00\n"
          "  TRACK 04 AUDIO\n    INDEX 00 00:00:02\n    INDEX 01 00:00:03\n", f);
    fclose(f);

    /* No cue sheet: no music, whatever is asked */
    pc_cd_open("test_cd_none.iso");
    __jo_pc_cd_play(2, 2, 0, 0);
    CHECK(heard() == -1 && !__jo_pc_cd_playing(&fad));

    pc_cd_open("test_cd.iso");
    CHECK(track_count == 4 && tracks[2].sectors == 2 && tracks[3].sectors == 3 && tracks[4].sectors == 2);
    /* Two tracks, one after the other, then silence */
    __jo_pc_cd_play(2, 3, 0, 0);
    CHECK(__jo_pc_cd_playing(&fad));
    CHECK(heard() == 200 && heard() == 201 && heard() == 300 && heard() == 301 && heard() == 302);
    CHECK(heard() == 0 && heard() == -1 && !__jo_pc_cd_playing(&fad));
    /* Once more, then for ever */
    __jo_pc_cd_play(4, 4, 0, 1);
    CHECK(heard() == 400 && heard() == 401 && heard() == 400 && heard() == 401 && heard() == 0);
    __jo_pc_cd_play(4, 4, 0, 15);
    for (int i = 0; i < 100; ++i)
        CHECK(heard() == 400 + i % 2);
    /* Paused in the track 3, and on from there */
    __jo_pc_cd_play(2, 4, 0, 0);
    CHECK(heard() == 200 && heard() == 201 && heard() == 300);
    CHECK(__jo_pc_cd_playing(&fad));
    __jo_pc_cd_pause();
    CHECK(heard() == -1 && !__jo_pc_cd_playing(NULL));
    __jo_pc_cd_play(2, 4, fad, 0);
    CHECK(heard() == 301 && heard() == 302 && heard() == 400);
    /* A track that isn't there */
    __jo_pc_cd_play(9, 9, 0, 0);
    CHECK(heard() == -1);

    __jo_pc_cd_pause();
    remove("test_cd_2.wav");
    remove("test_cd.bin");
    remove("test_cd.cue");
    printf("CD music: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
