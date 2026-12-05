#!/usr/bin/env bash
# Prepares a Proton/Wine prefix for bHaptics SDK2 games.
#
# bhaptics_library.dll refuses to connect unless it thinks the Windows
# bHaptics Player is installed and running. Its checks are literal:
#
#   isPlayerInstalled()  reads HKEY_CLASSES_ROOT\bhaptics-app\shell\open\command
#                        and looks for the case-sensitive text "bHapticsPlayer"
#                        (Wine's HKCR reads HKLM\Software\Classes, i.e.
#                        system.reg, not the HKCU copy — write both hives)
#   isPlayerRunning()    looks for a process named "BhapticsPlayer.exe"
#
# The real Player lives at C:\bHapticsPlayer\BhapticsPlayer.exe, so mirror that
# layout: the directory supplies the "bHapticsPlayer" text, and the exe supplies
# the process name. A single C:\BhapticsPlayer.exe stub passes the process check
# but fails the installed check on SDK2 titles (Dungeons of Eternity is one).
#
# Usage:
#   ./proton-sdk2-setup.sh <steam-appid | path-to-compatdata-pfx>
set -euo pipefail

arg="${1:?usage: $0 <steam-appid | path-to-pfx>}"

if [[ "$arg" =~ ^[0-9]+$ ]]; then
  pfx=""
  # every Steam library is listed in libraryfolders.vdf; check them all
  for steamroot in "$HOME/.steam/steam" "$HOME/.local/share/Steam" \
                   "$HOME/.var/app/com.valvesoftware.Steam/data/Steam"; do
    vdf="$steamroot/steamapps/libraryfolders.vdf"
    [ -f "$vdf" ] || continue
    while IFS= read -r lib; do
      cand="$lib/steamapps/compatdata/$arg/pfx"
      [ -d "$cand" ] && pfx="$cand" && break 2
    done < <(grep -oP '"path"\s+"\K[^"]+' "$vdf")
  done
  [ -n "$pfx" ] || { echo "compatdata for appid $arg not found — run the game once first"; exit 1; }
else
  pfx="$arg"
fi
[ -f "$pfx/user.reg" ] || { echo "$pfx does not look like a Wine prefix (no user.reg)"; exit 1; }
echo "prefix: $pfx"

# --- stub -----------------------------------------------------------------
# The SDK searches the registry command string for "bHapticsPlayer", so the
# stub has to live in a directory with that exact casing.
player_dir="$pfx/drive_c/bHapticsPlayer"
stub="$player_dir/BhapticsPlayer.exe"
mkdir -p "$player_dir"
if [ ! -f "$stub" ]; then
  src="$pfx/drive_c/windows/system32/cmd.exe"
  # an older prefix may only have the single-file stub we used before
  [ -f "$src" ] || src="$pfx/drive_c/BhapticsPlayer.exe"
  [ -f "$src" ] || { echo "no cmd.exe or old stub found in $pfx" >&2; exit 1; }
  cp "$src" "$stub"
  echo "stub: created drive_c/bHapticsPlayer/BhapticsPlayer.exe"
else
  echo "stub: already present at drive_c/bHapticsPlayer/BhapticsPlayer.exe"
fi

# --- registry -------------------------------------------------------------
# The SDK's isPlayerInstalled() opens HKEY_CLASSES_ROOT. Wine's HKCR sees
# HKLM\Software\Classes (system.reg) but not the HKCU\Software\Classes entry
# (user.reg), so both hives must carry the command for SDK2 titles under
# Proton. Rewrite it even when the class exists: older versions of this script
# used the wrong case and only wrote HKCU.
if pgrep -f '[w]ineserver' >/dev/null 2>&1; then
  echo "note: a Wine/Proton process is running; close the game so Wine does not" \
       "overwrite this registry change when it saves" >&2
fi

for reg in "$pfx/system.reg" "$pfx/user.reg"; do
  [ -f "$reg" ] || continue
  backup="$reg.bhaptics-bak"
  [ -f "$backup" ] || cp "$reg" "$backup"

  python3 - "$reg" <<'PY'
import re
import sys
import time

reg = sys.argv[1]
with open(reg, encoding="utf-8", errors="surrogateescape") as f:
    text = f.read()

# Wine must end up with:  "C:\bHapticsPlayer\BhapticsPlayer.exe" "%1"
command = '"C:\\bHapticsPlayer\\BhapticsPlayer.exe" "%1"'
# .reg escapes backslashes and quotes, so the file line is:
#   @="\"C:\\bHapticsPlayer\\BhapticsPlayer.exe\" \"%1\""
value = command.replace("\\", "\\\\").replace('"', '\\"')
line = '@="%s"' % value

class_header = r"[Software\\Classes\\bhaptics-app]"
cmd_header = r"[Software\\Classes\\bhaptics-app\\shell\\open\\command]"
cmd_re = re.compile(
    r"(?ms)^\[Software\\+Classes\\+bhaptics-app\\+shell\\+open\\+command\][^\n]*\n"
    r"(?:#[^\n]*\n)*"
)

m = cmd_re.search(text)
if m:
    start = m.end()
    end = text.find("\n[", start)
    if end < 0:
        end = len(text)
    block = text[start:end]
    if re.search(r"(?m)^@=", block):
        block = re.sub(r"(?m)^@=.*$", lambda _m: line, block, count=1)
    else:
        block = line + "\n" + block
    text = text[:start] + block + text[end:]
else:
    now = int(time.time())
    extra = ""
    if not re.search(r"(?m)^\[Software\\+Classes\\+bhaptics-app\]", text):
        extra += f"\n\n{class_header} {now}\n" '@="bHaptics Player"\n'
    extra += f"\n\n{cmd_header} {now}\n{line}\n"
    text = text.rstrip("\n") + extra

with open(reg, "w", encoding="utf-8", errors="surrogateescape") as f:
    f.write(text)
print("registry: bhaptics-app command -> C:\\bHapticsPlayer\\BhapticsPlayer.exe"
      f" ({reg.rsplit('/', 1)[-1]})")
PY
done

echo
echo "Done. In Steam, set the game's launch options to:"
echo "  $(realpath "$(dirname "$0")")/proton-wrap.sh %command%"
