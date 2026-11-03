// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 lane harness (WEB-20), from the large-game web port E4 (8f46d70, cc21424): see WasmRuntimeTest.Target.cs.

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
