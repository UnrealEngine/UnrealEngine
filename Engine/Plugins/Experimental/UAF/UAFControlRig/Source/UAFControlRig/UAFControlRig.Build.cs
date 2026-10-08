// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class UAFControlRig : ModuleRules
	{
		public UAFControlRig(ReadOnlyTargetRules Target) : base(Target)
		{
			bAllowUETypesInNamespaces = true;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"CoreUObject",
					"Engine",
					"Core",
					"ControlRig",
					"RigVM",
					"UAF",
					"UAFAnimGraph",
					"UAFAnimNode",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AnimationCore",
				}
			);

			if (Target.bBuildEditor == true)
			{
				PublicDependencyModuleNames.AddRange(
					new string[]
					{
						"ControlRigDeveloper"
					}
				);

				PrivateDependencyModuleNames.AddRange(
				   new string[]
				   {
						"WorkspaceEditor",
						"SlateCore",
						"Slate",
						"UAFUncookedOnly",
						"RigVMDeveloper",
				   });
			}
		}
	}
}
