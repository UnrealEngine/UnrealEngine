// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MVVMToolset : ModuleRules
{
	public MVVMToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetRegistry",
			"BlueprintEditorLibrary",
			"BlueprintGraph",
			"CoreUObject",
			"Engine",
			"FieldNotification",
			"Json",
			"Kismet",
			"ModelViewViewModel",
			"ModelViewViewModelBlueprint",
			"ModelViewViewModelEditor",
			"Slate",
			"SlateCore",
			"ToolsetRegistry",
			"ToolsetRegistryEditor",
			"UnrealEd",
			"UMG",
			"UMGEditor",
		});
	}
}
