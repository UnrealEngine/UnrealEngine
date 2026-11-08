// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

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
