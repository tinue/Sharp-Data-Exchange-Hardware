#!/bin/sh
# Copies the shared port code (products/calc-u-1600/sc61860/port11 of Calc-U) into
# firmware/port11/, from one exact commit. Never edit the copy: change it in
# Calc-U, where the Sharps' ROMs test it, and run this again.
#
#   firmware/port11.sh            the commit in firmware/port11/COMMIT again;
#                                 afterwards `git diff` shows any edit made here
#   firmware/port11.sh <commit>   another one
#
# To try uncommitted changes, build with -DPORT11_DIR=<Calc-U>/products/calc-u-1600/sc61860/port11.
# CALCU_DIR: the Calc-U checkout, default ~/Development/calc-u/Calc-U.
set -eu
cd "$(dirname "$0")"
src=${CALCU_DIR:-$HOME/Development/calc-u/Calc-U}
commit=$(git -C "$src" rev-parse --verify "${1:-$(cat port11/COMMIT)}^{commit}")
new=$(mktemp -d)
trap 'rm -rf "$new"' EXIT
git -C "$src" archive -o "$new/port11.tar" "$commit:products/calc-u-1600/sc61860/port11" Port11
tar -xf "$new/port11.tar" -C "$new"
mkdir -p port11
rm -rf port11/Port11
mv "$new/Port11" port11/
echo "$commit" > port11/COMMIT
echo "port11: $commit"
