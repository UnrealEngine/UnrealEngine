// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class CommonUIToolset : ModuleRules
{
	public CommonUIToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"ToolsetRegistry",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UnrealEd",
			"InputCore",
			"Slate",
			"SlateCore",
			"UMG",
			"CommonUI",
			"CommonInput",
			// Reading action bindings instantiates FUIActionTag's static tag registrar in this
			// module, so the tag manager has to be linked here and not just via CommonUI.
			"GameplayTags",
			// Event Log tab: nomad tab registration and the struct details view for one event.
			"WorkspaceMenuStructure",
			"PropertyEditor",
		});
	}
}
