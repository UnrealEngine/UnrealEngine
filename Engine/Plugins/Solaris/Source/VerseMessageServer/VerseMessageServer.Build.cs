// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO; // for Path

public class VerseMessageServer : ModuleRules
{
	public VerseMessageServer(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"uLangCore",
				"Engine" // For Tickable
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Sockets"
			}
		);

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
