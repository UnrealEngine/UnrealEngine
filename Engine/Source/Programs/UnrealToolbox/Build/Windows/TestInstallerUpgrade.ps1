# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

[CmdletBinding()]
param(
	[Parameter(Mandatory = $true)]
	[string] $MsiPath,
	[Parameter(Mandatory = $true)]
	[ValidateRange(0, 2147483647)]
	[int] $Change,
	[string] $ExpectedServerUrl = 'http://localhost:13340'
)

$ErrorActionPreference = 'Stop'

function Assert-True([bool] $Condition, [string] $Message) {
	if (!$Condition) { throw $Message }
}

function Read-Rows($Database, [string] $Query, [int] $Columns) {
	$view = $Database.OpenView($Query)
	try {
		[void] $view.Execute()
		while ($null -ne ($record = $view.Fetch())) {
			try {
				$row = @()
				for ($index = 1; $index -le $Columns; $index++) { $row += $record.StringData($index) }
				Write-Output -NoEnumerate $row
			}
			finally { [Runtime.InteropServices.Marshal]::FinalReleaseComObject($record) | Out-Null }
		}
	}
	finally {
		[void] $view.Close()
		[Runtime.InteropServices.Marshal]::FinalReleaseComObject($view) | Out-Null
	}
}

function Matches-Version($Row, [version] $Version) {
	$attributes = [int] $Row[3]
	if ($Row[1]) {
		$minimum = [version] $Row[1]
		if ($Version -lt $minimum -or ($Version -eq $minimum -and !($attributes -band 256))) { return $false }
	}
	if ($Row[2]) {
		$maximum = [version] $Row[2]
		if ($Version -gt $maximum -or ($Version -eq $maximum -and !($attributes -band 512))) { return $false }
	}
	return $true
}

$helper = Join-Path $PSScriptRoot 'WriteInstallerVersion.ps1'
$tempParent = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\', '/')
$tempName = 'ToolboxInstallerValidation-' + [guid]::NewGuid().ToString('N')
$tempRoot = Join-Path $tempParent $tempName
[IO.Directory]::CreateDirectory($tempRoot) | Out-Null
try {
	# Fixed expectations cover both MSI field rollovers and the supported CL range.
	$cases = @{
		0 = '128.0.0'
		1 = '128.0.1'
		65535 = '128.0.65535'
		65536 = '128.1.0'
		16777215 = '128.255.65535'
		16777216 = '129.0.0'
		2147483647 = '255.255.65535'
	}
	foreach ($entry in $cases.GetEnumerator()) {
		$output = Join-Path $tempRoot ($entry.Key.ToString() + '.wxi')
		& $helper -Change $entry.Key -OutputFile $output
		[xml] $include = Get-Content -LiteralPath $output -Raw
		Assert-True ($include.DocumentElement.NamespaceURI -eq 'http://schemas.microsoft.com/wix/2006/wi') 'Version include has an unexpected namespace'
		$definition = $include.SelectSingleNode('//processing-instruction("define")')
		Assert-True ($definition.Value.Trim() -eq ('ToolboxMsiVersion="' + $entry.Value + '"')) "Incorrect version at CL $($entry.Key)"
	}
	foreach ($invalid in @('-1', '2147483648', 'not-a-changelist')) {
		$output = Join-Path $tempRoot 'invalid.wxi'
		$rejected = $false
		try { & $helper -Change $invalid -OutputFile $output }
		catch { $rejected = $true }
		Assert-True ($rejected -and !(Test-Path -LiteralPath $output)) "Version helper accepted invalid CL '$invalid'"
	}
}
finally {
	$resolvedTemp = [IO.Path]::GetFullPath($tempRoot)
	Assert-True (([IO.Path]::GetDirectoryName($resolvedTemp) -eq $tempParent) -and ([IO.Path]::GetFileName($resolvedTemp) -eq $tempName)) 'Refusing cleanup outside the owned temporary directory'
	Remove-Item -LiteralPath $resolvedTemp -Recurse -Force
}

