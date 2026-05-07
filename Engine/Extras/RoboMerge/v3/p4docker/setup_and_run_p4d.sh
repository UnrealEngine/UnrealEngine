#!/bin/bash
set -e

# Pre-create server.id so p4d starts with the ID already set (no topology warning).
# SERVER_ID can be overridden via env (e.g. for the second p4d in transfer tests).
echo "${SERVER_ID:-FunctionalTestServer}" > /p4root/server.id

# Start p4d
p4d &
sleep 3

# Bootstrap the robomerge user so the robomerge container can log in via vault.json.
# user -fi is idempotent and works against an unauthenticated p4d. Server A's tests.ts
# also creates this user against server A; that path remains and is harmlessly redundant.
P4PORT=:1666 p4 -u root user -fi <<EOF
User: robomerge
FullName: RoboMerge
Email: robomerge@robomerge
EOF

# Continue running perforce server -- tail the log
tail -f $P4LOGS
