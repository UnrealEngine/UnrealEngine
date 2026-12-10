// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class VectorVMCompilerTestTarget : TargetRules
{
	public VectorVMCompilerTestTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "VectorVMCompilerTest";

		// No engine/game needed - just the shader compiler stack.
		bBuildDeveloperTools = false;
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = false;
		bCompileAgainstApplicationCore = true;  // Required: RenderCore -> RHI -> ApplicationCore
		bCompileICU = false;
		bBuildWithEditorOnlyData = true;   // Required: WITH_EDITORONLY_DATA=1 so RequiresCookedData()==false, which allows AddShaderSourceDirectoryMapping to register paths.

		bIsBuildingConsoleApplication = true;
	}
}
