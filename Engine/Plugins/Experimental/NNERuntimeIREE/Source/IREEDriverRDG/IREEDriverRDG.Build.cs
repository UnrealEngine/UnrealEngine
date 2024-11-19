// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IREEDriverRDG : ModuleRules
{
	public IREEDriverRDG(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"IREE",
				"NNE",
				"Projects",
				"RenderCore",
				"RHI",
				"IREEDriverRDGShaders" // TOTO remove
			}
		);

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicDefinitions.Add("WITH_IREE_DRIVER_RDG");
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			PublicDefinitions.Add("WITH_IREE_DRIVER_RDG");
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicDefinitions.Add("WITH_IREE_DRIVER_RDG");
		}
	}
}
