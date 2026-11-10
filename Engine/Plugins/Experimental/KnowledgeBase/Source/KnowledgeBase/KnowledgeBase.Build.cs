// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class KnowledgeBase : ModuleRules
{
	public KnowledgeBase(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DeveloperSettings",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"DerivedDataCache",
				"Json",
				"Projects",
				"SQLiteCore",
			}
		);
	}
}
