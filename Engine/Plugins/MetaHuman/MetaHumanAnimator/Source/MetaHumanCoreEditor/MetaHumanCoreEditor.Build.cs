// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanCoreEditor : ModuleRules
{
	public MetaHumanCoreEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddRange(new string[]
		{
			"Settings",
		});

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"CoreUObject",
			"UnrealEd",
			"Engine",
			"AssetDefinition",
			"RigLogicModule",
			"PropertyEditor",
			"Slate",
			"SlateCore",
			"ToolWidgets",
			"InputCore",
			"MetaHumanCore",
			"CaptureDataCore",
			"CaptureDataEditor"
		});
	}
}
