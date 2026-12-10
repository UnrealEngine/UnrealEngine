// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class PlayCheckSceneTests : ModuleRules
{
	public PlayCheckSceneTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Json",
				"JsonUtilities",
				"ModularTestFramework",
				// FChaosScene::Flush: the trace tests query a transient world that never ticks physics.
				"PhysicsCore",
				"PlayCheckScene",
				// Bodies whose collision the ground tests choose shape by shape: complex as simple, or two boxes in one.
				"ProceduralMeshComponent",
			}
		);

		// The benchmark times ToolsetRegistry's JSON pipeline, the one tool results go through; the registry is Win64 only.
		bool bWithRegistry = Target.Platform == UnrealTargetPlatform.Win64;
		if (bWithRegistry)
		{
			PrivateDependencyModuleNames.Add("ToolsetRegistry");
		}
		PrivateDefinitions.Add("WITH_TOOLSET_REGISTRY_BENCH=" + (bWithRegistry ? "1" : "0"));

		// The benchmark's T3D comparison uses the editor's copy-paste exporter.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
	}
}
