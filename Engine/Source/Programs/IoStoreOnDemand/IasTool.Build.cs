// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class IasTool : ModuleRules
{
	public IasTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"IoStoreOnDemandUtilities",
				"Projects"
			}
		);

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
