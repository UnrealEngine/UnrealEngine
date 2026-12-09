# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

$zip=$args[0]
$folder=$args[1]
$name=$args[2]
$version=$args[3]
$versionfile=$args[4]
$executable=$args[5]
$rootdir=$args[6]
$relaunch=$args[7]
$firstarg=8
if ($relaunch -ne "0" -and $relaunch -ne "1") { $relaunch="1"; $firstarg=7 }
if ($args.Length -gt $firstarg) { $executableargs=$args[$firstarg..($args.Length-1)] } else { $executableargs=@() }

# Alongside the tool's own log so both are in one place when someone comes looking. Saved/ is not
# part of the payload, so the extract below does not overwrite this.
$savedroot=Split-Path -Path $versionfile -Parent
$logdir=Join-Path $savedroot "Logs"
if (!(Test-Path $logdir)) { New-Item -Path $logdir -ItemType Directory -Force | Out-Null }
$logfile=Join-Path $logdir "UpdateSubmitTool.log"
try { Start-Transcript -Path $logfile -Force | Out-Null } catch { }

# Records whether the caller handed us a pipe: when it did, nothing we print reaches the console
# window the user is looking at.
Write-Host "STDOUT REDIRECTED: $([Console]::IsOutputRedirected)"

Write-Host "ZIP: $($zip)"
Write-Host "FOLDER: $($folder)"
Write-Host "NAME: $($name)"
Write-Host "VERSION: $($version)"
Write-Host "VERSION FILE: $($versionfile)"
Write-Host "EXE: $($executable)"
Write-Host "ROOTDIR: $($rootdir)"
Write-Host "RELAUNCH: $($relaunch)"
Write-Host "ARGS: $($executableargs)"
Write-Host "LOG: $($logfile)"

function Test-Writable($path)
{
    try
    {
        $stream=[System.IO.File]::Open($path, 'Open', 'Write', 'None')
        $stream.Close()
        return $true
    }
    catch
    {
        return $false
    }
}

# Polls, in half second steps. The first wait only covers the instance that spawned us finishing its
# own shutdown; any other instance is not going to close on its own, so it is short and the kill
# below deals with the rest. The second covers handles being released after that kill.
$closeattempts=10
$releaseattempts=40

function Set-Status($text)
{
    # Our stdout is a pipe the parent stops reading, so the console window body stays empty however
    # much we write to it. The title bar goes through the console api and still updates.
    try { Write-Host $text } catch { }
    try { $Host.UI.RawUI.WindowTitle = "$($name) update - $($text)" } catch { }
}

function Wait-Writable($path, $attempts, $what)
{
    for ($i=1; $i -le $attempts; $i++)
    {
        if (Test-Writable $path) { return $true }
        if ($i % 2 -eq 0) { Set-Status "$($what) ($($i / 2)s of $($attempts / 2)s)" }
        Start-Sleep -Milliseconds 500
    }

    return $false
}

function Exit-WithoutUpdating($reason)
{
    # Leaves $versionfile alone. The tool compares that file against the horde deployment and
    # nothing else, so stamping it here would stop the update being attempted again.
    Write-Host "ERROR: $($reason)"
    Write-Host "Not writing $($versionfile), so the update is retried on the next launch."

    # Our stdout is redirected into a pipe the parent stopped reading before we got this far, so the
    # console window shows nothing. Report through a file the relaunched tool picks up instead.
    $versiondir=Split-Path -Path $versionfile -Parent
    if ($versiondir -and !(Test-Path $versiondir)) { New-Item -Path $versiondir -ItemType Directory -Force | Out-Null }
    if ($versiondir)
    {
        try { Set-Content -Path (Join-Path $versiondir "UpdateFailed.txt") -Value "$($reason) See $($logfile) for details." } catch { }
    }

    try { Stop-Transcript | Out-Null } catch { }

    if ($relaunch -eq "1")
    {
        # Blocks until dismissed, so it has to come before the relaunch below.
        try
        {
            Add-Type -AssemblyName System.Windows.Forms
            [System.Windows.Forms.MessageBox]::Show("$($name) could not install version $($version).`n`n$($reason)`n`nLog: $($logfile)", "$($name) update failed", 'OK', 'Warning') | Out-Null
        }
        catch { }

        Write-Host "Relaunching the existing $($name) install."
        & "$executable" $executableargs
    }

    exit 1
}

