// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DerivedDataBuildWorker : ModuleRules
{
	public DerivedDataBuildWorker(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		PublicIncludePathModuleNames.Add("Launch");
		PublicIncludePathModuleNames.Add("DerivedDataCache");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
				"Core",
				"DerivedDataCache",
				"Projects",
		});

		if (Target.bCompileAgainstApplicationCore)
		{
			PrivateDependencyModuleNames.Add("ApplicationCore");
		}

		// This needs to match the version defined in TargetReceiptBuildWorker.cpp
		AdditionalPropertiesForReceipt.Add("DerivedDataBuildWorkerReceiptVersion", "dab5352e-a5a7-4793-a7a3-1d4acad6aff2");
	}
}
