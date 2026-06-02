// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules;

public class ShaderRuntime : ModuleRules
{
	public ShaderRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddRange(
		[
			"Shaders",
			"TargetPlatform"
		]);

		PrivateDependencyModuleNames.AddRange(
		[
			"Core",
			"RHI"
		]);

		AddEngineThirdPartyPrivateStaticDependencies(Target, "GPUReshapeUE");
	}
}
