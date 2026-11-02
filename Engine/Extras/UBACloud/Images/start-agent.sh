#!/bin/bash
# UBA Cloud helper start (UBA-3): called by the per-session cloud-init user data that UBT's cloud coordinator writes
# (UbaCloudAwsProvider.UserData). Starts the Windows UbaAgent under Wine as the unprivileged `uba` user, listening for the
# workstation (which connects out to the helper), with the session's crypto key; the VM powers off (and, with
# InstanceInitiatedShutdownBehavior=terminate, is deleted) when the agent exits or the dead-man timer fires.
#
#   start-agent.sh --port <port> --maxidle <seconds> --crypto <32 hex>
set -euo pipefail

PORT=7001
MAXIDLE=120
CRYPTO=""
while [ $# -gt 0 ]; do
	case "$1" in
		--port) PORT="$2"; shift 2 ;;
		--maxidle) MAXIDLE="$2"; shift 2 ;;
		--crypto) CRYPTO="$2"; shift 2 ;;
		*) echo "start-agent: unknown argument $1" >&2; exit 2 ;;
	esac
done
if ! [[ "$CRYPTO" =~ ^[0-9a-f]{32}$ ]]; then
	echo "start-agent: --crypto must be 32 hex characters" >&2
	exit 2
fi

# The key goes to the agent through a file only the uba user can read, not through ps-visible arguments of a long-lived
# shell; the agent itself still receives it as -crypto= (UbaAgent has no file option in 5.8).
umask 077
KEYFILE=/var/lib/uba/session.key
printf '%s' "$CRYPTO" > "$KEYFILE"
chown uba:uba "$KEYFILE"

CORES=$(nproc)
ZONE=$(curl -fs -m 2 -H "X-aws-ec2-metadata-token: $(curl -fs -m 2 -X PUT -H 'X-aws-ec2-metadata-token-ttl-seconds: 60' http://169.254.169.254/latest/api/token)" \
	http://169.254.169.254/latest/meta-data/placement/availability-zone || echo unknown)

set +e
sudo -u uba env WINEPREFIX=/var/lib/uba/prefix WINEDEBUG=-all WINEDLLPATH=/opt/uba \
	wine /opt/uba/UbaAgent.exe -listen="$PORT" -crypto="$(cat "$KEYFILE")" -maxidle="$MAXIDLE" -nopoll \
	-listenTimeout="$MAXIDLE" -dir='Z:\var\lib\uba\store' -maxcpu="$CORES" -zone="$ZONE" -notips -summary
CODE=$?
set -e
rm -f "$KEYFILE"
echo "start-agent: UbaAgent exited with $CODE; powering off"
shutdown -h now
