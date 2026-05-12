// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MediaStream : ModuleRules
{
	public MediaStream(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Engine",
				"MediaAssets",
				"MediaUtils"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"LevelSequence",
				"MediaCompositing",
				"MovieScene"
			}
		);

		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"DesktopWidgets",
					"PropertyEditor",
					"Slate",
					"SlateCore",
					"UnrealEd"
				}
			);
		}
	}
}