# A running instance holds the binary, and so does a scanner reading it, so writability is the
# signal to extract on. Waiting on it lets the parent finish its own shutdown (it drains
# outstanding http requests, which overran the fixed 2 second sleep this used to do) without
# being killed part way through saving its prefs and cache.
if (Test-Path $executable)
{
    if (!(Wait-Writable $executable $closeattempts "waiting for $($name) to close"))
    {
        Set-Status "still locked, force closing all $($name) instances"
        foreach ($process in Get-Process $name -ErrorAction:SilentlyContinue)
        {
            Write-Host "Closing $($process.ProcessName) - $($process.Id)"
            Stop-Process -InputObject $process
            # Stop-Process returns before the process has gone.
            try { $process.WaitForExit(30000) | Out-Null } catch { }
        }

        # Exit releases the image handles asynchronously, so recheck rather than extracting now.
        if (!(Wait-Writable $executable $releaseattempts "waiting for handles to be released"))
        {
            Exit-WithoutUpdating "$($executable) is still locked after $(($closeattempts + $releaseattempts) / 2) seconds."
        }
    }

    Set-Status "$($executable) is writable"
}
else
{
    Write-Host "Waiting 2 seconds to allow $($name) to close"
    Start-Sleep -Seconds 2

    Write-Host "Force closing all $($name) Instances..."
    foreach ($process in Get-Process $name -ErrorAction:SilentlyContinue)
    {
        Write-Host "Closing $($process.ProcessName) - $($process.Id)"
        Stop-Process -InputObject $process
        try { $process.WaitForExit(30000) | Out-Null } catch { }
    }
}

Write-Host "Unzipping latest instance from $($zip) to $($folder)"
try
{
    # The copy that ships with this host, called through the module it came from. Started from
    # anything but pwsh, Windows PowerShell keeps a PSModulePath inherited from a pwsh session as it
    # is, so the module-qualified name finds pwsh's copy first; that one calls an ExtractToDirectory
    # overload .NET Framework does not have. Another module's Expand-Archive takes other parameters.
    $archive=Import-Module (Join-Path $PSHOME "Modules\Microsoft.PowerShell.Archive\Microsoft.PowerShell.Archive.psd1") -Force -PassThru -ErrorAction Stop
    & $archive.ExportedCommands["Expand-Archive"] $zip -DestinationPath $folder -Force -ErrorAction Stop
}
catch
{
    # Expand-Archive removes each target before writing it, so a failure part way through can
    # leave the install without files it already deleted.
    Exit-WithoutUpdating "extracting $($zip) failed: $($_.Exception.Message) The install may now be incomplete."
}

$versiondir=Split-Path -Path $versionfile -Parent
if ($versiondir -and !(Test-Path $versiondir)) { New-Item -Path $versiondir -ItemType Directory -Force | Out-Null }
try
{
    Set-Content -Path $versionfile -Value $version -ErrorAction Stop
}
catch
{
    Exit-WithoutUpdating "extracted the update but could not write $($versionfile): $($_.Exception.Message)"
}
Set-Status "wrote version $($version) to $($versionfile)"

try { Stop-Transcript | Out-Null } catch { }

if ($relaunch -eq "1") {
    Write-Host "Invoking $($executable) with arguments: $($executableargs)"
    & "$executable" $executableargs
} else {
    Write-Host "Update complete, not relaunching $($name)."
}
