// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MassTests : TestModuleRules
{
	static MassTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "MassEntity",
				TestShortName = "Mass Entity",
				ModularLinkingPlatforms = { UnrealTargetPlatform.Win64 }
			};
		}
	}

	public MassTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		bAllowUETypesInNamespaces = true;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				"MassCore",
				"MassEntity",
			}
		);

		// Access to Internal headers (MassArchetypeData.h etc.) for low-level testing
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "../../Runtime/Mass/MassCore/Internal"));

		// Sanitizer/RaceDetector.h includes Internal headers of Instrumentation and Core when the target is built with -EnableInstrumentation
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "../../Runtime/Instrumentation/Internal"));
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "../../Runtime/Core/Internal"));

	}
}
