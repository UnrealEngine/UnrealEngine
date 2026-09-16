#!/bin/sh

# Drop any inherited copies so these stay plain shell variables.
unset zip folder name version versionfile executable rootdir relaunch

zip=$1; shift
folder=$1; shift
name=$1; shift
version=$1; shift
versionfile=$1; shift
executable=$1; shift
rootdir=$1; shift
relaunch=$1
if [ "$relaunch" = "0" ] || [ "$relaunch" = "1" ]; then
    shift
else
    relaunch=1
fi

savedroot=${versionfile%/*}
markerfile=$savedroot/UpdateFailed.txt
logfile=$savedroot/Logs/UpdateSubmitTool.log

# Alongside the tool's own log so both are in one place when someone comes looking. Saved/ is not
# part of the payload, so the extract below does not overwrite this.
mkdir -p "$savedroot/Logs" 2>/dev/null
: > "$logfile" 2>/dev/null

# printf rather than echo: dash's echo expands backslash escapes in its argument.
log()
{
    printf '%s\n' "$1"
    [ -w "$logfile" ] && printf '%s\n' "$1" >> "$logfile"
}

log "--------------------------------------"
log "ZIP: $zip"
log "FOLDER: $folder"
log "NAME: $name"
log "VERSION: $version"
log "VERSION FILE: $versionfile"
log "EXE: $executable"
log "ROOTDIR: $rootdir"
log "RELAUNCH: $relaunch"
log "ARGS: $*"
log "LOG: $logfile"
if [ -t 1 ]; then log "STDOUT IS A TERMINAL: yes"; else log "STDOUT IS A TERMINAL: no"; fi
log "--------------------------------------"

have_pgrep()
{
    command -v pgrep > /dev/null 2>&1
}

# Linux truncates the kernel comm field to 15 characters and both pgrep -x and killall match
# against it, so a longer $name matches no process at all. $name is the binary's basename, which
# UE suffixes with -<Platform>-<Config> for any configuration other than Development.
name_matchable()
{
    [ "${#name}" -le 15 ]
}

# Only meaningful where have_pgrep succeeded; a bare "not running" answer without pgrep would
# skip every wait below.
is_running()
{
    pgrep -x "$name" > /dev/null 2>&1
}

# Polls, in half second steps, up to the given number of attempts.
wait_for_exit()
{
    i=0
    while [ "$i" -lt "$1" ] && is_running; do
        sleep 0.5
        i=$((i+1))
        if [ $((i % 2)) -eq 0 ]; then
            log "$2 ($((i / 2))s of $(($1 / 2))s)"
        fi
    done
}

# The first wait only covers the instance that spawned us finishing its own shutdown; any other
# instance is not going to close on its own, so it is short and the kill below deals with the rest.
CLOSE_ATTEMPTS=10
RELEASE_ATTEMPTS=40

# Cleared by the caller when the old install is still being used, so relaunching it would add a
# second instance rather than restore the user's tool.
allowrelaunch=1

show_dialog()
{
    [ "$relaunch" = "1" ] || return 0
    msg=$(printf '%s' "$1" | tr '"' "'")
    if command -v osascript > /dev/null 2>&1; then
        osascript -e "display dialog \"$msg\" with title \"$name update failed\" buttons {\"OK\"} default button \"OK\" with icon caution" > /dev/null 2>&1
    elif command -v zenity > /dev/null 2>&1; then
        # zenity reads --text as pango markup, and the reason carries unzip output that can
        # include archive member names. Ampersand first, so the escapes are not re-escaped.
        zmsg=$(printf '%s' "$msg" | sed -e 's/&/\&amp;/g' -e 's/</\&lt;/g' -e 's/>/\&gt;/g')
        zenity --warning --title="$name update failed" --text="$zmsg" > /dev/null 2>&1
    elif command -v kdialog > /dev/null 2>&1; then
        kdialog --title "$name update failed" --sorry "$msg" > /dev/null 2>&1
    fi
}

# Takes the reason, then the arguments to relaunch with. The reason is what the user reads, so it
# carries whatever is known about the state of the install.
exit_without_updating()
{
    reason=$1; shift

    # Leaves $versionfile alone. The tool compares that file against the horde deployment and
    # nothing else, so stamping it here would stop the update being attempted again.
    log "ERROR: $reason"
    log "Not writing $versionfile, so the update is retried on the next launch."
    printf '%s\n' "$reason See $logfile for details." > "$markerfile"

    # Blocks until dismissed, so it has to come before the relaunch below.
    show_dialog "$name could not install version $version.

$reason

Log: $logfile"

    if [ "$relaunch" = "1" ] && [ "$allowrelaunch" = "1" ]; then
        log "Relaunching $name."
        nohup "$executable" "$@" > /dev/null 2>&1 &
    fi

    exit 1
}

if have_pgrep && name_matchable; then
    log "Waiting for $name to close"
    wait_for_exit "$CLOSE_ATTEMPTS" "waiting for $name to close"

    if is_running; then
        log "Force closing all $name Instances..."
        killall "$name"
        wait_for_exit "$RELEASE_ATTEMPTS" "waiting for handles to be released"
    fi

    if is_running; then
        # Another instance outlived the kill, so it is still using the install. Relaunching here
        # would leave two instances sharing one Saved directory.
        allowrelaunch=0
        exit_without_updating "$name is still running after $(((CLOSE_ATTEMPTS + RELEASE_ATTEMPTS) / 2)) seconds and could not be closed, so the binaries were left alone." "$@"
    fi
else
    # No way to observe the process, and answering "not running" would extract straight over an
    # install that may still be in use.
    if have_pgrep; then
        log "WARNING: '$name' is ${#name} characters, which pgrep and killall cannot match on Linux."
    else
        log "WARNING: pgrep is not available, cannot check whether $name is still running."
    fi
    log "Waiting $((CLOSE_ATTEMPTS / 2)) seconds and force closing blind instead."
    sleep "$((CLOSE_ATTEMPTS / 2))"
    killall "$name" 2>/dev/null
    sleep 3
fi

# Not removing the folder to be safe and maintain parity with windows, re-enable if we find a reason
# echo "Deleting $folder"
#rm -rvf $folder

mkdir -p "$folder"

log "Unzipping latest instance from $zip to $folder"
unzipout=$(unzip -qo "$zip" -d "$folder" 2>&1)
unzipstatus=$?
if [ -n "$unzipout" ]; then
    log "$unzipout"
fi

# unzip exits 1 for warnings as well as for members it skipped, so the status alone does not say
# the payload landed. Anything it reports skipping is treated as a failure.
if [ "$unzipstatus" -gt 1 ] || printf '%s' "$unzipout" | grep -qi "skipping:"; then
    exit_without_updating "Extracting $zip failed (unzip exit $unzipstatus): $(printf '%s' "$unzipout" | head -1) The install may now be incomplete." "$@"
fi

rm -f "$versionfile"
if ! printf '%s\n' "$version" > "$versionfile"; then
    exit_without_updating "Extracted the update but could not write $versionfile." "$@"
fi
log "Wrote version $version to $versionfile"

if [ "$relaunch" = "1" ]; then
    log "Invoking $executable with arguments: $*"
    nohup "$executable" "$@" > /dev/null 2>&1 &
else
    log "Update complete, not relaunching $name."
fi
