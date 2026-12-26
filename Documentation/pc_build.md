# The PC build: a jo game as a Windows, Linux or Mac program

The same source as the Saturn game, compiled for a PC. It isn't an emulator: there's no SH-2 and no BIOS, the C code of the
game and of the engine runs on the PC. What the VDP1, the VDP2 and the sound chip do is made in software.

    cd "Samples/demo - fighters"
    bash ../../Compiler/COMMON/jo_pc_build.sh
    build_pc/64/game.exe                    # Linux: build_pc/linux/game

| | Compiler | Also |
|---|---|---|
| Windows 10 or later | msys2's 64 bits GCC, Git Bash | |
| Linux | gcc, make | SDL2 (`libsdl2-dev`), `genisoimage` |
| Mac (Apple's processors, macOS 26 or later) | Apple's command line tools | SDL2, a disc image made on another computer |

The arrows are the D-pad, A S D are A B C, Q W E are X Y Z, 1 and 3 are L and R, Enter is START. Or a gamepad.

## How it works

The program reserves memory at the Saturn's own addresses. jo and the game write their VDP1 commands, their textures and
their registers there, as always. At each VBLANK, `jo_engine/pc/` reads them and makes the picture and the sound.

What memory can't imitate goes through a macro of `jo/pc.h`, empty on the Saturn: a wait for a flag, the start of a DMA, the
division unit, two 16 bits values written as one word (a PC stores the low byte first). `jo/pc.h` is the place to start reading.

## What a game has to do

Most of them nothing: the samples run as they are, but the benchmark, which starts a DMA by itself (2 lines). A game that goes
round jo to the hardware has to say so:

| If the game... | then |
|---|---|
| reads its own binary files | `JO_DISC16(data, count)`, `JO_DISC32(data, count)`: their numbers in the order of the PC |
| writes two 16 bits values as one word | `JO_PAIR(...)` |
| writes pixels of 4 or 8 bits, several in a word | `JO_PIXELS32(...)` |
| waits for a flag of the hardware | `JO_HARDWARE_WAIT();` in the loop, or the PC waits for ever |
| starts a DMA of the SCU by its registers | `JO_SCU_DMA_STARTED(level);` after it |
| reads the quotient of the division unit | `JO_SH2_QUOTIENT` |
| has SH-2 assembly | a version in C under `#ifdef JO_PC` |
| writes to the work RAM by an address | the names of jo (`JO_WORK_RAM_LOW`...) |
| loads code from the CD | its sources in `JO_PC_MODULE_SRCS` (makefile): they are in the program on a PC |
| changes a register between two lines, from a loop on the line counter | a DMA at each line |

```c
/* A file of the game, all in 16 bits */
header = (level_header *)jo_fs_read_file("LEVEL.BIN", JO_NULL);
JO_DISC16(header, sizeof(*header) / sizeof(short));

/* A loop that waits for the VBLANK */
while (!(JO_VDP2_TVSTAT & 8))
    JO_HARDWARE_WAIT();
```

For players: `jo_input_set_player_count()`, `jo_input_key_name()` (the name of a button on what is played with),
`jo_input_rumble()`, `jo_core_set_full_screen()`, `jo_core_quit()`. They do nothing on the Saturn.

## Tests

`python3 tests/run_pc_tests.py` compiles all the samples, runs them without a window, and compares their pictures with the ones
of Mednafen (`tests/golden/samples`). About 25 minutes.

A game can be run the same way: the same keys at the same frames give the same pictures.

    build_pc/64/game.exe --hidden --press 100:LEFT:4 --shot 300:turn.bmp --frames 300

## Limits

- **It says nothing about the speed of the Saturn.** A scene too heavy for it is smooth on a PC.
- Not there: light gun, mouse, multitap, modem, serial port, MPEG card, MIDI, a 68000 program other than the driver of jo,
  sounds looped backwards.
- `jo_vdp2_change_rotation_b()` does nothing: the picture is made at once.
- The jobs of the slave CPU run one after the other, on the same core as the game.
- The sound is 1.5 dB louder than Mednafen's.
- Not tested: a real Saturn (the programs of 6 samples are the same with and without the PC build, byte for byte), a Mac with
  a player in front of it (only GitHub's, before 2026.14), two real gamepads at once.

## What it costs to maintain

- About 7,600 lines in new files, and 900 in 44 files of the engine: `#ifdef JO_PC`, or a macro that is empty on the Saturn.
- Each new use of the hardware, each new file format needs its PC side. When it's forgotten nothing says so: no conflict, no
  warning, a wrong picture. From an older version to 2026.14: 3 samples of 74, and a few features that no sample shows.
- A Mac has no memory under 4 GB for a program: a script changes the addresses in the output of the compiler
  (`Compiler/COMMON/jo_pc_addresses.py`). A new version of Apple's compiler can break it.
- The source of the 68000 driver has a few changes to be compiled for a PC. The driver in the engine wasn't compiled again.
