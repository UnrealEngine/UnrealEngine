// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// Build with -noEntitlements so the client can access replays and profiles under -userdir.
	/// </summary>
	internal sealed class MacPGOPlatform : ApplePGOPlatform
	{
		public override UnrealTargetPlatform GetPlatform() => UnrealTargetPlatform.Mac;
	}
}
