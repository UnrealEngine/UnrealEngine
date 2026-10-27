// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AssetStatusContributor : ModuleRules
{
	public AssetStatusContributor(ReadOnlyTargetRules Target) : base(Target)
	{
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"SlateCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Slate",
			}
		);
	}
}
