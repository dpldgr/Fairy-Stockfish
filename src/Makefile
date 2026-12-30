# Stockfish, a UCI chess playing engine derived from Glaurung 2.1
# Copyright (C) 2004-2022 The Stockfish developers (see AUTHORS file)
#
# Stockfish is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Stockfish is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <http://www.gnu.org/licenses/>.


### ==========================================================================
### Section 1. General Configuration
### ==========================================================================

# Record the caller's choices before defaults and overrides are applied. The
# outer make exports even an empty list so sub-makes keep the same choices.
ifeq ($(origin FSF_EXPLICIT_BUILD_OPTIONS),undefined)
build_info_options := COMP ARCH COMPCXX EXE FSF_ARTIFACT_NAME largeboards \
    board_files board_ranks bitboard_size runtime_bb_geometry runtime_piece_slots \
    piece_slots gating binz largedata all precomputedmagics tiledmagics nnue \
    debug optimize sanitize bits prefetch popcnt pext sse mmx sse2 ssse3 sse41 \
    avx2 avx512 vnni256 vnni512 neon
export FSF_EXPLICIT_BUILD_OPTIONS := $(strip $(foreach option,$(build_info_options),\
    $(if $(filter command line,$(origin $(option))),$(option)=$($(option)))))
endif

### Executable name
ifeq ($(COMP),mingw)
EXE = $(FSF_ARTIFACT_NAME).exe
else
EXE = stockfish
endif

### Installation dir definitions
PREFIX = /usr/local
BINDIR = $(PREFIX)/bin

### Built-in benchmark for pgo-builds
ifeq ($(SDE_PATH),)
	PGOBENCH = ./$(EXE) bench
else
	PGOBENCH = $(SDE_PATH) -- ./$(EXE) bench
endif

### Source and object files
SRCS = benchmark.cpp bitbase.cpp bitboard.cpp endgame.cpp evaluate.cpp main.cpp \
	material.cpp mate_table.cpp mate_table_export.cpp misc.cpp movegen.cpp movepick.cpp pawns.cpp position.cpp psqt.cpp \
	search.cpp tds.cpp thread.cpp timeman.cpp tt.cpp uci.cpp ucioption.cpp tune.cpp syzygy/tbprobe.cpp \
	nnue/evaluate_nnue.cpp nnue/features/half_ka_v2.cpp \
	partner.cpp parser.cpp piece.cpp variant.cpp xboard.cpp \
	nnue/features/half_ka_v2_variants.cpp

# Optional training tools are linked into the executable.
ifeq ($(binz),yes)
	DATAGEN_SRCS = tools/training_data_generator.cpp tools/opening_book.cpp \
		tools/sfen_packer.cpp tools/binz_sfen_stream.cpp
	ZSTD_CFLAGS ?= $(shell pkg-config --cflags libzstd)
	ZSTD_LIBS ?= $(shell pkg-config --libs libzstd)
	DATAGEN_FLAGS = -DUSE_ZSTD -I. $(ZSTD_CFLAGS)
	ifeq ($(largedata),yes)
		DATAGEN_FLAGS += -DDATA_SIZE=1024
	else
		DATAGEN_FLAGS += -DDATA_SIZE=512
	endif
endif

DATAGEN_OBJS = $(notdir $(DATAGEN_SRCS:.cpp=.o))
OBJS = $(notdir $(SRCS:.cpp=.o)) $(DATAGEN_OBJS)

VPATH = syzygy:nnue:nnue/features:tools

### Establish the operating system name
KERNEL = $(shell uname -s)
ifeq ($(KERNEL),Linux)
	OS = $(shell uname -o)
endif

### ==========================================================================
### Section 2. High-level Configuration
### ==========================================================================
#
# flag                --- Comp switch      --- Description
# ----------------------------------------------------------------------------
#
# debug = yes/no      --- -DNDEBUG         --- Enable/Disable debug mode
# sanitize = none/<sanitizer> ... (-fsanitize )
#                     --- ( undefined )    --- enable undefined behavior checks
#                     --- ( thread    )    --- enable threading error checks
#                     --- ( address   )    --- enable memory access checks
#                     --- ...etc...        --- see compiler documentation for supported sanitizers
# optimize = yes/no   --- (-O3/-fast etc.) --- Enable/Disable optimizations
# arch = (name)       --- (-arch)          --- Target architecture
# bits = 64/32        --- -DIS_64BIT       --- 64-/32-bit operating system
# prefetch = yes/no   --- -DUSE_PREFETCH   --- Use prefetch asm-instruction
# popcnt = yes/no     --- -DUSE_POPCNT     --- Use popcnt asm-instruction
# pext = yes/no       --- -DUSE_PEXT       --- Use pext x86_64 asm-instruction
# sse = yes/no        --- -msse            --- Use Intel Streaming SIMD Extensions
# mmx = yes/no        --- -mmmx            --- Use Intel MMX instructions
# sse2 = yes/no       --- -msse2           --- Use Intel Streaming SIMD Extensions 2
# ssse3 = yes/no      --- -mssse3          --- Use Intel Supplemental Streaming SIMD Extensions 3
# sse41 = yes/no      --- -msse4.1         --- Use Intel Streaming SIMD Extensions 4.1
# avx2 = yes/no       --- -mavx2           --- Use Intel Advanced Vector Extensions 2
# avx512 = yes/no     --- -mavx512bw       --- Use Intel Advanced Vector Extensions 512
# vnni256 = yes/no    --- -mavx512vnni     --- Use Intel Vector Neural Network Instructions 256
# vnni512 = yes/no    --- -mavx512vnni     --- Use Intel Vector Neural Network Instructions 512
# neon = yes/no       --- -DUSE_NEON       --- Use ARM SIMD architecture
#
# Note that Makefile is space sensitive, so when adding new architectures
# or modifying existing flags, you have to make sure there are no extra spaces
# at the end of the line for flag values.
#
# Example of use for these flags:
# make build ARCH=x86-64-avx512 debug=on sanitize="address undefined"


