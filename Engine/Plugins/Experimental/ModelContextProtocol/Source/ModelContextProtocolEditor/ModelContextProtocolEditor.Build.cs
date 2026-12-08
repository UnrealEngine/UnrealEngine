// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModelContextProtocolEditor : ModuleRules
{
	public ModelContextProtocolEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module subscribes to FCoreUObjectDelegates::OnObjectRenamed, which can be broadcast inside an AutoRTFM transaction.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// ModelContextProtocolModalDialogPump.cpp schedules an NSTimer on Mac, which needs the platform SDK headers.
		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			bRequiresPlatformSDK = true;
		}

		// Keep the server and settings headers private to ModelContextProtocol.
		PrivateIncludePaths.Add(System.IO.Path.Combine(PluginDirectory, "Source", "ModelContextProtocol", "Private"));

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"ModelContextProtocol",
				"ModelContextProtocolEngine"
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
				"DeveloperSettings",
				"PropertyEditor",
				"TypedElementFramework",
				"TypedElementRuntime"
			});

		// ModelContextProtocolLoopingIterate.cpp compiles changed commandlet source with Live Coding
		if (Target.bWithLiveCoding)
		{
			PrivateDependencyModuleNames.Add("LiveCoding");
		}
	}
}
