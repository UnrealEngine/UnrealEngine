// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Core;

namespace UnrealBuildTool.Rules
{
	public class RigLogicLibTest : ModuleRules
	{
		public RigLogicLibTest(ReadOnlyTargetRules Target) : base(Target)
		{
			bUseUnity = false; // A windows include is preprocessing some method names causing compile failures.
			bDisableStaticAnalysis = true;

			PrivateDefinitions.Add("RL_BUILD_WITH_XYZ_ROTATION_ORDER=1");
			PrivateDefinitions.Add("TRIMD_ENABLE_RUNTIME_FEATURE_DETECTION");

			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				PrivateDefinitions.Add("RL_BUILD_WITH_HALF_FLOATS");
				PrivateDefinitions.Add("TRIO_CUSTOM_WINDOWS_H=" + RigLogicLib.WindowsHeader);
				PrivateDefinitions.Add("TRIO_WINDOWS_FILE_MAPPING_AVAILABLE");
				if (Target.Architecture == UnrealArch.X64)
				{
					PrivateDefinitions.Add("RL_BUILD_WITH_SSE=1");
					if (Target.WindowsPlatform.Compiler.IsMSVC())
					{
						PrivateDefinitions.Add("RL_BUILD_WITH_AVX=1");
					}
				}
				else if (Target.Architecture == UnrealArch.Arm64 || Target.Architecture == UnrealArch.Arm64ec)
				{
					PrivateDefinitions.Add("RL_BUILD_WITH_NEON");
				}
				PublicDefinitions.Add("GTEST_OS_WINDOWS=1");
			}

			if (Target.Platform == UnrealTargetPlatform.Linux || Target.Platform == UnrealTargetPlatform.LinuxArm64)
			{
				PrivateDefinitions.Add("TRIO_MREMAP_AVAILABLE");
			}

			if (Target.Platform == UnrealTargetPlatform.Linux ||
					Target.Platform == UnrealTargetPlatform.LinuxArm64 ||
					Target.Platform == UnrealTargetPlatform.Mac)
			{
				PrivateDefinitions.Add("RL_BUILD_WITH_HALF_FLOATS");
				PrivateDefinitions.Add("TRIO_MMAP_AVAILABLE");
				PrivateDefinitions.Add("TRIO_FSTAT_AVAILABLE");
				PrivateDefinitions.Add("RL_BUILD_WITH_FAST");
			}

			PrivateDefinitions.Add("RL_AUTODETECT_SSE");
			PrivateDefinitions.Add("RL_AUTODETECT_AVX");
			PrivateDefinitions.Add("RL_AUTODETECT_AVX2");
			PrivateDefinitions.Add("RL_AUTODETECT_AVX512F");
			PrivateDefinitions.Add("RL_AUTODETECT_FMA");
			PrivateDefinitions.Add("RL_AUTODETECT_HALF_FLOATS");

			string RigLogicLibPath = Path.GetFullPath(Path.Combine(ModuleDirectory, "../RigLogicLib"));

			if (Target.LinkType == TargetLinkType.Monolithic || Target.bMergeModules)
			{
				PublicDependencyModuleNames.Add("RigLogicLib");
				// Only tests (this module) should have access to Lib module's Private directory, so that's why Private was not made Internal.
				CppCompileWarningSettings.ModuleIncludePrivateWarningLevel = WarningLevel.Off;
				PrivateIncludePaths.Add(Path.Combine(RigLogicLibPath, "Private"));
			}
			else
			{
				PrivateDefinitions.Add("RIGLOGIC_MODULE_DISCARD");
				ConditionalAddModuleDirectory(new DirectoryReference(RigLogicLibPath));
				// Not a dependent of RigLogicLib here, so what that module publishes is stated for these sources too.
				if (Target.Platform == UnrealTargetPlatform.Win64)
				{
					PrivateDefinitions.Add("TRIMD_CUSTOM_WINDOWS_H=" + RigLogicLib.WindowsHeader);
				}

				// RigLogicLib has AutoRTFM enabled (implicitly), and shares RigLogicLibPath.
				// Source shared between modules needs to match AutoRTFM modes.
				AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
			}

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"GoogleTest"
				}
			);
		}
	}
}
