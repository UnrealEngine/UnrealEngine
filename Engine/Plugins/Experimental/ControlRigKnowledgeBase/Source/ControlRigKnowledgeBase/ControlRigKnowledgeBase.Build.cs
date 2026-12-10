// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
