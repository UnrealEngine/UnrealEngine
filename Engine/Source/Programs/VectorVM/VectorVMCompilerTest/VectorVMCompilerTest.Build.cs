// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

public class VectorVMCompilerTest : ModuleRules
{
	public VectorVMCompilerTest(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"MainLoop",
			"Projects",
			"ApplicationCore",   // Explicit dep so its Public headers are on the include path
			"RenderCore",
			"ShaderCompilerCommon",
			"ShaderPreprocessor",
			"ShaderFormatVectorVM",
			"VectorVM",
		});

		// VectorVMTestCompile.h lives in the Internal folder of ShaderFormatVectorVM,
		// which is not exposed through the normal public include path.
		PrivateIncludePaths.Add(
			Path.Combine(EngineDirectory, "Source", "Developer", "ShaderFormatVectorVM", "Internal"));

		// -exec reads the optimizer context's data set remap tables, which are only declared in VectorVM's private headers.
		PrivateIncludePaths.Add(
			Path.Combine(EngineDirectory, "Source", "Runtime", "VectorVM", "Private"));
	}
}
