// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;

public class RHI_Wasm : RHI
{
	public RHI_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		//PublicDefinitions.Add("USE_STATIC_SHADER_PLATFORM_ENUMS=1");
		//PublicDefinitions.Add("USE_STATIC_FEATURE_LEVEL_ENUMS=1");
		//PublicDefinitions.Add("USE_STATIC_SHADER_PLATFORM_INFO=1");

		if (Target.bCompileAgainstEngine)
		{
			// Dedicated servers should skip loading everything but NullDrv
			if (Target.Type != TargetRules.TargetType.Server)   
			{
				DynamicallyLoadedModuleNames.Add("WebGPURHI");
			}
		}
	}
}
