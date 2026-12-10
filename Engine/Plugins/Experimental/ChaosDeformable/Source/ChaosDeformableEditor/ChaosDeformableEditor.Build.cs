// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using UnrealBuildTool.Rules;

public class ChaosDeformableEditor : ModuleRules
{
	public ChaosDeformableEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
			);
				
		
		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
			);
			
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"UnrealEd",
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetDefinition",
				"AssetRegistry",
				"AssetTools",
				"Chaos",
				"ChaosCloth",
				"ChaosClothAssetEditorTools",
				"ChaosClothAssetEngine",
				"ChaosDeformableBaseEngine",
				"ChaosDeformableBaseTools",
				"ClothingSystemEditorInterface",
				"ClothingSystemRuntimeInterface",
				"ChaosDeformable",
				"ChaosDeformableAnimation",
				"ChaosDeformableEngine",
				"ChaosFlesh",
				"DataflowCore",
				"DataflowEditor",
				"DataflowEngine",
				"DataflowEnginePlugin",
				"DataflowSimulation",
				"EditorStyle",
				"Engine",
				"EditorFramework",
				"EditorStyle",
				"Projects",
				"Slate",
				"SlateCore",
				"StaticMeshDescription",
				"ToolMenus",
				// ... add private dependencies that you statically link with here ...
			}
			);

		if (Target.Platform != UnrealTargetPlatform.Win64)
		{
			PrivateDefinitions.Add("USE_USD_SDK=0");
		}

		bool bIsUsdSdkEnabled = UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);

		// USD caching builds only for Win64 Editor.
		if (bIsUsdSdkEnabled && (Target.Type == TargetType.Editor && Target.Platform == UnrealTargetPlatform.Win64))
		{
			bUseRTTI = true;
			PublicDefinitions.Add("DO_USD_CACHING=1");
		}
		else
		{
			PublicDefinitions.Add("DO_USD_CACHING=0");
		}


		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
			);
	}
}
