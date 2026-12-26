#!/bin/bash
# A jo project compiled for a PC: for Windows, Linux or a Mac, on that system (jo_engine/jo/pc.h: how it works).
#
#   cd "Samples/demo - 3D" && bash ../../Compiler/COMMON/jo_pc_build.sh [high] [-DNAME=VALUE ...]
#
# The program and its disc image go into the project's build_pc. The project's own makefile says what to compile, and with
# which modules. It can also have:
#   JO_PC_PROGRAM = my-game           the program's name, and its saves' folder (default: game)
#   JO_PC_TITLE = My Game             the window's title (default: JO_GAME_TITLE)
#   JO_PC_MODULE_SRCS = a.c b.c       sources of a module read from the CD on the Saturn: compiled in here, their variables
#                                     in a section of their own, modvars
#
# Windows: Git Bash, and msys2's GCC (MSYS: where msys2 is).
# Linux: gcc, make, SDL2's headers (libsdl2-dev), and genisoimage or mkisofs.
# A Mac: Apple's command line tools and SDL2 (sdl2-config).
# high: on Linux, everything over 4 GB as it has to be on a Mac (jo_pc_addresses.py), to check that. Needs clang and python3.
#
#   jo_pc_build.sh project            only build_pc/project.txt, what the makefile says: for a build after it on a system
#                                     without make (a container)
# JO_PC_NO_DISC=1: no disc image, the project makes its own
# For many projects built in a row (tests/run_pc_tests.py):
# JO_PC_OBJECTS=folder: the engine's objects are kept there, and used again for the same source, headers and options
# JO_PC_NO_TESTS=1: without the engine's own small tests. JO_PC_JOBS=n: compilers at once (12)
set -e
COMMON="$(cd "$(dirname "${BASH_SOURCE[0]}")" >/dev/null; pwd)"
[ -f makefile ] || { echo "No makefile here: run it from the project's folder"; exit 1; }
mkdir -p build_pc

# What the makefile says (its target pc_project), a line each
case $(uname) in MINGW*|MSYS*) MAKE="$COMMON/../WINDOWS/Other Utilities/make.exe";; *) MAKE=$(command -v make || true);; esac
if [ -n "$MAKE" ]; then
	"$MAKE" --no-print-directory pc_project | tr -d '\r' > build_pc/project.new
	grep -q '^END' build_pc/project.new || { echo "FAILED: what the makefile says"; cat build_pc/project.new; exit 1; }
	mv build_pc/project.new build_pc/project.txt
elif [ ! -f build_pc/project.txt ]; then echo "No make, and no build_pc/project.txt"; exit 1; fi
if [ "$1" = project ]; then exit; fi
says() { sed -n "s/^$1 *//p" build_pc/project.txt; }
JO=$(says ENGINE)
NAME=$(says PROGRAM)
MODULE_SRCS=$(says MODULE_SRCS)
SRCS="$(says SRCS) $MODULE_SRCS"

CC=gcc
WINDOW_4GB=0 # (PC_WINDOW, jo_engine/pc/pc_internal.h)
MODVARS=modvars
GUI=
if [ "$1" = high ]; then WINDOW_4GB=0x150; shift; fi
case $(uname) in
Darwin)
	WINDOW_4GB=0x150
	CC=clang
	MODVARS=__DATA,modvars
	OUT=build_pc/mac
	SYSTEM="$JO/pc/posix/pc_system.c"
	WINDOW="$JO/pc/sdl/pc_sdl.c"
	# Apple's processors only (Intel programs stop with macOS 28). The system puts the program where it likes
	# -ffp-contract=off: a multiplication then an addition, each rounded, as on the other systems. An Apple
	# processor can do both at once, and a sound could differ in its last bit
	SYSTEM_FLAGS="-arch arm64 -mmacosx-version-min=11.0 -ffp-contract=off -fPIE -fvisibility=hidden -DPC_WINDOW=$WINDOW_4GB $(sdl2-config --cflags)"
	LINK="-arch arm64 -mmacosx-version-min=11.0 -Wl,-dead_strip"
	LIBS="$(sdl2-config --libs)";;
