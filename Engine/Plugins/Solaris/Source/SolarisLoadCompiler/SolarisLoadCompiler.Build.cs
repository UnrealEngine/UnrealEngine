// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO; // for Path

public class SolarisLoadCompiler : ModuleRules
{
	public SolarisLoadCompiler(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"SolarisBridge",
				"Solaris",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AutoRTFM",
				"Projects",
				"VerseNative",
				"AssetRegistry",
				"VerseCompiler",
				"uLangCore",
				"VerseVMCodeGen",
				"VersePredicts",
				"ProtoLem"
			}
		);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"TargetPlatform",
				}
			);
		}

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
