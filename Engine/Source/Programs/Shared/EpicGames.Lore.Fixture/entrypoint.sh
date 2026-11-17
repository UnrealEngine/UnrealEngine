#!/bin/bash

# Run the server as PID 1 so that signals reach it and it can flush /data on a clean Docker shutdown.
# The repository is seeded into /data at image build time by setup.sh. If a copied /data ever fails
# to start cleanly, seed here instead (start loreserver in the background, run the setup.sh steps,
# then wait).
exec loreserver "$@"
