#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
build_dir=$(mktemp -d)
trap 'rm -rf "$build_dir"' EXIT
"${CXX:-clang++}" -std=c++17 -Wall -Wextra -Wno-unknown-pragmas \
  -fsanitize=address,undefined -fno-omit-frame-pointer -g \
  native_color_test.cxx -o "$build_dir/native-color-test"
"$build_dir/native-color-test"

"${CXX:-clang++}" -std=c++17 -Wall -Wextra -fsanitize=address,undefined \
  -fno-omit-frame-pointer -g resource_test.cxx -o "$build_dir/resource-test"
"$build_dir/resource-test"
