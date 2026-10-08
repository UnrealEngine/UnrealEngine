// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// IOS PGO platform implementation (primarily used to test PGO locally with editor builds)
	/// </summary>
	internal sealed class IOSPGOPlatform : ApplePGOPlatform
	{
		public override UnrealTargetPlatform GetPlatform() => UnrealTargetPlatform.IOS;
	}
}
