// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IasTool : ModuleRules
{
	public IasTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"MainLoop",
				"IoStoreOnDemandUtilities",
				"Projects"
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
