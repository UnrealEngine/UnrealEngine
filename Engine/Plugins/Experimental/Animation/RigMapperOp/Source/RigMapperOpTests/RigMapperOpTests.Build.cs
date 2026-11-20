// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class RigMapperOpTests : ModuleRules
{
	public RigMapperOpTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"IKRig",
				"IKRigEditor",
				"RigMapper",
				"RigMapperOp",
				"Slate",
				"SlateCore",
				"UnrealEd"
			}
		);
	}
}
