// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EntityInteractiveTools : ModuleRules
{
	public EntityInteractiveTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bAllowUETypesInNamespaces = true;

		PublicDependencyModuleNames.AddRange(
		new string[] {
			"Core",
			"CoreUObject",
			"Engine",
			"Component",
			"Entity",
			"InteractiveToolsFramework",
			"ModelingComponents",
			"ModelingComponentsEditorOnly",
			"MeshDescription"
		}
		);

		PrivateDependencyModuleNames.AddRange(
		new string[] {
			"ModelingToolsEditorMode",
			"UnrealEd",
			"Verse",
			"VerseNative"
		}
		);
	}
}
