// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class OnlineServicesNullTests : TestModuleRules
{
	static OnlineServicesNullTests()
	{
		TestMetadata = new Metadata();
		TestMetadata.TestName = "OnlineServicesNullTests";
		TestMetadata.TestShortName = "OnlineServicesNull";
		TestMetadata.ReportType = "testdata";
		TestMetadata.StagesWithProjectFile = true;

		// Ensure LowLevelTestsRunner adds Engine/CoreUObject/ApplicationCore to its PrivateDependencyModuleNames.
		// LowLevelTestsRunner checks these TestTargetRules static flags when configuring its module.
		TestTargetRules.bTestsRequireEngine = true;
		TestTargetRules.bTestsRequireCoreUObject = true;
		TestTargetRules.bTestsRequireApplicationCore = true;
	}

	public OnlineServicesNullTests(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = false;
		CppStandard = CppStandardVersion.EngineDefault;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"Core",
				"CoreUObject",
				"Engine",
				"OnlineSubsystem",
				"OnlineServicesInterface",
				"OnlineServicesNull",
				"OnlineTestsCore",
				"Json",
				"JsonUtilities"
			});

		PublicDefinitions.Add("ONLINETESTS_REQUIREAPPLICATIONTICK=0");
		PublicDefinitions.Add("ONLINETESTS_REQUIREPLATFORMINIT=0");
	}
}