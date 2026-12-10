// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop))
		{
			PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Public", "Desktop"));
			PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "Desktop"));
			PublicDefinitions.Add("WITH_SHADER_RUNTIME_D3D=1");

			AddEngineThirdPartyPrivateStaticDependencies(Target, "GPUReshapeUE");
		}
		else
		{
			PublicDefinitions.Add("WITH_SHADER_RUNTIME_D3D=0");
		}
	}
}
