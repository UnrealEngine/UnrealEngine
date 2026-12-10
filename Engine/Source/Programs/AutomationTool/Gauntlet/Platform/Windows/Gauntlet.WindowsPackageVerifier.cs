// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// Package verifier for Win64 staged builds: the staging manifest check of <see cref="StagedPackageVerifier"/>. It removes nothing
	/// after the run: a local device runs the package where it was staged, and a remote Windows device runs a copy in its fixed
	/// Gauntlet_&lt;Project&gt;_&lt;Platform&gt; folder that the next deploy overwrites (Gauntlet.TargetDeviceRemoteWin.cs, GetRemoteRoot).
	/// </summary>
	internal class WindowsPackageVerifier : StagedPackageVerifier
	{
		protected override UnrealTargetPlatform Platform => UnrealTargetPlatform.Win64;
	}
}
