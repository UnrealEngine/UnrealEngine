// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class UAFCQTestSuite : ModuleRules
{
	public UAFCQTestSuite(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bTreatAsEngineModule = true;

		PublicIncludePaths.AddRange(
			new string[] {
				// ... add public include paths required here ...
			}
		);
				
		
		PrivateIncludePaths.AddRange(
			new string[] {
				// ... add other private include paths required here ...
			}
		);
			
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"UnrealEd"
				// ... add other public dependencies that you statically link with here ...
			}
		);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"CQTest",
				"Engine",
				"PropertyEditor",
				"UAF",
				"WorkspaceEditor",
				"UAFEditor",
				"StateTreeModule",
				"UAFStateTree",
				"UAFTestSuite",
				"UAFStateTreeEditor",
				"UAFAnimGraph",
				"UAFAnimGraphEditor",
				"UAFUncookedOnly",
				"RigVM",
				"RigVMDeveloper",
				"UAFAnimNode",
				"UAFAnimNodeTestData",
				"PropertyBindingUtils",
				"UAFChooser",
				"BlueprintGraph"

				// ... add private dependencies that you statically link with here ...
			}
		);

		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
				// ... add any modules that your module loads dynamically here ...
			}
		);
	}
}
