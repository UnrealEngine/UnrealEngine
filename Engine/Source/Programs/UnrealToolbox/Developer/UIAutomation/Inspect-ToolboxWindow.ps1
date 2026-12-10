# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

<#
.SYNOPSIS
Capture a running Toolbox window and its Windows accessibility tree without sending input.
.EXAMPLE
.\Developer\UIAutomation\Inspect-ToolboxWindow.ps1 -ToolboxProcessId 1234 -OutputDirectory .\.artifacts\desktop-inspection
.NOTES
Use Windows PowerShell 5.1 in STA mode. Keep the Toolbox window open for the screenshot.
#>
[CmdletBinding()]
param(
	[Parameter(Mandatory = $true)]
	[ValidateRange(1, [int]::MaxValue)]
	[int] $ToolboxProcessId,
	[Parameter(Mandatory = $true)]
	[string] $OutputDirectory
)

$ErrorActionPreference = 'Stop'
if ($env:OS -ne 'Windows_NT')
{
	throw 'This inspection requires Windows.'
}
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes, System.Drawing
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class ToolboxWindowInspection
{
	[StructLayout(LayoutKind.Sequential)]
	public struct Rect { public int Left, Top, Right, Bottom; }
	[DllImport("user32.dll", SetLastError = true)]
	public static extern bool GetWindowRect(IntPtr window, out Rect rectangle);
	[DllImport("user32.dll", SetLastError = true)]
	public static extern bool PrintWindow(IntPtr window, IntPtr destination, uint flags);
}
'@

$observedAt = [DateTimeOffset]::UtcNow
$toolboxProcess = Get-Process -Id $ToolboxProcessId
$toolboxProcess.Refresh()
if ($toolboxProcess.ProcessName -ne 'UnrealToolbox' -or $toolboxProcess.MainWindowHandle -eq [IntPtr]::Zero)
{
	throw 'The selected process must be Toolbox with an open window.'
}
$windowHandle = $toolboxProcess.MainWindowHandle
$root = [System.Windows.Automation.AutomationElement]::FromHandle($windowHandle)
$descendants = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)
if ($descendants.Count -eq 0)
{
	throw 'The Toolbox accessibility tree is empty.'
}
$unavailable = 0
$controls = foreach ($element in $descendants)
{
	try
	{
		$current = $element.Current
		[pscustomobject]@{
			Name = $current.Name
			AutomationId = $current.AutomationId
			ControlType = $current.ControlType.ProgrammaticName
			IsEnabled = $current.IsEnabled
			IsOffscreen = $current.IsOffscreen
			Bounds = @($current.BoundingRectangle.X, $current.BoundingRectangle.Y, $current.BoundingRectangle.Width, $current.BoundingRectangle.Height)
		}
	}
	catch [System.Windows.Automation.ElementNotAvailableException]
	{
		$unavailable++
	}
}

$rectangle = New-Object ToolboxWindowInspection+Rect
if (-not [ToolboxWindowInspection]::GetWindowRect($windowHandle, [ref] $rectangle))
{
	throw 'The Toolbox window rectangle could not be read.'
}
$width = $rectangle.Right - $rectangle.Left
$height = $rectangle.Bottom - $rectangle.Top
if ($width -le 0 -or $height -le 0 -or $toolboxProcess.HasExited)
{
	throw 'The Toolbox window must remain open and visible during inspection.'
}
$outputPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
[IO.Directory]::CreateDirectory($outputPath) | Out-Null
$imagePath = Join-Path $outputPath 'window.png'
$treePath = Join-Path $outputPath 'controls.json'
$bitmap = New-Object System.Drawing.Bitmap($width, $height)
$graphics = [System.Drawing.Graphics]::FromImage($bitmap)
try
{
	$deviceContext = $graphics.GetHdc()
	try
	{
		if (-not [ToolboxWindowInspection]::PrintWindow($windowHandle, $deviceContext, 2))
		{
			throw 'Windows could not capture the Toolbox window.'
		}
	}
	finally
	{
		$graphics.ReleaseHdc($deviceContext)
	}
	$bitmap.Save($imagePath, [System.Drawing.Imaging.ImageFormat]::Png)
}
finally
{
	$graphics.Dispose()
	$bitmap.Dispose()
}
$snapshot = [pscustomobject]@{
	SchemaVersion = 1
	ObservedAtUtc = $observedAt
	FinishedAtUtc = [DateTimeOffset]::UtcNow
	ProcessId = $toolboxProcess.Id
	ExecutablePath = $toolboxProcess.MainModule.FileName
	ProcessStartedAtUtc = $toolboxProcess.StartTime.ToUniversalTime()
	WindowTitle = $toolboxProcess.MainWindowTitle
	ScreenshotPath = $imagePath
	ScreenshotMethod = 'PrintWindow'
	UnavailableControls = $unavailable
	Controls = @($controls)
}
[IO.File]::WriteAllText($treePath, ($snapshot | ConvertTo-Json -Depth 6), (New-Object System.Text.UTF8Encoding($false)))
[pscustomobject]@{ ScreenshotPath = $imagePath; ControlTreePath = $treePath; ControlCount = $descendants.Count; UnavailableControls = $unavailable } | ConvertTo-Json -Compress
