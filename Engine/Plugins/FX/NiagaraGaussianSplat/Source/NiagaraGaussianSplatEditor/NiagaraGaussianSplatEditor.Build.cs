// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class NiagaraGaussianSplatEditor : ModuleRules
	{
		public NiagaraGaussianSplatEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			AddEngineThirdPartyPrivateStaticDependencies(
				Target,
				"zlib"
			);

			// We don't ahve zstd available on all platforms
			bool bHasZstd = (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture == UnrealArch.X64) 
				|| Target.Platform == UnrealTargetPlatform.Linux
				|| Target.Platform == UnrealTargetPlatform.LinuxArm64;
			if (bHasZstd)
			{
				AddEngineThirdPartyPrivateStaticDependencies(Target, "zstd");
			}
			PrivateDefinitions.Add("NIAGARA_GAUSSIAN_SPLAT_WITH_ZSTD=" + (bHasZstd ? "1" : "0"));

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
