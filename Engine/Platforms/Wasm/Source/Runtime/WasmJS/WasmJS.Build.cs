// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class WasmJS : ModuleRules
{
	// Does not depend on any Unreal modules.
	// UBT doesn't automatically understand .js code and the fact that it needs to be linked in or not.
	public WasmJS(ReadOnlyTargetRules Target) : base(Target)
	{
		string ModuleDir = GetModuleDirectoryForSubClass(GetType()).FullName;
		PublicAdditionalLibraries.Add(Path.Combine(ModuleDir, "Private/WasmJavaScriptFx.js"));
	}

}
