// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class UAFAnimGraphUncookedOnly : ModuleRules
	{
		public UAFAnimGraphUncookedOnly(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"UAF",
					"UAFUncookedOnly",
					"UAFAnimGraph",
					"RigVMDeveloper",
					"BlueprintGraph",	// For K2 schema
					"AnimGraph",
					"RigVM",
					"SlateCore",
					"Slate",
				}
			);

			if (Target.bBuildEditor)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"UnrealEd",
						"BlueprintGraph",
						"WorkspaceEditor",
						"UAFEditor",
						"RigVMEditor",
					}
				);
			}
		}
	}
}