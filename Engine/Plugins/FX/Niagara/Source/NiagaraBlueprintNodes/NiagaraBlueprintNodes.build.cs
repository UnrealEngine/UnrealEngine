// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class NiagaraBlueprintNodes : ModuleRules
{
	public NiagaraBlueprintNodes(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"BlueprintGraph", // Internal/K2Node_DataChannelBase.h exposes UK2Node to dependents
			}
		);


		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"UnrealEd",
				"Engine",
				"NiagaraCore",
				"Niagara",
				"Kismet",
				"BlueprintEditorLibrary",
				"StructUtilsEditor",
				"SlateCore",
				"Slate",
				"PropertyEditor",
			}
		);
	}
}
