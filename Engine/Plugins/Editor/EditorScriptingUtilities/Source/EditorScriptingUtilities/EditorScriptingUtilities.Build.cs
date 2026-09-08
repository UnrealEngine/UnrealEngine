// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class EditorScriptingUtilities : ModuleRules
	{
		public EditorScriptingUtilities(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"AssetRegistry",
					"Core",
					"CoreUObject",
					"Engine",
					"StaticMeshEditor",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AIGraph",               // UAIGraph / UAIGraphNode (subnode-aware paste)
					"AssetTools",
					"BlueprintGraph",
					"Kismet",                // FBlueprintEditorUtils (link)
					"MainFrame",
					"MeshDescription",
					"RawMesh",
					"Slate",
					"SlateCore",
					"StaticMeshDescription",
					"EditorFramework",
					"UnrealEd",
                    "SkeletalMeshUtilitiesCommon",
                    "LevelEditor",
					"SkeletalMeshEditor",
					"PhysicsCore",
					"PhysicsUtilities",
                }
            );
		}
	}
}
