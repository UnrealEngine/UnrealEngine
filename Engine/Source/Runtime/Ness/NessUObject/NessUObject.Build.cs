// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64")]
public class NessUObject : ModuleRules
{
	public NessUObject(ReadOnlyTargetRules Target) : base(Target)
	{
		bValidateInternalApi = false; // for UE_INTERNAL FLinkerLoad::ResolveResource access

		bForceIncludeTestsFolder = true;

		CppStandard = CppStandardVersion.Cpp20;

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"CorePreciseFP",
				"JsonObjectGraph",	// for UE::JsonObjectGraph::Stringify for debugging
				"NessCore"
		});
	}
}