Linux)
	OUT=build_pc/linux
	SYSTEM="$JO/pc/posix/pc_system.c"
	WINDOW="$JO/pc/sdl/pc_sdl.c"
	# Everything under 4 GB: the program at a fixed address, its stack moved by pc_system.c. hidden: a function of the
	# project with a name of the system's libraries' own isn't called by them
	# 0x30000000: over the Saturn's memories. Linux puts malloc's own memory after the program, up to 1 GB
	# further, somewhere else each time: from under them, 1 start in 100 or so found it in their place
	SYSTEM_FLAGS="-fno-pie -fvisibility=hidden $(sdl2-config --cflags)"
	LINK="-no-pie -Wl,-Ttext-segment=0x30000000 -Wl,--gc-sections -pthread"
	LIBS="$(sdl2-config --libs) -lm"
	if [ $WINDOW_4GB != 0 ]; then
		CC=clang
		OUT=build_pc/high
		SYSTEM_FLAGS="-fPIE -fvisibility=hidden -DPC_WINDOW=$WINDOW_4GB $(sdl2-config --cflags)"
		LINK="-pie -Wl,--gc-sections -pthread" # (somewhere else at each start, as on a Mac)
	fi;;
*)
	export PATH="${MSYS:-/c/Program Files/msys2}/mingw64/bin:$PATH"
	OUT=build_pc/64
	NAME=$NAME.exe
	SYSTEM="$JO/pc/windows/pc_system.c"
	WINDOW="$JO/pc/windows/pc_window.c $JO/pc/windows/pc_audio.c $JO/pc/windows/pc_gamepad.c"
	SYSTEM_FLAGS=
	GUI=-mwindows # (no console window beside the game: pc/windows/pc_system.c, use_console())
	LINK="-static -Wl,--image-base,0x10000000 -Wl,--disable-dynamicbase -Wl,--disable-high-entropy-va -Wl,--gc-sections"
	LIBS="-lgdi32 -luser32 -lwinmm -ldwmapi -lole32";;
esac
mkdir -p "$OUT"

# -Wno-pointer-to-int-cast and the other: jo keeps addresses in ints. It's sound here only because the
# link puts everything under 4 GB (or jo_pc_addresses.py puts the rest back)
# -ffunction-sections, --gc-sections: a function that nothing calls can name one of a module that's off, as on the Saturn
OPTIONS="$(says OPTIONS) $*"
CFLAGS="-O2 -g -fms-extensions -fno-common -fno-strict-aliasing -fwrapv -fno-builtin -ffunction-sections
 -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast -DJO_PC -I$JO $SYSTEM_FLAGS"
CFLAGS=$(echo $CFLAGS) # (on one line)
CXX=g++ PERMISSIVE=-fpermissive # (jo keeps addresses in 32 bits: an error in C++. For clang, -fms-extensions is enough)
if [ $CC = clang ]; then CXX=clang++ PERMISSIVE=; fi
case " $SRCS " in *.cpp\ *) if [ $(uname) = Darwin ]; then LIBS="$LIBS -lc++"; else LIBS="$LIBS -lstdc++"; fi;; esac

