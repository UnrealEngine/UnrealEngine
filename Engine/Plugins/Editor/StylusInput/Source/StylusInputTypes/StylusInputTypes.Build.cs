// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	// StylusInputTypes is header-only by contract so that consumers can reference it through
	// Public/PrivateIncludePathModuleNames (headers only, no link) and stay independent of the StylusInput plugin.
	// See README.md, "Dependencies".
	public class StylusInputTypes : ModuleRules
	{
		public StylusInputTypes(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				[
					"Core",
				]
			);
		}
	}
}
