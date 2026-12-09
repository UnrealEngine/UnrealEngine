// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[FileSetWatch("ShaderCacheCode", "Public/WebShaderCode.h")]
public class WebRHI : ModuleRules
{
	public WebRHI(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"RHI",
				"RHICore",
				"RenderCore",
			});

		AddEngineThirdPartyPrivateStaticDependencies(Target, "WebGPU");
	}
}
