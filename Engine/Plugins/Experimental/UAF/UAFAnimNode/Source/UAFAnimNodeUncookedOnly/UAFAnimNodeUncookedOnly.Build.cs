// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class UAFAnimNodeUncookedOnly : ModuleRules
	{
		public UAFAnimNodeUncookedOnly(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
					"Core",
					"CoreUObject",
					"Engine",
					"UAF",
					"UAFUncookedOnly",
					"UAFAnimNode",
					"RigVM",
					"RigVMDeveloper",
					"PropertyBindingUtils",
					"Slate",
					"ToolMenus",
					"InputCore",
					"SlateCore",
					"UnrealEd",
					"WorkspaceEditor",
				}
			);
		}
	}
}