### 2.1. General and architecture defaults
largeboards = no
board_files = 8
board_ranks = 8
runtime_bb_geometry = no
runtime_piece_slots = no
all = no
precomputedmagics = yes
tiledmagics = no
nnue = no
load_net = $(if $(filter $(nnue),yes),net)

ifeq ($(runtime_piece_slots),yes)
ifneq ($(runtime_bb_geometry),yes)
$(error runtime_piece_slots=yes requires runtime_bb_geometry=yes)
endif
override piece_slots = 256
else ifneq ($(runtime_piece_slots),no)
$(error runtime_piece_slots must be yes or no)
endif

include $(dir $(lastword $(MAKEFILE_LIST)))build_features.mk

ifeq ($(ARCH),)
   ARCH = x86-64-modern
   help_skip_sanity = yes
endif
# explicitly check for the list of supported architectures (as listed with make help),
# the user can override with `make ARCH=x86-32-vnni256 SUPPORTED_ARCH=true`
ifeq ($(ARCH), $(filter $(ARCH), \
                 x86-64-vnni512 x86-64-vnni256 x86-64-avx512 x86-64-bmi2 x86-64-avx2 \
                 x86-64-sse41-popcnt x86-64-modern x86-64-ssse3 x86-64-sse3-popcnt \
                 x86-64 x86-32-sse41-popcnt x86-32-sse2 x86-32 ppc-64 ppc-32 e2k \
                 armv7 armv7-neon armv8 apple-silicon general-64 general-32))
   SUPPORTED_ARCH=true
else
   SUPPORTED_ARCH=false
endif

optimize = yes
debug = no
sanitize = none
bits = 64
prefetch = no
popcnt = no
pext = no
sse = no
mmx = no
sse2 = no
ssse3 = no
sse41 = no
avx2 = no
avx512 = no
vnni256 = no
vnni512 = no
neon = no
STRIP = strip

### 2.2 Architecture specific

ifeq ($(findstring x86,$(ARCH)),x86)

# x86-32/64

ifeq ($(findstring x86-32,$(ARCH)),x86-32)
	arch = i386
	bits = 32
	sse = yes
	mmx = yes
else
	arch = x86_64
	sse = yes
	sse2 = yes
endif

ifeq ($(findstring -sse,$(ARCH)),-sse)
	sse = yes
endif

ifeq ($(findstring -popcnt,$(ARCH)),-popcnt)
	popcnt = yes
endif

ifeq ($(findstring -mmx,$(ARCH)),-mmx)
	mmx = yes
endif

ifeq ($(findstring -sse2,$(ARCH)),-sse2)
	sse = yes
	sse2 = yes
endif

ifeq ($(findstring -ssse3,$(ARCH)),-ssse3)
	sse = yes
	sse2 = yes
	ssse3 = yes
endif

ifeq ($(findstring -sse41,$(ARCH)),-sse41)
	sse = yes
	sse2 = yes
	ssse3 = yes
	sse41 = yes
endif

ifeq ($(findstring -modern,$(ARCH)),-modern)
	popcnt = yes
	sse = yes
	sse2 = yes
	ssse3 = yes
	sse41 = yes
endif

ifeq ($(findstring -avx2,$(ARCH)),-avx2)
	popcnt = yes
	sse = yes
	sse2 = yes
	ssse3 = yes
	sse41 = yes
	avx2 = yes
endif

ifeq ($(findstring -bmi2,$(ARCH)),-bmi2)
	popcnt = yes
	sse = yes
	sse2 = yes
	ssse3 = yes
	sse41 = yes
	avx2 = yes
	pext = yes
endif

ifeq ($(findstring -avx512,$(ARCH)),-avx512)
	popcnt = yes
	sse = yes
	sse2 = yes
	ssse3 = yes
	sse41 = yes
	avx2 = yes
	pext = yes
	avx512 = yes
endif

ifeq ($(findstring -vnni256,$(ARCH)),-vnni256)
	popcnt = yes
	sse = yes
	sse2 = yes
	ssse3 = yes
	sse41 = yes
	avx2 = yes
	pext = yes
	vnni256 = yes
endif

ifeq ($(findstring -vnni512,$(ARCH)),-vnni512)
	popcnt = yes
	sse = yes
	sse2 = yes
	ssse3 = yes
	sse41 = yes
	avx2 = yes
	pext = yes
	avx512 = yes
	vnni512 = yes
endif

ifeq ($(sse),yes)
	prefetch = yes
endif

# 64-bit pext is not available on x86-32
ifeq ($(bits),32)
	pext = no
endif

else

# all other architectures

ifeq ($(ARCH),general-32)
	arch = any
	bits = 32
endif

ifeq ($(ARCH),general-64)
	arch = any
endif

ifeq ($(ARCH),armv7)
	arch = armv7
	prefetch = yes
	bits = 32
endif

ifeq ($(ARCH),armv7-neon)
	arch = armv7
	prefetch = yes
	popcnt = yes
	neon = yes
	bits = 32
endif

ifeq ($(ARCH),armv8)
	arch = armv8
	prefetch = yes
	popcnt = yes
	neon = yes
endif

ifeq ($(ARCH),apple-silicon)
	arch = arm64
	prefetch = yes
	popcnt = yes
	neon = yes
endif

ifeq ($(ARCH),ppc-32)
	arch = ppc
	bits = 32
endif

ifeq ($(ARCH),ppc-64)
	arch = ppc64
	popcnt = yes
	prefetch = yes
endif

ifeq ($(findstring e2k,$(ARCH)),e2k)
	arch = e2k
	mmx = yes
	bits = 64
	sse = yes
	sse2 = yes
	ssse3 = yes
	sse41 = yes
	popcnt = yes
endif

endif

# Disable precomputed magics when 64-bit PEXT is available
ifeq ($(pext),yes)
	precomputedmagics = no
endif

