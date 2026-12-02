// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MeshPaintingToolset : ModuleRules
	{
		public MeshPaintingToolset(ReadOnlyTargetRules Target) : base(Target)
		{
			// FGlobalTextureOverrideState subscribes to FCoreUObjectDelegates::OnObjectModified,
			// which can broadcast inside AutoRTFM transactions.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

            PrivateDependencyModuleNames.AddRange(
                new string[] {
                    "Core",
                    "CoreUObject",
                    "Engine",
					"RenderCore",
					"RHI",
					"MeshDescription",
					"StaticMeshDescription",
					"GeometryCollectionEngine",
					"TypedElementFramework",
					"TypedElementRuntime",
					"UnrealEd",
					"InterchangeEngine",
					"InterchangePipelines",
					"Chaos",
					"ImageCore",
					"InputCore",
					"Landscape",
					"Slate",
					"SlateCore"
				}
                );

                PublicDependencyModuleNames.AddRange(
                new string[] {
					"InteractiveToolsFramework",
					"MeshPaintingCore",
					"EditorInteractiveToolsFramework",
					"GeometryCore",
                }
            );

			AddEngineThirdPartyPrivateStaticDependencies(Target, "Embree");
        }
    }
}
