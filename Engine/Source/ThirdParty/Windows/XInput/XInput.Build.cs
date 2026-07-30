// Copyright Epic Games, Inc. All Rights Reserved.
using EpicGames.Core;
using System;
using System.IO;
using UnrealBuildTool;

public class XInput : ModuleRules
{

	public XInput(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows))
		{
			// Stock import library from Windows SDK 28000, the first SDK that no longer exports DllMain
			// (ld-lld.exe links things wrong when that symbol is exported). Bundled so the fix does not depend
			// on the installed SDK; use the system library instead once the minimum build SDK is >= 28000.
			PublicAdditionalLibraries.Add(Path.Combine(ModuleDirectory, "Lib", Target.Architecture.WindowsLibDir, "XInput.lib"));
			PublicDelayLoadDLLs.Add("XInput1_4.dll");
		}
	}
}