# One source into its object. Over 4 GB, by way of LLVM's own language, where the addresses are put right (not
# the system's and SDL's files: they have real pointers, and nothing of the Saturn's)
one() # source, its object, more options
{
	local o=$2.$$ faster= compiler=$CC language=-std=gnu99 section=
	case $1 in */pc/*) faster="-O3 -fbuiltin";; esac # (the drawing of each pixel)
	# (as the makefile has it for the Saturn: no exceptions; new and delete are the engine's)
	case $1 in *.cpp) compiler=$CXX; language="-std=gnu++2b -fno-exceptions -fno-rtti -fno-threadsafe-statics $PERMISSIVE";; esac
	{
		case "$WINDOW_4GB $1" in
		"0 "*|*/pc_system.c|*/pc_sdl.c|*/pc_title.c) eval $compiler -c $language "$CFLAGS $OPTIONS $faster $3" '"$1"' -o '"$o"';;
		*)
			case " $MODULE_SRCS " in *" $1 "*) section="--section $MODVARS";; esac
			eval $compiler -S -emit-llvm -Xclang -disable-llvm-passes $language "$CFLAGS $OPTIONS $faster $3" '"$1"' -o '"$o.ll"' &&
			python3 "$COMMON/jo_pc_addresses.py" "$o.ll" "$o.high.ll" $WINDOW_4GB $section > "$2.count" &&
			$CC -c $SECOND_FLAGS -O2 -ffunction-sections ${faster% *} -Wno-override-module "$o.high.ll" -o "$o" &&
			rm -f "$o.ll" "$o.high.ll";;
		esac && mv -f "$o" "$2" # (at once: never half an object)
	} 2> "$o.log" || {
		if [ -n "$JO_PC_OBJECTS" ] && [ -f "$2" ]; then return 0; fi # (another build has just made the same one, and reads it)
		echo "FAILED: $1"; grep -m5 -E 'rror' "$o.log"; return 1
	}
}
# (the second half: the machine's options only)
SECOND_FLAGS="-g -fPIE $(echo "$SYSTEM_FLAGS" | grep -oE -- '-arch [a-z0-9_]+|-mmacosx-version-min=[0-9.]+' | tr '\n' ' ' || true)"
export -f one
export OUT CC CXX PERMISSIVE CFLAGS OPTIONS WINDOW_4GB MODVARS MODULE_SRCS SECOND_FLAGS COMMON
RENAME=; case $SYSTEM in */posix/*) RENAME=-Dmain=pc_game_main;; esac # (pc_system.c has the real one: the stack)

if [ -z "$JO_PC_NO_TESTS" ]; then
	if [ $WINDOW_4GB != 0 ]; then python3 "$JO/pc/tests/test_addresses.py"; fi
	# The gamepad's stick and buttons, checked without one: a small program, run now
	$CC "$JO/pc/tests/test_gamepad_map.c" "$JO/pc/pc_gamepad_map.c" "$JO/pc/pc_window_map.c" -o "$OUT/test_gamepad_map.exe" $LIBS
	"$OUT/test_gamepad_map.exe"
	# The CD's music, with small tracks of its own
	$CC "$JO/pc/tests/test_cd_audio.c" -o "$OUT/test_cd_audio.exe" $LIBS
	(cd "$OUT" && ./test_cd_audio.exe)
	# And the saves, in a folder of its own (its addresses as the game's)
	one "$JO/pc/tests/test_backup.c" "$OUT/test_backup.obj" "$RENAME"
	one "$SYSTEM" "$OUT/test_system.obj"
	$CC $LINK "$OUT/test_backup.obj" "$OUT/test_system.obj" -o "$OUT/test_backup.exe" $LIBS
	(cd "$OUT" && ./test_backup.exe)
fi

# Where each source's object goes: a variable of its own for each (a Mac's bash is an old one, without named arrays). An
# object kept in JO_PC_OBJECTS is named after all that made it: the source, the headers, and the options (the files of pc/
# don't read the project's, but the one with jo's sound driver)
rm -f "$OUT"/*.o # (of a file moved or gone since)
echo "const char pc_title[] = \"$(says TITLE | sed 's/["\\]/\\&/g')\";" > "$OUT/pc_title.c"
if [ -n "$JO_PC_OBJECTS" ]; then
	mkdir -p "$JO_PC_OBJECTS"
	MADE_WITH=$({ $CC --version; echo "$CFLAGS $RENAME $*"; cat "$JO"/jo/*.h "$JO"/internal/*.h "$JO"/pc/*.h; } | md5sum)
	WITH_OPTIONS=$(echo "$MADE_WITH $OPTIONS" | md5sum)
	while read -r sum file; do
		file=${file#\*}
		case $file in */pc/pc_sound_driver.c) o=${WITH_OPTIONS%% *};; */pc/*) o=${MADE_WITH%% *};; *) o=${WITH_OPTIONS%% *};; esac
		printf -v "kept_${file//[^a-zA-Z0-9]/_}" %s "$JO_PC_OBJECTS/$sum-$o.o"
	done < <(md5sum "$JO"/*.c "$JO"/*.cpp "$JO"/pc/*.c $SYSTEM $WINDOW)
fi
# What there is to compile: "source|object|more options" a line
OBJECTS=()
for s in $SRCS "$JO"/pc/*.c $SYSTEM $WINDOW "$OUT/pc_title.c"; do
	name=${s//[^a-zA-Z0-9]/_}
	object=object_$name kept=kept_$name
	[ -z "${!object}" ] || continue # (named twice)
	o=${!kept:-$OUT/$name.o}
	printf -v "$object" %s "$o"
	OBJECTS+=("$o")
	if [ ! -f "$o" ]; then
		if [ "$s" = "$JO/core.c" ]; then echo "$s|$o|$RENAME"; else echo "$s|$o|"; fi
	fi
done > "$OUT/to_compile.txt"
xargs -P ${JO_PC_JOBS:-12} -I{} bash -c 'x="{}"; m=${x#*|}; one "${x%%|*}" "${m%|*}" "${m#*|}"' < "$OUT/to_compile.txt"

# The variables of a module in a section of their own, for the project to start them afresh each time (as the module read
# again on the Saturn). .bss, all zeros, isn't really in the object: made real first
if [ $WINDOW_4GB = 0 ]; then for s in $MODULE_SRCS; do # (over 4 GB, jo_pc_addresses.py has done it)
	object=object_${s//[^a-zA-Z0-9]/_}; o=${!object}
	objcopy --set-section-flags .bss=alloc,load,contents,data "$o"
	objcopy --rename-section .data=$MODVARS --rename-section .bss=$MODVARS "$o"
done; fi

$CC $LINK $GUI "${OBJECTS[@]}" -o "$OUT/$NAME" $LIBS

if [ -z "$JO_PC_NO_DISC" ]; then
	case $(uname) in
	MINGW*|MSYS*) ISO="$COMMON/../WINDOWS/Other Utilities/mkisofs.exe";;
	*) ISO=$(command -v genisoimage || command -v mkisofs || true);;
	esac
	FILES=cd; [ -d cd ] || { FILES=build_pc/no_files; mkdir -p $FILES; }
	if [ -n "$ISO" ]; then "$ISO" -quiet -full-iso9660-filenames -o build_pc/game.iso $FILES
	elif [ -f build_pc/game.iso ]; then echo "(no mkisofs: build_pc/game.iso kept as it is)"
	else echo "No genisoimage or mkisofs: no build_pc/game.iso"; exit 1; fi
fi
# The CD's music tracks (JO_CD_AUDIO_DIR, in the makefile), and the cue sheet that names them: 2, 3... in alphabetical order
rm -f build_pc/game.cue build_pc/track_*.wav
AUDIO=$(says CD_AUDIO_DIR); n=1
while read -r wav; do
	if [ $n = 1 ]; then printf 'FILE "game.iso" BINARY\n  TRACK 01 MODE1/2048\n    INDEX 01 00:00:00\n' > build_pc/game.cue; fi
	n=$((n + 1))
	cp "${AUDIO:-.}/$wav" "build_pc/track_$n.wav"
	printf 'FILE "track_%d.wav" WAVE\n  TRACK %02d AUDIO\n    INDEX 01 00:00:00\n' $n $n >> build_pc/game.cue
done < <(ls "${AUDIO:-.}" 2>/dev/null | grep -i '\.wav$' | LC_ALL=C sort -f)
echo "$OUT/$NAME built"
