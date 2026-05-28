// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class NiagaraGaussianSplatEditor : ModuleRules
	{
		public NiagaraGaussianSplatEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			AddEngineThirdPartyPrivateStaticDependencies(
				Target,
				"zlib",
				"zstd"
			);

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"Slate",
					"SlateCore",
					"InputCore",
					"RenderCore",
					"RHI",
					"AssetDefinition",
					"EditorFramework",
					"UnrealEd",
					"AssetTools",
					"GaussianSplat",
					"NiagaraGaussianSplat",
					"ToolMenus",
					"GraphEditor",
					"Niagara",
					"NiagaraEditor"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"AdvancedPreviewScene",
				}
			);
		}
	}
}
