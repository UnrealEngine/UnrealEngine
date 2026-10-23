// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MutableAgentSkills : ModuleRules
{
	public MutableAgentSkills(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"UnrealEd",
				"ToolsetRegistry",          // UAgentSkill
				"CustomizableObjectEditor", // UCustomizableObjectScriptingSubsystem, whose tools the skills teach
			}
		);
	}
}
