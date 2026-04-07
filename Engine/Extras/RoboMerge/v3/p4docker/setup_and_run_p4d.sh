#!/bin/bash
set -e

# First start p4d and wait for it to finish starting
p4d &
sleep 3

# Set serverID to suppress topology registration warning
p4 serverid FunctionalTestServer

# Continue running perforce server -- tail the log
tail -f $P4LOGS