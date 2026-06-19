// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class GameInputUtilities : ModuleRules
	{
		public GameInputUtilities(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.Add("Core");
			
			if (Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft))
			{
				// The shim pulls in MicrosoftGameInput/GameInput.h, whose include path and import
	            // library are supplied by GameInputLibrary. This is its only dependency.
	            PublicDependencyModuleNames.Add("GameInputLibrary");
			}

			PrivateDefinitions.Add("GAME_INPUT_SUPPORT=" + (Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft) ? "1" : "0"));
		}
	}
}
