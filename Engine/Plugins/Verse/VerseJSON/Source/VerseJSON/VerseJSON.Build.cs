// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseJSON : ModuleRules
{
	public VerseJSON(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/JSON", VerseScope.PublicAPI, VerseVNI.Disabled);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"RapidJSON",
				"VerseNative"
			}
			);
	}
}
