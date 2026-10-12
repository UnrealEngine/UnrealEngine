// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModelContextProtocolEditor : ModuleRules
{
	public ModelContextProtocolEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// ModelContextProtocolModalDialogPump.cpp schedules an NSTimer on Mac, which needs the platform SDK headers.
		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			bRequiresPlatformSDK = true;
		}

		// Cross-module access to base ModelContextProtocol private headers so editor-only
		// code (e.g. the ToolHashMapping commandlet) can include them without promoting
		// them to the public API surface.
		PrivateIncludePaths.Add(System.IO.Path.Combine(PluginDirectory, "Source", "ModelContextProtocol", "Private"));

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"AssetDefinition",
				"EngineAssetDefinitions",
				"ModelContextProtocol",
				"ModelContextProtocolEngine",
				"Blutility"
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Projects",
				"InputCore",
				"EditorFramework",
				"UnrealEd",
				"ToolMenus",
				"CoreUObject",
				"Engine",
				"Json",
				"JsonUtilities",
				"Slate",
				"SlateCore",
				"BlueprintGraph",
				"DeveloperSettings",
				"JsonUtilitiesEditor",
				"SourceControl",
				"PropertyEditor"
			});
	}
}
