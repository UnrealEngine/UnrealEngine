// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ControlRigKnowledgeBase : ModuleRules
	{
		public ControlRigKnowledgeBase(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"KnowledgeBase",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry",
					"ControlRig",
					"ControlRigDeveloper",
					"DeveloperSettings",
					"Engine",
					"Json",
					"RigVM",
					"RigVMDeveloper",

					// ControlRigSchema.h reaches the graph schema and through it the editor's compiler results log.
					"UnrealEd",
				}
			);
		}
	}
}