### ==========================================================================
### Section 3. Low-level Configuration
### ==========================================================================

### 3.1 Selecting compiler (default = gcc)
CXXFLAGS += -Wall -Wcast-qual -fno-exceptions -std=c++17 $(EXTRACXXFLAGS)
DEPENDFLAGS += -std=c++17
LDFLAGS += $(EXTRALDFLAGS)

# Ignore warning due to missing profile information from unused NNUE features
CXXFLAGS += -Wno-profile-instr-out-of-date

shell_quote = '$(subst ','"'"',$(1))'

# largeboards=yes is the historical fixed 12x10 preset.
ifneq ($(largeboards),no)
	override board_files = 12
	override board_ranks = 10
endif

requested_board_files := $(board_files)
requested_board_ranks := $(board_ranks)

ifneq ($(bitboard_size),)
ifneq ($(words $(bitboard_size)),1)
$(error bitboard_size must be 64, 128, 192, or 256)
endif
ifeq ($(filter 64 128 192 256,$(bitboard_size)),)
$(error bitboard_size must be 64, 128, 192, or 256)
endif
endif

ifeq ($(runtime_bb_geometry),yes)
	profile_bits := $(or $(bitboard_size),128)
	profile_slots := $(if $(filter 64 128,$(profile_bits)),64 128,$(if $(filter 192,$(profile_bits)),64 128 192,64 128 192 256))
ifeq ($(runtime_piece_slots),yes)
CXXFLAGS += -DFSF_RUNTIME_PIECE_SLOTS
else ifeq ($(filter $(effective_piece_slots),$(profile_slots)),)
$(error piece_slots is unsupported for runtime bitboard_size=$(profile_bits))
endif
	profile_board := b$(profile_bits)
	CXXFLAGS += -DFSF_VARIANT_STRIDE -DBOARD_FILES=16 -DBOARD_RANKS=16 -DBOARD_SQUARES=$(profile_bits)
	override precomputedmagics = no
else ifeq ($(runtime_bb_geometry),no)
	# For the 64- through 256-bit profiles, fill as many ranks as fit
	# at the requested stride. Larger fixed boards keep their exact size.
	fixed_geometry := $(shell awk -v files=$(call shell_quote,$(requested_board_files)) \
	    -v ranks=$(call shell_quote,$(requested_board_ranks)) \
	    -v bits=$(call shell_quote,$(bitboard_size)) 'BEGIN { \
	        if (files !~ /^[1-9][0-9]*$$/ || ranks !~ /^[1-9][0-9]*$$/ \
	            || files < 8 || files > 36 || ranks < 8 || ranks > 48 || files * ranks > 1296) exit; \
	        cells = files * ranks; \
	        if (bits && cells > bits) exit; \
	        if (!bits) bits = 64 * int((cells + 63) / 64); \
	        print (bits <= 256 ? int(bits / files) : ranks), bits; \
	    }')
ifeq ($(fixed_geometry),)
ifneq ($(bitboard_size),)
$(error Fixed board $(requested_board_files)x$(requested_board_ranks) must fit in bitboard_size=$(bitboard_size) and satisfy the fixed board limits)
else
$(error Fixed board requires 8–36 files, 8–48 ranks, and at most 1296 cells)
endif
endif
	override board_ranks := $(word 1,$(fixed_geometry))
	profile_bits := $(word 2,$(fixed_geometry))
	profile_board := $(board_files)x$(board_ranks)
	CXXFLAGS += -DBOARD_FILES=$(board_files) -DBOARD_RANKS=$(board_ranks)
	# Only the fixed two-word profiles use the precomputed magic tables.
ifneq ($(profile_bits),128)
	override precomputedmagics = no
else ifeq ($(precomputedmagics),yes)
	CXXFLAGS += -DPRECOMPUTED_MAGICS
endif
else
$(error runtime_bb_geometry must be yes or no)
endif
FSF_ARTIFACT_NAME = fsf-$(profile_board)-p$(effective_piece_slots)

# Embed and enable NNUE
ifeq ($(nnue),no)
	CXXFLAGS += -DNNUE_EMBEDDING_OFF
endif

# Enable all variants, even heavyweight ones like duck and amazons
ifneq ($(all),no)
	CXXFLAGS += -DALLVARS
endif

ifeq ($(COMP),)
	COMP=gcc
endif

ifeq ($(COMP),gcc)
	comp=gcc
	CXX=g++
	CXXFLAGS += -Wextra -Wshadow
	ifeq ($(board_files)x$(board_ranks),8x8)
		CXXFLAGS += -pedantic
	endif

	ifeq ($(arch),$(filter $(arch),armv7 armv8))
		ifeq ($(OS),Android)
			CXXFLAGS += -m$(bits)
			LDFLAGS += -m$(bits)
		endif
	else
		CXXFLAGS += -m$(bits)
		LDFLAGS += -m$(bits)
	endif

	ifeq ($(arch),$(filter $(arch),armv7))
		LDFLAGS += -latomic
	endif

	ifneq ($(KERNEL),Darwin)
	   LDFLAGS += -Wl,--no-as-needed
	endif
endif

ifeq ($(COMP),mingw)
	comp=mingw

	ifeq ($(KERNEL),Linux)
		ifeq ($(bits),64)
			ifeq ($(shell which x86_64-w64-mingw32-c++-posix),)
				CXX=x86_64-w64-mingw32-c++
			else
				CXX=x86_64-w64-mingw32-c++-posix
			endif
		else
			ifeq ($(shell which i686-w64-mingw32-c++-posix),)
				CXX=i686-w64-mingw32-c++
			else
				CXX=i686-w64-mingw32-c++-posix
			endif
		endif
	else
		CXX=g++
	endif

	CXXFLAGS += -Wextra -Wshadow
	LDFLAGS += -static
endif

ifeq ($(COMP),icc)
	comp=icc
	CXX=icpc
	CXXFLAGS += -diag-disable 1476,10120 -Wcheck -Wabi -Wdeprecated -strict-ansi
