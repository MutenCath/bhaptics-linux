#!/usr/bin/env bash
# Steam launch options wrapper: starts the bHaptics Player stub first, then the
# game, so bhaptics_library's installed/running checks pass before the game's
# own startup check. (The SDK checks the registry text "bHapticsPlayer" and a
# process named "BhapticsPlayer.exe"; see proton-sdk2-setup.sh.)
#
# Usage (Steam launch options):  /path/to/proton-wrap.sh %command%
#
# It appends what it did to $BHAPTICS_WRAP_LOG (default
# ~/.local/state/bhaptics-linux/proton-wrap.log), so a game that stays quiet
# can be told apart from a wrapper that never started the stub.
wrap_log="${BHAPTICS_WRAP_LOG:-${XDG_STATE_HOME:-$HOME/.local/state}/bhaptics-linux/proton-wrap.log}"
log() {
  mkdir -p "$(dirname "$wrap_log")" 2>/dev/null || return 0
  printf '%s %s\n' "$(date '+%F %T')" "$*" >>"$wrap_log" 2>/dev/null
}

proton=""
for a in "$@"; do
  case "$a" in */proton) proton="$a" ;; esac
done

stub_pid=""
if [ -n "$proton" ]; then
  # Steam normally sets STEAM_COMPAT_DATA_PATH for the game; use it for the
  # stub too. If it is missing, fall back to the appid's compatdata path.
  if [ -z "${STEAM_COMPAT_DATA_PATH:-}" ] \
      && [ -n "${SteamAppId:-}" ] && [ -n "${STEAM_COMPAT_CLIENT_INSTALL_PATH:-}" ]; then
    export STEAM_COMPAT_DATA_PATH="$STEAM_COMPAT_CLIENT_INSTALL_PATH/steamapps/compatdata/$SteamAppId"
  fi
  log "starting the Player stub before the game via ${proton##*/}" \
      "(prefix ${STEAM_COMPAT_DATA_PATH:-unset}, app ${SteamAppId:-?})"
  (
    if "$proton" run 'C:\bHapticsPlayer\BhapticsPlayer.exe' /k rem >/dev/null 2>&1; then
      log "Player stub exited cleanly"
    else
      log "Player stub FAILED (exit $?) — the game may not believe a Player is running"
    fi
  ) &
  stub_pid=$!
  # The game checks as soon as its first scene loads (~2s in DoE). Give Wine a
  # moment to register the stub before the game gets there.
  sleep 2
else
  log "no */proton in the launch command — Player stub NOT started"
fi

"$@" &
game=$!

wait "$game"
log "game exited"
if [ -n "$stub_pid" ]; then
  kill "$stub_pid" 2>/dev/null || true
fi
