// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class MaterialBakeTool : ModuleRules
{
	public MaterialBakeTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		// Automation uses Python through its optional module interface without linking it into the bake tool.
		PrivateIncludePathModuleNames.Add("PythonScriptPlugin");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"MaterialBaking",
			"RenderCore",
			"RHI",
			"AssetRegistry",
			"AssetTools",
			"ImageCore",
			"InputCore",
			"TextureUtilitiesCommon",
			"PropertyEditor",
			"Projects",
			"Slate",
			"SlateCore",
		});
	}
}