endif

ifeq ($(COMP),clang)
	comp=clang
	CXX=clang++
	CXXFLAGS += -pedantic -Wextra -Wshadow

	ifneq ($(KERNEL),Darwin)
	ifneq ($(KERNEL),OpenBSD)
	ifneq ($(KERNEL),FreeBSD)
		LDFLAGS += -latomic
	endif
	endif
	endif

	ifeq ($(arch),$(filter $(arch),armv7 armv8))
		ifeq ($(OS),Android)
			CXXFLAGS += -m$(bits)
			LDFLAGS += -m$(bits)
		endif
	else
		CXXFLAGS += -m$(bits)
		LDFLAGS += -m$(bits)
	endif
endif

ifeq ($(KERNEL),Darwin)
	CXXFLAGS += -arch $(arch) -mmacosx-version-min=10.14
	LDFLAGS += -arch $(arch) -mmacosx-version-min=10.14
	XCRUN = xcrun
endif

# To cross-compile for Android, NDK version r21 or later is recommended.
# In earlier NDK versions, you'll need to pass -fno-addrsig if using GNU binutils.
# Currently we don't know how to make PGO builds with the NDK yet.
ifeq ($(COMP),ndk)
	CXXFLAGS += -stdlib=libc++ -fPIE
	comp=clang
	ifeq ($(arch),armv7)
		CXX=armv7a-linux-androideabi16-clang++
		CXXFLAGS += -mthumb -march=armv7-a -mfloat-abi=softfp -mfpu=neon
		STRIP=arm-linux-androideabi-strip
	endif
	ifeq ($(arch),armv8)
		CXX=aarch64-linux-android21-clang++
		STRIP=aarch64-linux-android-strip
	endif
	LDFLAGS += -static-libstdc++ -pie -lm -latomic
endif

ifeq ($(comp),icc)
	profile_make = icc-profile-make
	profile_use = icc-profile-use
else ifeq ($(comp),clang)
	profile_make = clang-profile-make
	profile_use = clang-profile-use
else
	profile_make = gcc-profile-make
	profile_use = gcc-profile-use
endif

### Travis CI script uses COMPILER to overwrite CXX
ifdef COMPILER
	COMPCXX=$(COMPILER)
endif

### Allow overwriting CXX from command line
ifdef COMPCXX
	CXX=$(COMPCXX)
endif

### Sometimes gcc is really clang
ifeq ($(COMP),gcc)
	gccversion = $(shell $(CXX) --version)
	gccisclang = $(findstring clang,$(gccversion))
	ifneq ($(gccisclang),)
		profile_make = clang-profile-make
		profile_use = clang-profile-use
	endif
endif

### On mingw use Windows threads, otherwise POSIX
ifneq ($(comp),mingw)
	CXXFLAGS += -DUSE_PTHREADS
	# On Android Bionic's C library comes with its own pthread implementation bundled in
	ifneq ($(OS),Android)
		# Haiku has pthreads in its libroot, so only link it in on other platforms
		ifneq ($(KERNEL),Haiku)
			ifneq ($(COMP),ndk)
				LDFLAGS += -lpthread
			endif
		endif
	endif
endif

### 3.2.1 Debugging
ifeq ($(debug),no)
	CXXFLAGS += -DNDEBUG
else
	CXXFLAGS += -g
endif

### 3.2.2 Debugging with undefined behavior sanitizers
ifneq ($(sanitize),none)
        CXXFLAGS += -g3 $(addprefix -fsanitize=,$(sanitize))
        LDFLAGS += $(addprefix -fsanitize=,$(sanitize))
endif

### 3.3 Optimization
ifeq ($(optimize),yes)

	CXXFLAGS += -O3 -fno-strict-aliasing

	ifeq ($(comp),gcc)
		ifeq ($(OS), Android)
			CXXFLAGS += -fno-gcse -mthumb -march=armv7-a -mfloat-abi=softfp
		endif
	endif

	ifeq ($(comp),$(filter $(comp),gcc clang icc))
		ifeq ($(KERNEL),Darwin)
			CXXFLAGS += -mdynamic-no-pic
		endif
	endif

	ifeq ($(comp),clang)
		clangmajorversion = $(shell $(CXX) -dumpversion 2>/dev/null | cut -f1 -d.)
		ifeq ($(shell expr $(clangmajorversion) \< 16),1)
			CXXFLAGS += -fexperimental-new-pass-manager
		endif
	endif
endif

### 3.4 Bits
ifeq ($(bits),64)
	CXXFLAGS += -DIS_64BIT
endif

### 3.5 prefetch
ifeq ($(prefetch),yes)
	ifeq ($(sse),yes)
		CXXFLAGS += -msse
	endif
else
	CXXFLAGS += -DNO_PREFETCH
endif

### 3.6 popcnt
ifeq ($(popcnt),yes)
	ifeq ($(arch),$(filter $(arch),ppc64 armv7 armv8 arm64))
		CXXFLAGS += -DUSE_POPCNT
	else ifeq ($(comp),icc)
		CXXFLAGS += -msse3 -DUSE_POPCNT
	else
		CXXFLAGS += -msse3 -mpopcnt -DUSE_POPCNT
	endif
endif

ifeq ($(avx2),yes)
	CXXFLAGS += -DUSE_AVX2
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -mavx2 -mbmi
	endif
endif

ifeq ($(avx512),yes)
	CXXFLAGS += -DUSE_AVX512
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -mavx512f -mavx512bw
	endif
endif

ifeq ($(vnni256),yes)
	CXXFLAGS += -DUSE_VNNI
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -mavx512f -mavx512bw -mavx512vnni -mavx512dq -mavx512vl -mprefer-vector-width=256
	endif
endif

ifeq ($(vnni512),yes)
	CXXFLAGS += -DUSE_VNNI
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -mavx512vnni -mavx512dq -mavx512vl
	endif
endif

ifeq ($(sse41),yes)
	CXXFLAGS += -DUSE_SSE41
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -msse4.1
	endif
