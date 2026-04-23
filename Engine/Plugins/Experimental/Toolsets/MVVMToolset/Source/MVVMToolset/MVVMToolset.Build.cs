// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MVVMToolset : ModuleRules
{
	public MVVMToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;
		bUseUnity = true;

		PublicDependencyModuleNames.Add("Core");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetRegistry",
			"BlueprintGraph",
			"CoreUObject",
			"Engine",
			"Json",
			"Kismet",
			"ModelViewViewModel",
			"ModelViewViewModelBlueprint",
			"ToolsetRegistry",
			"UnrealEd",
			"UMGEditor",
		});
	}
}
