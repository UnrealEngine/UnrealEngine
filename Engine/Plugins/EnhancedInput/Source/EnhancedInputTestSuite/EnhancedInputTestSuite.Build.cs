// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class EnhancedInputTestSuite : ModuleRules
	{
		public EnhancedInputTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			// Test-only module, never useful in a precompiled engine
			PrecompileForTargets = PrecompileTargetsType.None;

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ApplicationCore",
					"Core",
					"CoreUObject",
					"Engine",
					"EnhancedInput",
					"GameplayTags",
					"InputCore",
				}
			);

			if (Target.bBuildEditor)
			{
				// FAutomationEditorCommonUtils::CreateNewMap; standalone test targets create worlds directly instead
				PrivateDependencyModuleNames.Add("UnrealEd");
			}
		}
	}
}
