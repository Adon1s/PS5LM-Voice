#!/usr/bin/env bash
# Host checks of what the screen does, with no console and no OpenGL: the
# first-start guide's rules and the dashboard's buttons (PS5LM Voice).
#
#   scripts/test-dashboard.sh [output folder]      build/dashboard-test
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
kit="$root/third_party/ps5-homebrew-ui"
out="${1:-$root/build/dashboard-test}"
cxx=${HOST_CXX:-clang++}
mkdir -p "$out"
cd "$root"
$cxx -std=c++20 -O1 -Wall -Wextra -Werror ps5/app/guide_test.cpp ps5/app/guide.cpp -o "$out/guide_test" &
guide=$!
# The kit without its OpenGL side: the drawing only fills lists, and is not called here.
mapfile -t sources < <(find "$kit/src/ui" "$kit/src/core" "$kit/src/gfx/draw_list.cpp" "$kit/src/gfx/font.cpp" "$kit/src/gfx/triangulate.cpp" -name '*.cpp' | sort)
sources+=(ps5/app/dashboard_test.cpp ps5/app/dashboard.cpp ps5/app/guide.cpp ps5/app/stats.cpp ps5/app/storage.cpp ps5/app/usb_input.cpp)
export cxx kit out
printf '%s\n' "${sources[@]}" | xargs -P "${JOBS:-4}" -I{} bash -c \
    '$cxx -std=c++20 -O1 -w -I"$kit/src" -I"$kit/host" -I"$kit/third_party" -Ips5/app -c "$1" -o "$out/$(echo "$1" | tr / _).o"' _ {}
$cxx "$out"/*.o -pthread -o "$out/dashboard_test"
wait "$guide"
timeout 60 "$out/guide_test"
timeout 60 "$out/dashboard_test"
