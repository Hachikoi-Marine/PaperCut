#!/bin/sh
# Checks, tests and builds the Linux program: linux/build.sh OUT_FILE. The parts shared with Windows
# are copied next to the Linux ones, because Blood keeps one package in one folder.
set -eu
cd "$(dirname "$0")/.."
out=$(realpath -m "${1:-build/papercut}")
rm -rf build/linux && mkdir -p build/linux/app "$(dirname "$out")"
for f in about release edit edit_tests project project_tests native work timeline window style settings; do cp "app/$f.blood" build/linux/app/; done
cp app/media.c app/host.h linux/app/* build/linux/app/
version=$(sed -n 's/^pub const VERSION: str = "\(.*\)"/\1/p' app/about.blood)
sed -i "s/version: \".*\"/version: \"$version\"/" build/linux/app/package.blood
cp -r pkg build/linux/pkg
cp workspace.blood build/linux/
cd build/linux
blood check
blood test papercut
blood build papercut.main -o "$out"
