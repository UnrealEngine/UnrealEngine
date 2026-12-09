// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
[FileSetWatch("ShaderCacheCode", "**/*.h", "**/*.cpp")]
public class WebGPUShaderFormat : ModuleRules
{
	public WebGPUShaderFormat(ReadOnlyTargetRules Target) : base(Target)
	{
		if (!Target.bBuildWithEditorOnlyData)
		{
			throw new BuildException($"Unable to instantiate {Name} module for non-editor-only-data targets.");
		}

		BinariesSubFolder = "Wasm";
		SDKVersionRelevantPlatforms.Add(UnrealTargetPlatform.Wasm);

		PrivateIncludePathModuleNames.Add("TargetPlatform");
		// WebShaderCode.h only
		PrivateIncludePathModuleNames.Add("WebRHI");

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"RenderCore",
				"ShaderBuild",
				"ShaderCompilerCommon",
				"ShaderPreprocessor",
				"RHI",
			});

		AddEngineThirdPartyPrivateStaticDependencies(Target, "ShaderConductorBinaries", "SPIRVReflect");

		string TintRoot = Path.Combine(EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty", "Tint", "chromium-8059");
		string TintLibrary = null;
		if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture == UnrealArch.X64)
		{
			TintLibrary = Path.Combine(TintRoot, "lib", "Win64", "x64", "Release", "ue_tint.lib");
			PrivateDefinitions.Add("UETINT_STATIC=1");
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			TintLibrary = Path.Combine(TintRoot, "lib", "Mac", "arm64", "Release", "libue_tint.a");
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			TintLibrary = Path.Combine(TintRoot, "lib", "Linux", "x86_64", "Release", "libue_tint.a");
		}

		PrivateIncludePaths.Add(Path.Combine(TintRoot, "include"));
		PrivateDefinitions.Add("WITH_UE_TINT=" + (TintLibrary != null ? "1" : "0"));
		if (TintLibrary != null)
		{
			PublicAdditionalLibraries.Add(TintLibrary);
		}
		else
		{
			PrecompileForTargets = PrecompileTargetsType.None;
		}
	}
}