$installer = New-Object -ComObject WindowsInstaller.Installer
$database = $null
try {
	$database = $installer.OpenDatabase((Resolve-Path -LiteralPath $MsiPath).Path, 0)
	$properties = @{}
	foreach ($row in (Read-Rows $database 'SELECT `Property`, `Value` FROM `Property`' 2)) { $properties[$row[0]] = $row[1] }
	$bytes = [BitConverter]::GetBytes($Change)
	$expectedVersion = '{0}.{1}.{2}' -f (128 + $bytes[3]), $bytes[2], [BitConverter]::ToUInt16($bytes, 0)
	Assert-True ($properties.ProductVersion -eq $expectedVersion) "MSI ProductVersion must be $expectedVersion"
	Assert-True ($properties.SERVER_URL -eq $ExpectedServerUrl) "MSI SERVER_URL must be $ExpectedServerUrl"
	Assert-True ([guid] $properties.ProductCode -ne [guid] '4D59FD3A-A77D-4DD4-87FE-3A55F70F07C3') 'MSI retains the legacy ProductCode'
	Assert-True ([guid] $properties.UpgradeCode -eq [guid] 'E2A18E8C-C66F-4D6F-89EA-15B063C79F26') 'MSI changed the upgrade family'

	$upgrades = @(Read-Rows $database 'SELECT `UpgradeCode`, `VersionMin`, `VersionMax`, `Attributes`, `ActionProperty` FROM `Upgrade`' 5)
	$family = @($upgrades | Where-Object { [guid] $_[0] -eq [guid] $properties.UpgradeCode })
	$removal = @($family | Where-Object { !([int] $_[3] -band 2) })
	Assert-True (@($removal | Where-Object { Matches-Version $_ ([version] '6.0.0') }).Count -gt 0) 'Legacy MSI is not eligible for removal'
	if ($Change -gt 0) {
		$previousBytes = [BitConverter]::GetBytes([int] ($Change - 1))
		$previousVersion = '{0}.{1}.{2}' -f (128 + $previousBytes[3]), $previousBytes[2], [BitConverter]::ToUInt16($previousBytes, 0)
		Assert-True (@($removal | Where-Object { Matches-Version $_ ([version] $previousVersion) }).Count -gt 0) 'Previous packed MSI version is not eligible for removal'
	}
	Assert-True (@($removal | Where-Object { Matches-Version $_ ([version] $expectedVersion) }).Count -eq 0) 'Same-version MSI must not be silently replaced'
	$same = @($family | Where-Object { ([int] $_[3] -band 2) -and $_[4] -eq 'TOOLBOX_SAME_VERSION_INSTALLED' -and (Matches-Version $_ ([version] $expectedVersion)) })
	Assert-True ($same.Count -eq 1) 'Same-version detection is missing'
	Assert-True ($same[0][1] -eq $expectedVersion -and $same[0][2] -eq $expectedVersion) 'Same-version detection must target exactly this version'
	$future = @($family | Where-Object { ([int] $_[3] -band 2) -and $_[4] -eq 'WIX_DOWNGRADE_DETECTED' -and $_[1] -eq $expectedVersion -and !$_[2] -and !([int] $_[3] -band 256) })
	Assert-True ($future.Count -eq 1) 'Newer-version detection is missing'
	$conditions = @(Read-Rows $database 'SELECT `Condition` FROM `LaunchCondition`' 1 | ForEach-Object { ($_[0] -replace '\s+', '').ToUpperInvariant() })
	Assert-True ($conditions -contains 'INSTALLEDORNOTTOOLBOX_SAME_VERSION_INSTALLED') 'Same-version replacement is not blocked while allowing maintenance'
	Assert-True (($conditions -contains 'INSTALLEDORNOTWIX_DOWNGRADE_DETECTED') -or ($conditions -contains 'NOTWIX_DOWNGRADE_DETECTED')) 'Downgrade is not blocked'

	$sequence = @{}
	foreach ($row in (Read-Rows $database 'SELECT `Action`, `Condition`, `Sequence` FROM `InstallExecuteSequence`' 3)) { $sequence[$row[0]] = $row }
	Assert-True ([int] $sequence.RemoveExistingProducts[2] -gt [int] $sequence.InstallInitialize[2]) 'Old removal must be inside the rollback transaction'
	Assert-True ([int] $sequence.RemoveExistingProducts[2] -lt [int] $sequence.ProcessComponents[2]) 'Old removal must precede component processing'
	Assert-True ([int] $sequence.RemoveExistingProducts[2] -lt [int] $sequence.InstallFiles[2]) 'Old removal must precede new files'
	Assert-True (($sequence.CloseToolbox[1] -replace '\s+', '').ToUpperInvariant() -eq 'INSTALLEDAND!UNREALTOOLBOX=3') 'Close action must remain enabled for installed-feature maintenance and removal'
	Assert-True ([int] $sequence.CloseToolbox[2] -lt [int] $sequence.InstallValidate[2]) 'Close action must precede install validation'
	Assert-True (($sequence.LaunchToolbox[1] -replace '\s+', '').ToUpperInvariant() -eq 'NOTREMOVEANDNOTUPGRADINGPRODUCTCODEAND&UNREALTOOLBOX=3') 'Launch action must exclude removal and upgrade removal'
	Assert-True ([int] $sequence.LaunchToolbox[2] -gt [int] $sequence.InstallFinalize[2]) 'Launch must follow successful finalization'
	$actions = @{}
	foreach ($row in (Read-Rows $database 'SELECT `Action`, `Type`, `Source`, `Target` FROM `CustomAction`' 4)) { $actions[$row[0]] = $row }
	Assert-True ($actions.CloseToolbox[2] -eq 'UnrealToolbox.exe' -and $actions.CloseToolbox[3] -eq '-Close -NoUpdate') 'Close must use the installed launcher without invoking self-update'
	Assert-True (([int] $actions.CloseToolbox[1] -band 64) -eq 0) 'Installer must check close failures'
	$upgradeCondition = 'NOTINSTALLEDANDWIX_UPGRADE_DETECTED'
	Assert-True (($sequence.CloseToolboxForUpgrade[1] -replace '\s+', '').ToUpperInvariant() -eq ($upgradeCondition + 'ANDTOOLBOX_INSTALLED_EXE')) 'Upgrade close must require an existing launcher and an incoming major upgrade'
	Assert-True (($sequence.WixCloseApplications[1] -replace '\s+', '').ToUpperInvariant() -eq $upgradeCondition) 'Process detection must only run for an incoming major upgrade'
	Assert-True (($sequence.CheckToolboxClosed[1] -replace '\s+', '').ToUpperInvariant() -eq ($upgradeCondition + 'ANDTOOLBOXRUNNING')) 'Shutdown warning must require a running process during an incoming major upgrade'
	Assert-True ([int] $sequence.CloseToolboxForUpgrade[2] -gt [int] $sequence.AppSearch[2] -and [int] $sequence.CloseToolboxForUpgrade[2] -gt [int] $sequence.CostFinalize[2]) 'Upgrade close must follow launcher lookup and costing'
	Assert-True ([int] $sequence.CloseToolboxForUpgrade[2] -lt [int] $sequence.WixCloseApplications[2]) 'Process detection must follow the graceful close attempt'
	Assert-True ([int] $sequence.WixCloseApplications[2] -lt [int] $sequence.CheckToolboxClosed[2]) 'Shutdown warning must follow process detection'
	Assert-True ([int] $sequence.CheckToolboxClosed[2] -lt [int] $sequence.CloseToolbox[2] -and [int] $sequence.CheckToolboxClosed[2] -lt [int] $sequence.InstallInitialize[2]) 'Shutdown warning must precede checked close and transaction initialization'
	Assert-True ([int] $actions.CloseToolboxForUpgrade[1] -eq 114 -and $actions.CloseToolboxForUpgrade[2] -eq 'TOOLBOX_INSTALLED_EXE' -and $actions.CloseToolboxForUpgrade[3] -eq '-Close -NoUpdate') 'Upgrade close must synchronously attempt the existing launcher and defer failure handling to the process check'
	Assert-True ([int] $actions.CheckToolboxClosed[1] -eq 19) 'Shutdown warning must abort installation'
	Assert-True ($actions.CheckToolboxClosed[3] -like '*tray menu*run this installer again*Task Manager*Details*UnrealToolbox.exe*') 'Shutdown warning must include tray exit, rerun, and Task Manager guidance'
	$runningChecks = @(Read-Rows $database 'SELECT `Target`, `Condition`, `Attributes`, `Property` FROM `WixCloseApplication`' 4)
	Assert-True ($runningChecks.Count -eq 1 -and $runningChecks[0][0] -eq 'UnrealToolbox.exe' -and $runningChecks[0][3] -eq 'ToolboxRunning') 'Process detection must cover installed and cached Toolbox by executable name'
	Assert-True (($runningChecks[0][1] -replace '\s+', '').ToUpperInvariant() -eq $upgradeCondition) 'Process detection row must be scoped to incoming major upgrades'
	Assert-True ([int] $runningChecks[0][2] -eq 0) 'Process detection must not close windows, prompt, terminate processes, or request a reboot'
	$launcherSearch = @(Read-Rows $database 'SELECT `Property`, `Signature_` FROM `AppSearch`' 2 | Where-Object { $_[0] -eq 'TOOLBOX_INSTALLED_EXE' })
	Assert-True ($launcherSearch.Count -eq 1 -and $launcherSearch[0][1] -eq 'ToolboxInstalledExecutable') 'Launcher lookup must include a file existence check'
	$launcherComponents = @(Read-Rows $database 'SELECT `Signature_`, `ComponentId`, `Type` FROM `CompLocator`' 3 | Where-Object { $_[0] -eq 'ToolboxInstalledExecutable' })
	Assert-True ($launcherComponents.Count -eq 1 -and [guid] $launcherComponents[0][1] -eq [guid] '0C66C642-4958-4472-956B-180844FE0397' -and [int] $launcherComponents[0][2] -eq 1) 'Launcher lookup must use the registered launcher file keypath'
	$launcherFiles = @(Read-Rows $database 'SELECT `Signature`, `FileName` FROM `Signature`' 2 | Where-Object { $_[0] -eq 'ToolboxInstalledExecutable' })
	Assert-True ($launcherFiles.Count -eq 1 -and ($launcherFiles[0][1] -replace '^.*\|', '') -eq 'UnrealToolbox.exe') 'Launcher lookup must require UnrealToolbox.exe'
	$files = @(Read-Rows $database 'SELECT `FileName` FROM `File`' 1 | ForEach-Object { $_[0] -replace '^.*\|', '' })
	Assert-True ($files -contains 'UnrealToolbox.exe' -and $files -contains 'UnrealToolbox.dll') 'MSI must include both launcher and managed application'
	$shortcutAppIds = @(Read-Rows $database 'SELECT `Shortcut_`, `PropertyKey`, `PropVariantValue` FROM `MsiShortcutProperty`' 3 | Where-Object { $_[0] -eq 'UnrealToolboxShortcut' -and $_[1] -eq 'System.AppUserModel.ID' })
	Assert-True ($shortcutAppIds.Count -eq 1 -and $shortcutAppIds[0][2] -eq 'Unreal Toolbox') 'Start menu shortcut must match the running Toolbox AppUserModelID'
	Write-Output "PASS: version boundaries and read-only MSI upgrade checks for $expectedVersion ($($properties.ProductCode))"
	Write-Output 'Installation, removal, rollback, running-process shutdown, and settings preservation require separate isolated-machine validation.'
}
finally {
	if ($null -ne $database) { [Runtime.InteropServices.Marshal]::FinalReleaseComObject($database) | Out-Null }
	[Runtime.InteropServices.Marshal]::FinalReleaseComObject($installer) | Out-Null
}
