// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ASDCore : ModuleRules
{
	public ASDCore(ReadOnlyTargetRules Target) : base(Target)
	{
		// Shared module for D3D12 Advanced Shader Delivery (ASD) code used by both the ASDTool
		// standalone program and the editor/runtime. Keep dependencies to a minimum and avoid any
		// Engine-only dependency so ASDTool (a UE Program target with bCompileAgainstEngine=false)
		// can link this module cleanly.

		PublicDependencyModuleNames.AddRange(new string[] {
			"Core",
		});

		PrivateDependencyModuleNames.AddRange(new string[] {
			"Json",
		});
	}
}
