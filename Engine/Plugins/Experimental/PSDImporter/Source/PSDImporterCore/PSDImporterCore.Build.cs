// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PSDImporterCore : ModuleRules
{
	public PSDImporterCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"ImageCore",
				"ImageWrapper",
			}
		);

		AddEngineThirdPartyPrivateStaticDependencies(Target, "PsdSDK");
	}
}
