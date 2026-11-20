// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosRigidAssetEditor : ModuleRules
{
	public ChaosRigidAssetEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Engine",
				"UnrealEd",
				"SlateCore",
				"Slate",
				"DataflowCore",
				"DataflowEngine",
				"DataflowEnginePlugin",
				"DataflowEditor",
				"ChaosRigidAssetEngine",
				"ChaosRigidAssetNodes",
				"PhysicsAssetEditor",
				"InteractiveToolsFramework",
				"GeometryCore",
				"ModelingComponents"
			}
		);
		
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
			}
		);

		bAllowUETypesInNamespaces = true;

		SetupModulePhysicsSupport(Target);
	}
}
