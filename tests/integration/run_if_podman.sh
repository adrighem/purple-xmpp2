#!/usr/bin/env bash
# Run a test command only when podman is available, else exit 77 (skip).
#
# Server slots: integration tests may run in parallel (ctest -j N). Each run
# takes one of XMPP2_TEST_SLOTS slots (default 1) with flock and gets its own
# test server: slot 0 keeps the configured container name and ports, slot K
# uses container "<name>-sK" and every port shifted by K*100. The lock is
# held by the inherited file descriptor until the test command exits.
set -euo pipefail
command -v podman >/dev/null || { echo "SKIP: podman missing"; exit 77; }

slots="${XMPP2_TEST_SLOTS:-1}"
[[ "$slots" =~ ^[1-9][0-9]?$ ]] || { echo "XMPP2_TEST_SLOTS must be 1..99" >&2; exit 2; }
if (( slots > 1 )); then
	command -v flock >/dev/null || { echo "flock missing (util-linux)" >&2; exit 2; }
	base="${XMPP2_TEST_CONTAINER:-xmpp2-test-prosody}"
	lockdir="${TMPDIR:-/tmp}/xmpp2-slots-$(id -u)-$base"
	mkdir -p "$lockdir"
	slot=""
	while [[ -z "$slot" ]]; do
		for ((k = 0; k < slots; k++)); do
			exec {fd}>"$lockdir/slot-$k"
			if flock -n "$fd"; then
				slot=$k
				break
			fi
			exec {fd}>&-
		done
		[[ -n "$slot" ]] || sleep 1
	done
	if (( slot > 0 )); then
		off=$((slot * 100))
		c2s="${XMPP2_TEST_C2S_PORT:-15222}"
		http="${XMPP2_TEST_HTTP_PORT:-15280}"
		export XMPP2_TEST_CONTAINER="$base-s$slot"
		export XMPP2_TEST_C2S_PORT=$((c2s + off))
		export XMPP2_TEST_HTTP_PORT=$((http + off))
		export XMPP2_TEST_C2S_TLS_PORT=$((${XMPP2_TEST_C2S_TLS_PORT:-$((c2s + 1))} + off))
		export XMPP2_TEST_HTTPS_PORT=$((${XMPP2_TEST_HTTPS_PORT:-$((http + 1))} + off))
	fi
	echo "== server slot $slot: ${XMPP2_TEST_CONTAINER:-$base} c2s ${XMPP2_TEST_C2S_PORT:-15222}"
fi
exec "$@"
