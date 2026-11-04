// Copyright Epic Games, Inc. All Rights Reserved.
// See WasmRuntimeTest.Target.cs.

using UnrealBuildTool;

public class WasmRuntimeTest : ModuleRules
{
	public WasmRuntimeTest(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicIncludePathModuleNames.Add("Launch");
		PrivateDependencyModuleNames.AddRange(new string[] {
			"Core", "CoreUObject", "Projects", "ApplicationCore", "InputCore", "SlateCore", "Slate", "Sockets", "HTTP", "Icmp",
			"OodleDataCompression", "ImageWrapper", "FreeType2", "zlib", "UElibPNG" });
	}
}
