// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class GameInputUtilities : ModuleRules
	{
		protected virtual bool bSupportsNuGetLibrary => Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft);

		public GameInputUtilities(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.Add("Core");

			// The shim pulls in MicrosoftGameInput/GameInput.h, whose include path and import
			// library are supplied by GameInputLibrary. This is its only dependency. This module
			// lives under ThirdParty/Microsoft, so it is only ever compiled on Microsoft platforms
			// where that library is available.
			PublicDependencyModuleNames.Add("GameInputLibrary");

			PublicDefinitions.Add("UE_GAME_INPUT_SUPPORTS_NUGET=" + (bSupportsNuGetLibrary ? "1" : "0"));
		}
	}
}
