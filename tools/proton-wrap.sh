#!/usr/bin/env bash
# Steam launch options wrapper: starts the game, then starts the bHaptics
# Player stub a fraction of a second later, so bhaptics_library's
# installed/running checks pass before the game's own startup check.
#
# The game has to go first: starting the stub via a separate `proton run`
# before the game can leave Proton waiting on the prefix and the game never
# reaches Unity. Starting it after the game (but well before the ~2 s bHaptics
# check) is the combination that actually works.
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

# Steam normally sets STEAM_COMPAT_DATA_PATH for the game; use it for the
# stub too. If it is missing, fall back to the appid's compatdata path.
if [ -z "${STEAM_COMPAT_DATA_PATH:-}" ] \
    && [ -n "${SteamAppId:-}" ] && [ -n "${STEAM_COMPAT_CLIENT_INSTALL_PATH:-}" ]; then
  export STEAM_COMPAT_DATA_PATH="$STEAM_COMPAT_CLIENT_INSTALL_PATH/steamapps/compatdata/$SteamAppId"
fi

"$@" &
game=$!

stub_pid=""
if [ -n "$proton" ]; then
  log "game launched (pid $game) — starting the Player stub in 2s via ${proton##*/}" \
      "(prefix ${STEAM_COMPAT_DATA_PATH:-unset}, app ${SteamAppId:-?})"
  (
    sleep 2
    if "$proton" run 'C:\bHapticsPlayer\BhapticsPlayer.exe' /k rem >/dev/null 2>&1; then
      log "Player stub exited cleanly"
    else
      log "Player stub FAILED (exit $?) — the game may not believe a Player is running"
    fi
  ) &
  stub_pid=$!
else
  log "no */proton in the launch command — Player stub NOT started"
fi

wait "$game"
log "game exited"
if [ -n "$stub_pid" ]; then
  kill "$stub_pid" 2>/dev/null || true
fi
