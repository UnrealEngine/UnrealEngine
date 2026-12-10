// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
