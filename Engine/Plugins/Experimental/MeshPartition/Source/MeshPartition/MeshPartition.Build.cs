// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MeshPartition : ModuleRules
{
	public MeshPartition(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bAllowUETypesInNamespaces = true;

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"Landscape",
			}
		);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"DeveloperSettings",
				"DynamicMesh",
				"Engine",
				"GeometryCore",
				"MeshConversion",
				"MeshDescription",
				"PhysicsCore", // for collision mesh serialization
				"RenderCore",
				"RHI"
			}
			);

		if (Target.Type != TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("Renderer");
		}

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"DataLayerEditor",
					"DerivedDataCache",
				}
			);
			PrivateIncludePathModuleNames.AddRange([
				"UnrealEd",
			]);
			PublicIncludePathModuleNames.Add("DerivedDataCache");
		}
	}
}
