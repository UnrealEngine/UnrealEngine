// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;

namespace UnrealBuildTool.Rules
{
	public class LowLevelTestsRunner : ModuleRules
	{
		public LowLevelTestsRunner(ReadOnlyTargetRules Target) : base(Target)
		{
			bRequiresPlatformSDK = true;
			
			PCHUsage = PCHUsageMode.NoPCHs;
			PrecompileForTargets = PrecompileTargetsType.None;
			bUseUnity = false;
			bRequiresImplementModule = false;

			// Target derived from TestTargetRules containing Low Level Tests, i.e. an explicit tests target
			PrivateDefinitions.Add($"EXPLICIT_TESTS_TARGET={(Target.ExplicitTestsTarget ? 1 : 0)}");
			// Target wrapped under a TestTargetRules instance, containing Low Level Tests, i.e. an implicit tests target
			PrivateDefinitions.Add($"IMPLICIT_TESTS_TARGET={(Target.ImplicitTestsTarget ? 1 : 0)}");
			// Links in the profiling runtime used by LowLevelTestsRunner's coverage listeners.
			PrivateDefinitions.Add($"UE_WITH_CODE_COVERAGE={(Target.bCodeCoverage ? 1 : 0)}");
			// Per-test coverage attribution only works in method-only builds (see EventListener.cpp) - full-coverage
			// lcov function names are demangled and can't hash-join back to NameRefs.
			PrivateDefinitions.Add($"UE_WITH_CODE_COVERAGE_METHOD_ONLY={(Target.bCodeCoverage && Target.bCodeCoverageMethodOnly ? 1 : 0)}");

#if WITH_CATCH2
			string Catch2Version = Catch2.Catch2Version;
#else
			string Catch2Version = "v3.11.0";
#endif

			PublicIncludePaths.AddRange(
				new string[]
				{
					Path.Combine(Target.UEThirdPartySourceDirectory, "Catch2", Catch2Version, "src")
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Catch2",
					"Core"
				}
			);

			if (Target.bCompileAgainstEditor)
			{
				PrivateDependencyModuleNames.Add("DerivedDataCache");
			}
			// A test program can compile editor code without Engine, and then it has no editor to start.
			if (Target.bCompileAgainstEditor && Target.bCompileAgainstEngine)
			{
				PrivateDependencyModuleNames.Add("UnrealEd");
				PrivateDependencyModuleNames.Add("Slate");
				PrivateDependencyModuleNames.Add("SlateCore");
				PrivateDependencyModuleNames.Add("SlateNullRenderer");
			}
			if (Target.bCompileAgainstEngine)
			{
				PrivateDependencyModuleNames.Add("Engine");
				PrivateDependencyModuleNames.Add("RenderCore");
				PrivateDependencyModuleNames.Add("RHI");
				PrivateDependencyModuleNames.Add("SlateNullRenderer");
			}
			if (Target.bCompileAgainstApplicationCore)
			{
				PrivateDependencyModuleNames.Add("ApplicationCore");
			}
			if (Target.bCompileAgainstCoreUObject)
			{
				PrivateDependencyModuleNames.Add("CoreUObject");
			}

			if (Target.Platform == UnrealTargetPlatform.Android)
			{
				string ModulePath = Utils.MakePathRelativeTo(ModuleDirectory, Target.RelativeEnginePath);
				AdditionalPropertiesForReceipt.Add("AndroidPlugin", Path.Combine(ModulePath, "LowLevelTestsAndroid_UPL.xml"));
			}
		}
	}
}
