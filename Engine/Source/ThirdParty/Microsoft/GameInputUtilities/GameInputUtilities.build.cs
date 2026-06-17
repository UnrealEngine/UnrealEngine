// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class GameInputUtilities : ModuleRules
	{
		public GameInputUtilities(ReadOnlyTargetRules Target) : base(Target)
		{
			Type = ModuleType.External;

			// Owns GameInputBaseIncludes.h — the canonical shim that selects the correct
			// GameInput header and defines the GAMEINPUT_API_VERSION / UE_GAMEINPUT_SUPPORTS_*
			// macros. External module, so the Public include path must be added explicitly.
			PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Public"));

			// The shim pulls in MicrosoftGameInput/GameInput.h, whose include path and import
			// library are supplied by GameInputLibrary. This is its only dependency.
			PublicDependencyModuleNames.Add("GameInputLibrary");
		}
	}
}
