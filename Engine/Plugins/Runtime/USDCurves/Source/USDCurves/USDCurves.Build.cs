// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class USDCurves : ModuleRules
	{
		public USDCurves(ReadOnlyTargetRules Target) : base(Target)
		{
			bUseRTTI = true;

			// The C++ tests build on Windows only: with RTTI on, clang needs typeinfo for FAutomationTestBase, which Core, built without
			// RTTI, never emits
			PrivateDefinitions.Add("WITH_USDCURVES_TESTS=" + (Target.Platform == UnrealTargetPlatform.Win64 ? "1" : "0"));

			if (Target.Platform == UnrealTargetPlatform.Linux)
			{
				// The USD Python bindings resolve their CPython symbols at load time, from the interpreter the Python plugin loads
				bIgnoreUnresolvedSymbols = true;
			}

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"UnrealUSDWrapper",
				}
			);

			UnrealUSDWrapper.CheckAndSetupUsdSdk(Target, this);
		}
	}
}
