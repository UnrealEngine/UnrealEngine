// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WasmSmoke : ModuleRules
{
	public WasmSmoke(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Projects" });
	}
}
