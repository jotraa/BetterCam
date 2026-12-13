CXX=x86_64-w64-mingw32-g++
CC=x86_64-w64-mingw32-gcc
WINDRES=x86_64-w64-mingw32-windres
MH=third_party/minhook
CFLAGS=-O2 -I$(MH)/include -Isrc
CXXFLAGS=$(CFLAGS) -std=c++17 -fno-exceptions -fno-rtti -Wall -Wno-unused-function
LDFLAGS=-shared -static -static-libgcc -static-libstdc++ -s -Wl,--enable-stdcall-fixup
LIBS=-lkernel32 -luser32
SRC=$(wildcard src/*.cpp)
MHSRC=$(MH)/src/buffer.c $(MH)/src/hook.c $(MH)/src/trampoline.c $(MH)/src/hde/hde64.c
OBJ=$(patsubst src/%.cpp,build/%.o,$(SRC)) build/winmm_proxy.o build/version_res.o $(patsubst $(MH)/src/%.c,build/mh_%.o,$(subst hde/,hde_,$(MHSRC)))
GAMEEXE?=nwmain.exe

all: build/winmm.dll

build/%.o: src/%.cpp src/*.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@
build/winmm_proxy.o: src/winmm_proxy.S
	@mkdir -p build
	$(CC) -c $< -o $@
build/version_res.o: src/version.rc src/version.h
	@mkdir -p build
	$(WINDRES) -Isrc src/version.rc -O coff -o $@
build/mh_%.o:
	@mkdir -p build
	$(CC) $(CFLAGS) -c $(MH)/src/$(subst hde_,hde/,$*).c -o $@
src/winmm_proxy.S src/winmm.def: tools/winmm_exports.txt tools/gen_winmm_proxy.py
	python3 -I tools/gen_winmm_proxy.py

build/winmm.dll: $(OBJ) src/winmm.def
	$(CXX) $(LDFLAGS) -o $@ $(OBJ) src/winmm.def $(LIBS)

# checks the patterns against a game build: make check GAMEEXE=/path/to/nwmain.exe
check:
	python3 -I tools/check_patterns.py "$(GAMEEXE)" src/patterns.h

release: build/winmm.dll
	rm -rf build/release && mkdir -p build/release
	cp build/winmm.dll BetterCamera.ini README.md LICENSE build/release/
	cp $(MH)/LICENSE.txt build/release/LICENSE-MinHook.txt
	cd build/release && zip -q -9 ../BetterCamera.zip *

clean:
	rm -rf build

.PHONY: all check release clean
