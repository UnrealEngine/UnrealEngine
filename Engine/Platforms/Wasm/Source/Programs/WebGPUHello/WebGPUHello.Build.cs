// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WebGPUHello : ModuleRules
{
	public WebGPUHello(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "ApplicationCore", "Projects", "RHI", "RenderCore", "WebGPURHI" });
	}
}
