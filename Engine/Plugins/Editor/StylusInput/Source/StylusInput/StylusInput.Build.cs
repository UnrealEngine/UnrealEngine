// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class StylusInput : ModuleRules
	{
		public StylusInput(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				[
					"Core",
					"CoreUObject",
					"EditorSubsystem",
					"Engine",
					"Slate",
					"UnrealEd",
				]
			);

			PrivateDependencyModuleNames.AddRange(
				[
					"SlateCore",
				]
			);

			const bool bUseWintab = true;
			const bool bWintabAsDefault = false;

#pragma warning disable CS0162
			if (Target.Platform == UnrealTargetPlatform.Win64 && bUseWintab)
			{
				PrivateDependencyModuleNames.Add("Wintab");
			}
#pragma warning restore CS0162

			PublicDefinitions.Add(bUseWintab ? "STYLUSINPUT_USE_WINTAB=1" : "STYLUSINPUT_USE_WINTAB=0");
			PublicDefinitions.Add(bWintabAsDefault ? "STYLUSINPUT_USE_WINTAB_AS_DEFAULT=1" : "STYLUSINPUT_USE_WINTAB_AS_DEFAULT=0");
		}
	}
}
