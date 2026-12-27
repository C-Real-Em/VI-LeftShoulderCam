#!/bin/bash
set -eu
cd "$(dirname "$0")"
x86_64-w64-mingw32-g++-win32 -std=c++17 -Wall -Wextra -O2 -isystem SDK/inc -static -s -shared plugin.cpp SDK/lib/ViceHook.lib -luser32 -Wl,--no-insert-timestamp,--dynamicbase,--high-entropy-va,--nxcompat,--exclude-all-symbols -o ../mods/VI-LeftShoulderCam.asi
