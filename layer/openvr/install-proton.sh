#!/usr/bin/env bash
# Install/uninstall the bhaptics OpenVR shim for one Windows/Proton game DLL.
#
# Usage:
#   ./install-proton.sh /path/to/game/.../openvr_api.dll
#   ./install-proton.sh --uninstall /path/to/game/.../openvr_api.dll
#
# The original DLL is kept as openvr_api_real.dll next to the shim. Refuses to
# touch a game tree containing EasyAntiCheat/BattlEye.
set -euo pipefail

here="$(cd "$(dirname "$(realpath "$0")")" && pwd)"
shim="$here/openvr_api.dll"
uninstall=0
if [ "${1:-}" = "--uninstall" ]; then
  uninstall=1
  shift
fi
target="${1:?usage: $0 [--uninstall] <path-to-openvr_api.dll>}"
[ -f "$target" ] || { echo "no such DLL: $target" >&2; exit 1; }
target="$(realpath "$target")"
dir="$(dirname "$target")"
real="$dir/openvr_api_real.dll"

if [ "$uninstall" -eq 1 ]; then
  [ -f "$real" ] || { echo "nothing to uninstall: $real is missing" >&2; exit 1; }
  mv -f "$real" "$target"
  echo "restored $target"
  exit 0
fi

# Never touch an anti-cheat game tree.
root="$dir"
for _ in 1 2 3 4; do
  if find "$root" -maxdepth 3 \( -iname '*EasyAntiCheat*' -o -iname '*BattlEye*' \) \
      -print -quit 2>/dev/null | grep -q .; then
    echo "refusing: EasyAntiCheat/BattlEye found under $root" >&2
    exit 1
  fi
  parent="$(dirname "$root")"
  [ "$parent" = "$root" ] && break
  root="$parent"
done

[ -f "$shim" ] || { echo "build the shim first: make -C $here windows" >&2; exit 1; }
if grep -aq 'bhaptics-openvr' "$target" 2>/dev/null; then
  echo "already installed: $target"
  exit 0
fi
if [ ! -f "$real" ]; then
  mv "$target" "$real"
fi
cp -f "$shim" "$target"
echo "installed shim: $target"
echo "real DLL kept:  $real"
echo "undo with:      $0 --uninstall $target"
