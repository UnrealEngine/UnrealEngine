// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class InterchangePipelines : ModuleRules
	{
		public InterchangePipelines(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"InterchangeCore",
					"InterchangeCommon",
					"InterchangeEngine",
					"InterchangeFactoryNodes",
					"InterchangeNodes",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ApplicationCore",
					"CinematicCamera",
					"DeveloperSettings",
					"DynamicMesh",
					"GeometryCache",
					"GeometryCore",
					"GLTFCore",
					"InputCore",
					"InterchangeImport",
					"LevelSequence",
					"MeshConversion",
					"MeshDescription",
					"MeshUtilitiesCommon",
					"Slate",
					"SlateCore",
					"StaticMeshDescription",
					"UnrealUSDWrapper",
					"USDClasses",
					"USDUtilities",
				}
			);

			if (Target.Type == TargetType.Editor)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"MainFrame",
						"ModelingComponents",
						"PhysicsUtilities",
						"TextureUtilitiesCommon",
						"UnrealEd",
					}
				);
			}

			bDisableAutoRTFMInstrumentation = true;
		}
	}
}
