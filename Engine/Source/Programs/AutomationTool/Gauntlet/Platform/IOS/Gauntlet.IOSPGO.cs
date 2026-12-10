// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
