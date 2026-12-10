# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

[CmdletBinding()]
param(
	[Parameter(Mandatory = $true)]
	[ValidateRange(0, 2147483647)]
	[int] $Change,
	[Parameter(Mandatory = $true)]
	[string] $OutputFile
)

$ErrorActionPreference = 'Stop'

# MSI compares only three version fields, bounded by 255.255.65535.
# Reserve the upper half of the first field to sort after legacy engine versions.
# BuildGraph uses changelist zero for local builds without Perforce.
$major = 128 + ($Change -shr 24)
$minor = ($Change -shr 16) -band 255
$build = $Change -band 65535
$version = "$major.$minor.$build"
$fullPath = [IO.Path]::GetFullPath($OutputFile)
[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($fullPath)) | Out-Null
$content = @"
<?xml version="1.0" encoding="utf-8"?>
<Include xmlns="http://schemas.microsoft.com/wix/2006/wi">
	<?define ToolboxMsiVersion="$version" ?>
</Include>
"@
[IO.File]::WriteAllText($fullPath, $content, [Text.UTF8Encoding]::new($false))
