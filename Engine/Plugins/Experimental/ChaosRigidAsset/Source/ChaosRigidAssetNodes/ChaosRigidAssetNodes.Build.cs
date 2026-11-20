// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosRigidAssetNodes : ModuleRules
{
	public ChaosRigidAssetNodes(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Engine",
				"DataflowCore",
				"DataflowEngine",
				"DataflowEnginePlugin",
				"DataflowNodes",
				"InteractiveToolsFramework",
				"GeometryCore",
				"DynamicMesh",
				"ChaosRigidAssetEngine"
			}
		);
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
			}
		);

		SetupModulePhysicsSupport(Target);

		if (Target.bBuildEditor)
		{
			PrivateIncludePathModuleNames.AddRange([
				"AssetTools",
				"UnrealEd",
			]);
		}

		bAllowUETypesInNamespaces = true;
	}
}
