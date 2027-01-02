CXX ?= aarch64-w64-mingw32-clang++
ifeq ($(CXX),g++)
CXX = aarch64-w64-mingw32-clang++
endif
FLAGS = -std=c++17 -Os -s -static -municode -mwindows -DUNICODE -D_UNICODE
LIBS = -lgdiplus -lgdi32 -luser32 -lshell32 -lole32 -lshlwapi
all: explorer_win10.exe explorer_win11.exe
explorer_win10.exe: core/core.cpp ui_win10/ui.cpp core/core.h
	$(CXX) $(FLAGS) -DBUILD_WIN10 core/core.cpp ui_win10/ui.cpp -o $@ $(LIBS)
explorer_win11.exe: core/core.cpp ui_win11/ui.cpp core/core.h
	$(CXX) $(FLAGS) -DBUILD_WIN11 core/core.cpp ui_win11/ui.cpp -o $@ $(LIBS)
clean:
	rm -f *.exe