endif

ifeq ($(ssse3),yes)
	CXXFLAGS += -DUSE_SSSE3
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -mssse3
	endif
endif

ifeq ($(sse2),yes)
	CXXFLAGS += -DUSE_SSE2
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -msse2
	endif
endif

ifeq ($(mmx),yes)
	CXXFLAGS += -DUSE_MMX
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -mmmx
	endif
endif

ifeq ($(neon),yes)
	CXXFLAGS += -DUSE_NEON
	ifeq ($(KERNEL),Linux)
	ifneq ($(COMP),ndk)
	ifneq ($(arch),armv8)
		CXXFLAGS += -mfpu=neon
	endif
	endif
	endif
endif

### 3.7 pext
ifeq ($(pext),yes)
	CXXFLAGS += -DUSE_PEXT
	ifeq ($(comp),$(filter $(comp),gcc clang mingw))
		CXXFLAGS += -mbmi2
	endif
endif

### 3.9 Link Time Optimization
### This is a mix of compile and link time options because the lto link phase
### needs access to the optimization flags.
ifeq ($(optimize),yes)
ifeq ($(debug), no)
	ifeq ($(comp),clang)
		CXXFLAGS += -flto
		ifneq ($(findstring MINGW,$(KERNEL)),)
			CXXFLAGS += -fuse-ld=lld
		else ifneq ($(findstring MSYS,$(KERNEL)),)
			CXXFLAGS += -fuse-ld=lld
		endif
		LDFLAGS += $(CXXFLAGS)

# GCC and CLANG use different methods for parallelizing LTO and CLANG pretends to be
# GCC on some systems.
	else ifeq ($(comp),gcc)
	ifeq ($(gccisclang),)
		CXXFLAGS += -flto
		LDFLAGS += $(CXXFLAGS) -flto=jobserver
		ifneq ($(findstring MINGW,$(KERNEL)),)
			LDFLAGS += -save-temps
		else ifneq ($(findstring MSYS,$(KERNEL)),)
			LDFLAGS += -save-temps
		endif
	else
		CXXFLAGS += -flto
		LDFLAGS += $(CXXFLAGS)
	endif

# To use LTO and static linking on windows, the tool chain requires a recent gcc:
# gcc version 10.1 in msys2 or TDM-GCC version 9.2 are known to work, older might not.
# So, only enable it for a cross from Linux by default.
	else ifeq ($(comp),mingw)
	ifeq ($(KERNEL),Linux)
	ifneq ($(arch),i386)
		CXXFLAGS += -flto
		LDFLAGS += $(CXXFLAGS) -flto=jobserver
	endif
	endif
	endif
endif
endif

### 3.10 Android 5 can only run position independent executables. Note that this
### breaks Android 4.0 and earlier.
ifeq ($(OS), Android)
	CXXFLAGS += -fPIE
	LDFLAGS += -fPIE -pie
endif

### ==========================================================================
### Section 4. Public Targets
### ==========================================================================


help:
	@echo ""
	@echo "To compile stockfish, type: "
	@echo ""
	@echo "make target ARCH=arch [COMP=compiler] [COMPCXX=cxx]"
	@echo ""
	@echo "Supported targets:"
	@echo ""
	@echo "help                    > Display architecture details"
	@echo "build                   > Standard build"
	@echo "net                     > Download the default nnue net"
	@echo "profile-build           > Faster build (with profile-guided optimization)"
	@echo "strip                   > Strip executable"
	@echo "install                 > Install executable"
	@echo "clean                   > Clean up"
	@echo ""
	@echo "Supported archs:"
	@echo ""
	@echo "x86-64-vnni512          > x86 64-bit with vnni support 512bit wide"
	@echo "x86-64-vnni256          > x86 64-bit with vnni support 256bit wide"
	@echo "x86-64-avx512           > x86 64-bit with avx512 support"
	@echo "x86-64-bmi2             > x86 64-bit with bmi2 support"
	@echo "x86-64-avx2             > x86 64-bit with avx2 support"
	@echo "x86-64-sse41-popcnt     > x86 64-bit with sse41 and popcnt support"
	@echo "x86-64-modern           > common modern CPU, currently x86-64-sse41-popcnt"
	@echo "x86-64-ssse3            > x86 64-bit with ssse3 support"
	@echo "x86-64-sse3-popcnt      > x86 64-bit with sse3 and popcnt support"
	@echo "x86-64                  > x86 64-bit generic (with sse2 support)"
	@echo "x86-32-sse41-popcnt     > x86 32-bit with sse41 and popcnt support"
	@echo "x86-32-sse2             > x86 32-bit with sse2 support"
	@echo "x86-32                  > x86 32-bit generic (with mmx and sse support)"
	@echo "ppc-64                  > PPC 64-bit"
	@echo "ppc-32                  > PPC 32-bit"
	@echo "armv7                   > ARMv7 32-bit"
	@echo "armv7-neon              > ARMv7 32-bit with popcnt and neon"
	@echo "armv8                   > ARMv8 64-bit with popcnt and neon"
	@echo "e2k                     > Elbrus 2000"
	@echo "apple-silicon           > Apple silicon ARM64"
	@echo "general-64              > unspecified 64-bit"
	@echo "general-32              > unspecified 32-bit"
	@echo ""
	@echo "Supported compilers:"
	@echo ""
	@echo "gcc                     > Gnu compiler (default)"
	@echo "mingw                   > Gnu compiler with MinGW under Windows"
	@echo "clang                   > LLVM Clang compiler"
	@echo "icc                     > Intel compiler"
	@echo "ndk                     > Google NDK to cross-compile for Android"
	@echo ""
	@echo "Simple examples. If you don't know what to do, you likely want to run: "
	@echo ""
	@echo "make -j build ARCH=x86-64  (A portable, slow compile for 64-bit systems)"
	@echo "make -j build ARCH=x86-32  (A portable, slow compile for 32-bit systems)"
	@echo ""
	@echo "Advanced examples, for experienced users looking for performance: "
	@echo ""
	@echo "make    help  ARCH=x86-64-bmi2"
	@echo "make -j profile-build ARCH=x86-64-bmi2 COMP=gcc COMPCXX=g++-9.0"
	@echo "make -j build ARCH=x86-64-ssse3 COMP=clang"
	@echo ""
	@echo "-------------------------------"
