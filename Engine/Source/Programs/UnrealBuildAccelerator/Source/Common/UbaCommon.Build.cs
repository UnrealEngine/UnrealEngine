// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class UbaCommon : ModuleRules
{
	public UbaCommon(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivatePCHHeaderFile = "../Core/Public/UbaCorePch.h";

		bRequiresPlatformSDK = true;

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
		StaticAnalyzerDisabledCheckers.Clear();

		PublicDependencyModuleNames.AddRange(new string[] {
			"UbaCore",
		});

		// External modules
		PrivateDependencyModuleNames.AddRange(new string[] {
			"UbaMimalloc",
		});

		PublicDependencyModuleNames.AddRange(new string[] {
			"OodleDataCompression",
		});

		bool bUseRadCObj = Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture == UnrealArch.X64;
		PublicDefinitions.Add($"UBA_USE_RADCOBJ={(bUseRadCObj ? 1 : 0)}");
		string RadDirectory = Path.Combine(EngineDirectory, "Extras", "rad");
		PublicSystemIncludePaths.Add(Path.Combine(RadDirectory, "Include"));
		if (bUseRadCObj)
		{
			string RadCObjLibrary = Path.Combine(RadDirectory, "Binaries", "Win64", "radcobj.lib");
			PublicAdditionalLibraries.Add(RadCObjLibrary);
			ExternalDependencies.Add(RadCObjLibrary);
		}

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PrivateDependencyModuleNames.AddRange(new string[] {
				"Detours",
			});

			// Only GetProcessHoldingFile uses it, when opening a file fails. A static import pulls ole32/user32/gdi32 into
			// every tool at startup, including UbaObjTool which runs detoured once per .lib
			PublicDelayLoadDLLs.Add("rstrtmgr.dll");
		}
		else if (Target.Platform.IsInGroup(UnrealPlatformGroup.Linux))
		{
			PublicSystemLibraries.Add("dl");
		}

		if (Target.Platform != UnrealTargetPlatform.Win64)
		{
			PrivateDependencyModuleNames.AddRange(new string[] {
				"OpenSSL",
			});
		}

		PrivateDefinitions.AddRange(new string[] {
			"_CONSOLE",
		});
	}
}
