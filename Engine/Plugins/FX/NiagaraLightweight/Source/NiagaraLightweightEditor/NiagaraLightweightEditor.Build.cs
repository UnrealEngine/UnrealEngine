// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class NiagaraLightweightEditor : ModuleRules
	{
		public NiagaraLightweightEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new[]
				{
					"Core",
					"CoreUObject",
					"Engine",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new[]
				{
					"ApplicationCore",
					"AssetDefinition",
					"ClassViewer",
					"ComputeFramework",
					"DesktopPlatform",
					"InputCore",
					"PropertyEditor",
					"RenderCore",
					"Slate",
					"SlateCore",
					"ToolMenus",
					"UMG",
					"UnrealEd",

					"Niagara",
					"NiagaraCore",
					"NiagaraEditor",
					"NiagaraLightweight",
				}
			);

			PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("ComputeFramework"), "Private"));
		}
	}
}