ifeq ($(SUPPORTED_ARCH)$(help_skip_sanity), true)
	@echo "The selected architecture $(ARCH) will enable the following configuration: "
	@$(MAKE) ARCH=$(ARCH) COMP=$(COMP) config-sanity
else
	@echo "Specify a supported architecture with the ARCH option for more details"
	@echo ""
	@echo "-------------------------------"
	@echo "Embed and enable NNUE by default: "
	@echo ""
	@echo "make build ARCH=x86-64 nnue=yes"
	@echo ""
	@echo "-------------------------------"
	@echo "Version for large boards: "
	@echo ""
	@echo "make build ARCH=x86-64 COMP=gcc largeboards=yes"
	@echo "make dll_decompressor ARCH=x86-64-bmi2 board_files=9 board_ranks=14 piece_slots=64"
	@echo "make dll_decompressor COMP=mingw ARCH=x86-64-bmi2 runtime_bb_geometry=yes bitboard_size=128 piece_slots=64"
	@echo "runtime_piece_slots=yes: select 64 through 256 active slots per variant with 256-slot backing"
	@echo "binz=yes: include the training data generator (requires libzstd)"
	@echo "largedata=yes: enable 1024-bit packed SFEN records for datagen"
	@echo "runtime_bb_geometry=no (default): fixed board with board_files and board_ranks"
	@echo "For a fixed board, bitboard_size=64/128/192/256 can set the capacity instead"
	@echo "runtime_bb_geometry=yes: up to 16 files and ranks within bitboard_size"
	@echo "Runtime piece slots: 64 or 128 for all profiles, 192 and 256 where capacity permits"
	@echo "make build ARCH=x86-64 board_files=16 board_ranks=8"
	@echo "make build ARCH=x86-64 board_files=25 board_ranks=25 piece_slots=512 gating=no"
	@echo "make build ARCH=x86-64 board_files=36 board_ranks=36 piece_slots=512 gating=no"
	@echo "Above 640 cells: continuation history and speculative cycle detection are disabled."
	@echo "Above 384 cells: wide classical scores, lazy capture history and factored Lion masks."
	@echo ""
	@echo "Include all variants (adds Game of the Amazons): "
	@echo ""
	@echo "make build ARCH=x86-64 largeboards=yes all=yes"
	@echo ""
endif


.PHONY: help build dll_decompressor profile-build strip install clean net objclean profileclean \
        config-sanity icc-profile-use icc-profile-make gcc-profile-use gcc-profile-make \
        clang-profile-use clang-profile-make

build: $(load_net) config-sanity
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) all

profile-build: $(load_net) config-sanity objclean profileclean
	@echo ""
	@echo "Step 1/4. Building instrumented executable ..."
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) $(profile_make)
	@echo ""
	@echo "Step 2/4. Running benchmark for pgo-build ..."
	$(PGOBENCH) > /dev/null
	@echo ""
	@echo "Step 3/4. Building optimized executable ..."
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) objclean
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) $(profile_use)
	@echo ""
	@echo "Step 4/4. Deleting profile data ..."
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) profileclean

strip:
	$(STRIP) $(EXE)

install:
	-mkdir -p -m 755 $(BINDIR)
	-cp $(EXE) $(BINDIR)
	-strip $(BINDIR)/$(EXE)

# clean all
clean: objclean profileclean
	@rm -rf .dll-decompressor
	@rm -f libbinz_replay.so libbinz_replay.dylib libbinz_replay.dll fsf-bb*-*.so fsf-bb*-*.dylib fsf-bb*-*.dll
	@rm -f fsf-*-p*.so fsf-*-p*.dylib fsf-*-p*.dll
	@rm -f .depend .build-config .build-config.tmp .build-config-version .build-config-version.tmp *.d *~ core

