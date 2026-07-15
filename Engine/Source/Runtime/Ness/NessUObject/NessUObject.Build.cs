// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64")]
public class NessUObject : ModuleRules
{
	public NessUObject(ReadOnlyTargetRules Target) : base(Target)
	{
		bDisableStaticAnalysis = true;
		bValidateInternalApi = false; // for UE_INTERNAL FLinkerLoad::ResolveResource access

		CppStandard = CppStandardVersion.Cpp20;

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
