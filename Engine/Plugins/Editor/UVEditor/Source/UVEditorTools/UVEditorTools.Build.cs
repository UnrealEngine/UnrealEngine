// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class UVEditorTools : ModuleRules
{
	public UVEditorTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"InteractiveToolsFramework",
		]);


		PrivateDependencyModuleNames.AddRange([
			// NOTE: UVEditorTools is a separate module so that it doesn't rely on the editor.
			// So, do not add editor dependencies here.
				
			"Engine",
			"SlateCore",
			"RenderCore",
			"RHI",
					
			"DynamicMesh",
			"GeometryCore",
			"InputCore", // EKey
			"GeometryAlgorithms",
			"ModelingComponents",
			"ModelingOperators",
			"TextureUtilitiesCommon"
		]);

		PrivateIncludePathModuleNames.AddRange([
			"AssetTools",
			"ContentBrowser",
		]);
	}
}