# evaluation network (nnue)
net:
	$(eval nnuenet := $(shell grep EvalFileDefaultName evaluate.h | grep define | sed 's/.*\(nn-[a-z0-9]\{12\}.nnue\).*/\1/'))
	@echo "Default net: $(nnuenet)"
	$(eval nnuedownloadurl1 := https://tests.stockfishchess.org/api/nn/$(nnuenet))
	$(eval nnuedownloadurl2 := https://github.com/official-stockfish/networks/raw/master/$(nnuenet))
	$(eval curl_or_wget := $(shell if hash curl 2>/dev/null; then echo "curl -skL"; elif hash wget 2>/dev/null; then echo "wget -qO-"; fi))
	@if [ "x$(curl_or_wget)" = "x" ]; then \
	    echo "Automatic download failed: neither curl nor wget is installed. Install one of these tools or download the net manually"; exit 1; \
        fi
	$(eval shasum_command := $(shell if hash shasum 2>/dev/null; then echo "shasum -a 256 "; elif hash sha256sum 2>/dev/null; then echo "sha256sum "; fi))
	@if [ "x$(shasum_command)" = "x" ]; then \
            echo "shasum / sha256sum not found, skipping net validation"; \
        fi
	@for nnuedownloadurl in "$(nnuedownloadurl1)" "$(nnuedownloadurl2)"; do \
	   if test -f "$(nnuenet)"; then \
	      echo "$(nnuenet) available."; \
	   else \
	      if [ "x$(curl_or_wget)" != "x" ]; then \
	         echo "Downloading $${nnuedownloadurl}"; $(curl_or_wget) $${nnuedownloadurl} > $(nnuenet);\
	      fi; \
	   fi; \
	   if [ "x$(shasum_command)" != "x" ]; then \
	      if [ "$(nnuenet)" != "nn-"`$(shasum_command) $(nnuenet) | cut -c1-12`".nnue" ]; then \
	         echo "Removing failed download"; rm -f $(nnuenet); \
	      else \
	         echo "Network validated"; break; \
	      fi; \
	   fi; \
	done
	@if ! test -f "$(nnuenet)"; then \
	    echo "Failed to download $(nnuenet)."; \
	fi

# clean binaries and objects
objclean:
	@rm -f $(EXE) *.o ./syzygy/*.o ./nnue/*.o ./nnue/features/*.o

# clean auxiliary profiling files
profileclean:
	@rm -rf profdir
	@rm -f bench.txt *.gcda *.gcno ./syzygy/*.gcda ./nnue/*.gcda ./nnue/features/*.gcda *.s
	@rm -f stockfish.profdata *.profraw
	@rm -f $(EXE).lto_wrapper_args $(EXE).ltrans.out
	@rm -f ./-lstdc++.res

default:
	help

### ==========================================================================
### Section 5. Private Targets
### ==========================================================================

all: $(EXE) .depend

config-sanity: $(load_net)
	@echo ""
	@echo "Config:"
	@echo "debug: '$(debug)'"
	@echo "sanitize: '$(sanitize)'"
	@echo "optimize: '$(optimize)'"
	@echo "arch: '$(arch)'"
	@echo "bits: '$(bits)'"
	@echo "kernel: '$(KERNEL)'"
	@echo "os: '$(OS)'"
	@echo "prefetch: '$(prefetch)'"
	@echo "popcnt: '$(popcnt)'"
	@echo "pext: '$(pext)'"
	@echo "sse: '$(sse)'"
	@echo "mmx: '$(mmx)'"
	@echo "sse2: '$(sse2)'"
	@echo "ssse3: '$(ssse3)'"
	@echo "sse41: '$(sse41)'"
	@echo "avx2: '$(avx2)'"
	@echo "avx512: '$(avx512)'"
	@echo "vnni256: '$(vnni256)'"
	@echo "vnni512: '$(vnni512)'"
	@echo "neon: '$(neon)'"
	@echo ""
	@echo "Fairy-Stockfish specific:"
	@echo "largeboards: '$(largeboards)'"
	@echo "runtime_bb_geometry: '$(runtime_bb_geometry)'"
	@echo "bitboard capacity: '$(profile_bits)'"
	@echo "requested_board_files: '$(requested_board_files)'"
	@echo "requested_board_ranks: '$(requested_board_ranks)'"
	@echo "board_files: '$(board_files)'"
	@echo "board_ranks: '$(board_ranks)'"
	@echo "piece_slots requested: '$(piece_slots)' effective: '$(effective_piece_slots)'"
	@echo "gating: '$(gating)'"
	@echo "all: '$(all)'"
	@echo "precomputedmagics: '$(precomputedmagics)'"
	@echo "tiledmagics: '$(tiledmagics)'"
	@echo "nnue: '$(nnue)'"
	@echo ""
	@echo "Flags:"
	@echo "CXX: $(CXX)"
	@echo "CXXFLAGS: $(CXXFLAGS)"
	@echo "LDFLAGS: $(LDFLAGS)"
	@echo ""
	@echo "Testing config sanity. If this fails, try 'make help' ..."
	@echo ""
	@test "$(debug)" = "yes" || test "$(debug)" = "no"
	@test "$(optimize)" = "yes" || test "$(optimize)" = "no"
	@test "$(SUPPORTED_ARCH)" = "true"
	@test "$(arch)" = "any" || test "$(arch)" = "x86_64" || test "$(arch)" = "i386" || \
	 test "$(arch)" = "ppc64" || test "$(arch)" = "ppc" || test "$(arch)" = "e2k" || \
	 test "$(arch)" = "armv7" || test "$(arch)" = "armv8" || test "$(arch)" = "arm64"
	@test "$(bits)" = "32" || test "$(bits)" = "64"
	@test "$(prefetch)" = "yes" || test "$(prefetch)" = "no"
	@test "$(popcnt)" = "yes" || test "$(popcnt)" = "no"
	@test "$(pext)" = "yes" || test "$(pext)" = "no"
	@test "$(tiledmagics)" = "yes" || test "$(tiledmagics)" = "no"
	@test "$(sse)" = "yes" || test "$(sse)" = "no"
	@test "$(mmx)" = "yes" || test "$(mmx)" = "no"
	@test "$(sse2)" = "yes" || test "$(sse2)" = "no"
	@test "$(ssse3)" = "yes" || test "$(ssse3)" = "no"
	@test "$(sse41)" = "yes" || test "$(sse41)" = "no"
	@test "$(avx2)" = "yes" || test "$(avx2)" = "no"
	@test "$(avx512)" = "yes" || test "$(avx512)" = "no"
	@test "$(vnni256)" = "yes" || test "$(vnni256)" = "no"
	@test "$(vnni512)" = "yes" || test "$(vnni512)" = "no"
	@test "$(neon)" = "yes" || test "$(neon)" = "no"
	@test "$(comp)" = "gcc" || test "$(comp)" = "icc" || test "$(comp)" = "mingw" || test "$(comp)" = "clang" \
	|| test "$(comp)" = "armv7a-linux-androideabi16-clang"  || test "$(comp)" = "aarch64-linux-android21-clang"

mate_table.o: mate_table.h mate_table_storage.h mate_table_two.h mate_table_four.h mate_table_five.h mate_table_export.h mate_table_bin.h compact_training_record.h
mate_table_export.o: mate_table_export.h mate_table_bin.h compact_training_record.h

$(EXE): $(OBJS)
	+$(CXX) -o $@ $(OBJS) $(LDFLAGS) $(if $(DATAGEN_SRCS),$(ZSTD_LIBS))

# Objects from different type capacities, board geometries or feature flags
# must never be mixed. Only change the stamp's mtime when configuration changes.
.PHONY: FORCE
FORCE:
.build-config: FORCE
	@printf '%s\n' $(call shell_quote,$(CXX) $(CXXFLAGS) $(DATAGEN_FLAGS) | $(LDFLAGS) $(if $(DATAGEN_SRCS),$(ZSTD_LIBS))) > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv -f $@.tmp $@

$(OBJS): .build-config
$(OBJS): private CXXFLAGS += $(DATAGEN_FLAGS)
$(DATAGEN_OBJS): private CXXFLAGS += -MMD -MP

# Source archives can be unpacked inside an unrelated Git checkout.
build_git_sha = $(shell if prefix=$$(git -C .. rev-parse --show-prefix 2>/dev/null) && \
    [ -z "$$prefix" ]; then git -C .. rev-parse HEAD 2>/dev/null; fi)
BUILD_GIT_SHA := $(build_git_sha)
ifneq ($(BUILD_GIT_SHA),)
BUILD_GIT_DATE := $(shell git -C .. show -s --date=format:%Y%m%d --format=%cd HEAD 2>/dev/null)
BUILD_GIT_DIRTY := $(shell if status=$$(GIT_OPTIONAL_LOCKS=0 git -C .. status \
    --porcelain=v1 --untracked-files=no 2>/dev/null) && [ -n "$$status" ]; then printf yes; fi)
endif

build_info_string = $(call shell_quote,"$(subst ",\",$(subst \,\\,$(1)))")
BUILD_INFO_CPPFLAGS := $(if $(BUILD_GIT_SHA),-DFSF_BUILD_COMMIT=$(call build_info_string,$(BUILD_GIT_SHA))) \
    $(if $(BUILD_GIT_DATE),-DGIT_DATE=$(BUILD_GIT_DATE)) \
    $(if $(BUILD_GIT_DIRTY),-DGIT_DIFFINDEX=1) \
    -DFSF_BUILD_OPTIONS=$(call build_info_string,$(FSF_EXPLICIT_BUILD_OPTIONS))

.build-config-version: FORCE
	@printf '%s\n' $(call shell_quote,$(BUILD_INFO_CPPFLAGS)) > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv -f $@.tmp $@

misc.o: .build-config-version
misc.o: private override CPPFLAGS += $(BUILD_INFO_CPPFLAGS)

# The library has its own objects so PIC, visibility and board flags cannot mix
# with an executable build. It uses the same engine sources and compiler options.
DLL_BUILD_DIR = .dll-decompressor/$(FSF_ARTIFACT_NAME)
DLL_SRCS = $(filter-out main.cpp,$(SRCS)) fsf_replay.cpp
DLL_OBJS = $(addprefix $(DLL_BUILD_DIR)/,$(DLL_SRCS:.cpp=.o))
DLL_CXXFLAGS = $(CXXFLAGS) -DNNUE_EMBEDDING_OFF -fvisibility=hidden -fvisibility-inlines-hidden
DLL_LINK = -shared
DLL_SUFFIX = .so
ifeq ($(comp),mingw)
	DLL_SUFFIX = .dll
else
	DLL_CXXFLAGS += -fPIC
	ifeq ($(KERNEL),Darwin)
		DLL_SUFFIX = .dylib
		DLL_LINK = -dynamiclib
	endif
endif

DLL_NAME = $(FSF_ARTIFACT_NAME)$(DLL_SUFFIX)

dll_decompressor: $(DLL_NAME)

$(DLL_BUILD_DIR)/.build-config: FORCE
	@mkdir -p $(@D)
	@printf '%s\n' $(call shell_quote,$(CXX) $(DLL_CXXFLAGS) | $(DLL_LINK) $(LDFLAGS)) > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv -f $@.tmp $@

$(DLL_BUILD_DIR)/fsf_replay.o: DLL_LOCAL_FLAGS = -fexceptions
$(DLL_BUILD_DIR)/misc.o: .build-config-version
$(DLL_BUILD_DIR)/misc.o: private override CPPFLAGS += $(BUILD_INFO_CPPFLAGS)

$(DLL_BUILD_DIR)/%.o: %.cpp $(DLL_BUILD_DIR)/.build-config
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(DLL_CXXFLAGS) $(DLL_LOCAL_FLAGS) -MMD -MP -c $< -o $@

$(DLL_NAME): $(DLL_OBJS)
	+$(CXX) $(DLL_LINK) -o $@ $(DLL_OBJS) $(LDFLAGS)

-include $(DLL_OBJS:.o=.d)

clang-profile-make:
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) \
	EXTRACXXFLAGS='-fprofile-instr-generate ' \
	EXTRALDFLAGS=' -fprofile-instr-generate' \
	all

clang-profile-use:
	$(XCRUN) llvm-profdata merge -output=stockfish.profdata *.profraw
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) \
	EXTRACXXFLAGS='-fprofile-instr-use=stockfish.profdata' \
	EXTRALDFLAGS='-fprofile-use ' \
	all

gcc-profile-make:
	@mkdir -p profdir
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) \
	EXTRACXXFLAGS='-fprofile-generate=profdir' \
	EXTRALDFLAGS='-lgcov' \
	all

gcc-profile-use:
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) \
	EXTRACXXFLAGS='-fprofile-use=profdir -fno-peel-loops -fno-tracer' \
	EXTRALDFLAGS='-lgcov' \
	all

icc-profile-make:
	@mkdir -p profdir
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) \
	EXTRACXXFLAGS='-prof-gen=srcpos -prof_dir ./profdir' \
	all

icc-profile-use:
	$(MAKE) ARCH=$(ARCH) COMP=$(COMP) \
	EXTRACXXFLAGS='-prof_use -prof_dir ./profdir' \
	all

.depend:
	-@$(CXX) $(DEPENDFLAGS) -MM $(SRCS) > $@ 2> /dev/null

ifeq ($(binz),yes)
uci.o: tools/training_data_generator.h
-include $(DATAGEN_OBJS:.o=.d)
endif

-include .depend
