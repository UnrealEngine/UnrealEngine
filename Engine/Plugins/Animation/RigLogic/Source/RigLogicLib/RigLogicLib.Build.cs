// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class RigLogicLib : ModuleRules
	{
		// The engine's wrapper of the Windows headers, which TRiMD and TRiO include in place of <windows.h>.
		public const string WindowsHeader = "\"Windows/WindowsHWrapper.h\"";

		public RigLogicLib(ReadOnlyTargetRules Target) : base(Target)
		{
			IWYUSupport = IWYUSupport.None;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
						"Core",
						"CoreUObject",
						"Engine",
						"ControlRig"
				}
			);

			if (Target.Type == TargetType.Editor)
			{
				PublicDependencyModuleNames.Add("UnrealEd");
				PublicDependencyModuleNames.Add("EditorFramework");
			}

			Type = ModuleType.CPlusPlus;

			// A kernel source opens its floating point region ahead of the headers that hold the kernel templates;
			// a unity file that parsed them for an earlier source would compile that kernel outside its region.
			bUseUnity = false;

			PublicDefinitions.Add("RL_BUILD_WITH_XYZ_ROTATION_ORDER");

			if (Target.LinkType != TargetLinkType.Monolithic)
			{
				PrivateDefinitions.Add("RL_BUILD_SHARED");
				PublicDefinitions.Add("RL_SHARED");
			}

			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				PrivateDefinitions.Add("RL_BUILD_WITH_HALF_FLOATS");
				// Public: every module that reaches trimd through this one compiles its headers.
				PublicDefinitions.Add("TRIMD_CUSTOM_WINDOWS_H=" + WindowsHeader);
				PrivateDefinitions.Add("TRIO_CUSTOM_WINDOWS_H=" + WindowsHeader);
				PrivateDefinitions.Add("TRIO_WINDOWS_FILE_MAPPING_AVAILABLE");
				if (Target.Architectures.Contains(UnrealArch.Arm64) || Target.Architectures.Contains(UnrealArch.Arm64ec))
				{
					PrivateDefinitions.Add("RL_BUILD_WITH_NEON");
				}
				else if (Target.WindowsPlatform.Compiler.IsMSVC())
				{
					// cl emits AVX intrinsics without /arch:AVX and the backend is chosen by the machine at run time;
					// clang needs the set enabled for the translation unit, which this module does not do.
					PrivateDefinitions.Add("RL_BUILD_WITH_AVX");
				}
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

			StaticAnalyzerDisabledCheckers.Add("core.StackAddressEscape");
		}
	}
}
