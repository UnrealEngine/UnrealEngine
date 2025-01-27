// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class AnimNextControlRig : ModuleRules
	{
		public AnimNextControlRig(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"CoreUObject",
					"Engine",
					"Core",
					"ControlRig",
					"ControlRigDeveloper",
					"RigVM",
					"AnimNext",
					"AnimNextAnimGraph",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"WorkspaceEditor",
					"SlateCore",
					"Slate",
					"RigVMEditor",
					"AnimNextUncookedOnly",
					"RigVMDeveloper",
				}
			);
		}
	}
}
