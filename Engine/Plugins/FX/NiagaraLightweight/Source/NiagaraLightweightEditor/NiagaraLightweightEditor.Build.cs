// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
					"EditorWidgets",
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

			// The asset-backed collision module's header lives in NiagaraLightweight/Private; the customization needs it.
			PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("NiagaraLightweight"), "Private"));

			// Reach NiagaraEditor's distribution-customization header to register the Vec4 instanced layout from our IDetailCustomization.
			PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("NiagaraEditor"), "Private"));
		}
	}
}
