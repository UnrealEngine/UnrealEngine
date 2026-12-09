// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ChaosDeformableBaseTools : ModuleRules
{
	public ChaosDeformableBaseTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"ChaosDeformableBaseEngine",
				"ClothingSystemEditorInterface",
				"ClothingSystemRuntimeInterface",
				"UnrealEd"  // For the thumbnail renderer base
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"PropertyEditor",
				"Slate",
				"SlateCore"
			}
		);
	}
}
