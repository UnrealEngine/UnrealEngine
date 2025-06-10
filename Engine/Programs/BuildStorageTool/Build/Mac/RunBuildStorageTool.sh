#!/bin/bash
SCRIPT_DIR=$( cd -- "$( dirname -- "${BASH_SOURCE[0]}" )" &> /dev/null && pwd )
"$SCRIPT_DIR"/Mac/Engine/Binaries/Mac/BuildStorageTool "$@" 2>&1 &