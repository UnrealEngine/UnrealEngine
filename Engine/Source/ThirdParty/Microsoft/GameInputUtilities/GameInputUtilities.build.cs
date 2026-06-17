// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class GameInputUtilities : ModuleRules
	{
		public GameInputUtilities(ReadOnlyTargetRules Target) : base(Target)
		{
			// Game input is only available on microsoft targets. Dont pull in any modules if
			// we aren't compiling for that
			if (Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft))
			{
				// The shim pulls in MicrosoftGameInput/GameInput.h, whose include path and import
	            // library are supplied by GameInputLibrary. This is its only dependency.
	            PublicDependencyModuleNames.Add("GameInputLibrary");
			}
		}
	}
}
