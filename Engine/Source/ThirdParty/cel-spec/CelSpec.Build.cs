// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class CelSpec : ModuleRules
{
	protected readonly string Version = "0.25.2";

	public CelSpec(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.Add("Core");
		PublicDependencyModuleNames.Add("Protobuf");

		string VersionPath = Path.Combine(ModuleDirectory, Version);
		PublicSystemIncludePaths.Add(Path.Combine(VersionPath, "include"));
	}
}
