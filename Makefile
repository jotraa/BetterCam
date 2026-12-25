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
src/winmm_proxy.S src/winmm.def src/diamond/winmm_proxy32.S: tools/winmm_exports.txt tools/gen_winmm_proxy.py
	python3 -I tools/gen_winmm_proxy.py

build/winmm.dll: $(OBJ) src/winmm.def
	$(CXX) $(LDFLAGS) -o $@ $(OBJ) src/winmm.def $(LIBS)

# Neverwinter Nights Diamond Edition (32-bit); MINGW32 = the bin folder of a 32-bit MinGW
MINGW32?=/c/MinGW/bin/
D=build-diamond
FLAGS32=-O2 -mstackrealign -D_WIN32_WINNT=0x0601 -DWINVER=0x0601 -DGetTickCount64=GetTickCount -I$(MH)/include -Isrc
OBJ32=$(D)/main.o $(D)/config.o $(D)/log.o $(D)/frametimes.o $(D)/hook.o $(D)/hero.o $(D)/proxy.o $(D)/diamond.o $(D)/game32.o $(D)/find32.o $(D)/scan.o $(D)/mh_buffer.o $(D)/mh_hook.o $(D)/mh_trampoline.o $(D)/mh_hde32.o $(D)/winmm_proxy32.o $(D)/version_res.o
CXX32=$(MINGW32)g++ $(FLAGS32) -std=gnu++17 -fno-exceptions -fno-rtti -Wall -Wno-unused-function
diamond: $(D)/winmm.dll
# also rebuilt when the flags or MinHook change, so no `make clean` is needed (it only removes build/)
$(OBJ32) $(D)/check.o: Makefile $(wildcard $(MH)/include/*.h $(MH)/src/*.h $(MH)/src/hde/*.h)
$(D)/%.o: src/%.cpp src/*.h src/diamond/*.h
	@mkdir -p $(D)
	$(CXX32) -c $< -o $@
$(D)/%.o: src/diamond/%.cpp src/*.h src/diamond/*.h
	@mkdir -p $(D)
	$(CXX32) -c $< -o $@
$(D)/mh_%.o: $(MH)/src/%.c
	@mkdir -p $(D)
	$(MINGW32)gcc $(FLAGS32) -c $< -o $@
$(D)/mh_%.o: $(MH)/src/hde/%.c
	@mkdir -p $(D)
	$(MINGW32)gcc $(FLAGS32) -c $< -o $@
$(D)/winmm_proxy32.o: src/diamond/winmm_proxy32.S
	@mkdir -p $(D)
	$(MINGW32)gcc -c $< -o $@
$(D)/version_res.o: src/version.rc src/version.h
	@mkdir -p $(D)
	$(MINGW32)windres -DBC_DIAMOND -Isrc src/version.rc -O coff -o $@
$(D)/winmm.dll: $(OBJ32) src/winmm.def
	$(MINGW32)g++ -shared -static -static-libgcc -static-libstdc++ -s -o $@ $(OBJ32) src/winmm.def -lkernel32 -luser32

# checks a Diamond nwmain.exe: make check-diamond GAMEEXE=/path/to/nwmain.exe
$(D)/check.exe: $(D)/check.o $(D)/find32.o $(D)/scan.o
	$(MINGW32)g++ -static -s -Wl,--image-base,0x10000000 -o $@ $^
check-diamond: $(D)/check.exe
	$(D)/check.exe "$(GAMEEXE)"

# checks the patterns against a game build: make check GAMEEXE=/path/to/nwmain.exe
check:
	python3 -I tools/check_patterns.py "$(GAMEEXE)" src/patterns.h

# both packages, from the two DLLs built with `make` and `make diamond` (they need different compilers)
release:
	python3 -I tools/package.py

clean:
	rm -rf build

.PHONY: all diamond check check-diamond release clean
