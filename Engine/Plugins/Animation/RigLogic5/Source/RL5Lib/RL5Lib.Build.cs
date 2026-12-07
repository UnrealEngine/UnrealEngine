// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;

namespace UnrealBuildTool.Rules
{
	// RigLogic 5 compiled from source at the revision Source/vendor-libraries.sh pins, over RigLogicLib's TRiMD.
	public class RL5Lib : ModuleRules
	{
		// False in the rules of a platform whose instruction sets are fixed: they name those sets, the only ones
		// built and each taken as present, with run-time detection off. RigLogicLib's rules switch RigLogic 4's
		// off on the same platforms, and one binary holds one trimd::getCPUFeatures.
		protected virtual bool bDetectInstructionSets => true;

		public RL5Lib(ReadOnlyTargetRules Target) : base(Target)
		{
			Type = ModuleType.CPlusPlus;
			IWYUSupport = IWYUSupport.None;
			PCHUsage = PCHUsageMode.NoPCHs;
			// A kernel TU opens its floating point model and instruction set regions ahead of every include,
			// which a unity source that parsed the headers earlier would defeat.
			bUseUnity = false;
			bDisableStaticAnalysis = true;
			// The kernels pin their own model; the code around them compiles as the standalone library's does,
			// whose outputs the plugin's are held to bit for bit.
			FPSemantics = FPSemanticsMode.Precise;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"RigLogicLib",
					"DNA3Lib"
				}
			);
			// The compiled units' sources include DNA3's extension-author tier and N2IO's internal headers.
			string DNA3LibPath = Path.GetFullPath(Path.Combine(ModuleDirectory, "../DNA3Lib"));
			CppCompileWarningSettings.ModuleIncludePrivateWarningLevel = WarningLevel.Off;
			PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "src"));
			PrivateIncludePaths.Add(Path.Combine(DNA3LibPath, "Private", "extension"));
			PrivateIncludePaths.Add(Path.Combine(DNA3LibPath, "Private", "n2io_internal"));
			PrivateDefinitions.Add("DNA3_EXTENSION_AUTHOR=1");

			if (Target.LinkType != TargetLinkType.Monolithic)
			{
				PrivateDefinitions.Add("RL5_BUILD_SHARED");
				PublicDefinitions.Add("RL5_SHARED");
			}

			if (bDetectInstructionSets)
			{
				// Every instruction set the compiler can compile is built and the machine's widest is chosen at
				// run time: a kernel TU's target region elevates it under clang, and cl emits a set's intrinsics
				// without its /arch, the code around them staying at the module's baseline encoding.
				PrivateDefinitions.Add("RL5_AUTODETECT_SSE");
				PrivateDefinitions.Add("RL5_AUTODETECT_AVX");
				PrivateDefinitions.Add("RL5_AUTODETECT_AVX2");
				PrivateDefinitions.Add("RL5_AUTODETECT_AVX512");
				PrivateDefinitions.Add("RL5_AUTODETECT_FMA");
				PrivateDefinitions.Add("RL5_AUTODETECT_NEON");
			}
			else
			{
				PrivateDefinitions.Add("RL5_DISABLE_RUNTIME_FEATURE_DETECTION");
			}

			// Half-float storage is built on the desktop platforms, whose editor tests evaluate both storages, and
			// on the mobile ones, where the plugin's shared rig asks for it (the console rules name it themselves).
			// Built, it makes every x86 set require F16C of the machine, so WinGDK, which asks float storage and
			// has no editor, stays without.
			if (Target.Platform == UnrealTargetPlatform.Win64 ||
					Target.Platform == UnrealTargetPlatform.Linux ||
					Target.Platform == UnrealTargetPlatform.LinuxArm64 ||
					Target.Platform == UnrealTargetPlatform.Mac ||
					Target.Platform == UnrealTargetPlatform.Android ||
					Target.IsInPlatformGroup(UnrealPlatformGroup.IOS))
			{
				PrivateDefinitions.Add("RL5_BUILD_WITH_HALF_FLOATS");
			}

			// The library's compiled-in software prefetches, as its CMake's default states them: on where it builds for
			// an Arm processor, off elsewhere. Every architecture of a target compiles under one set of definitions, so
			// a target that holds another beside Arm64 (a universal Mac, an arm64+x64 Android) builds without.
			if (Target.Architectures.Architectures.TrueForAll(Arch => Arch == UnrealArch.Arm64))
			{
				PrivateDefinitions.Add("RL5_BUILD_WITH_PREFETCH");
			}

			// The Precise and the Fast kernels both, each pinned by its own scoped pragmas, which every compiler
			// the engine builds with has. Without it one kernel set compiles as the module's flags set and
			// neither model is the library's.
			PrivateDefinitions.Add("RL5_BUILD_WITH_FP_REGIONS");
			PrivateDefinitions.Add("RL5_BUILD_WITH_XYZ_ROTATION_ORDER");
			PrivateDefinitions.Add("RL5_BUILD_WITH_XZY_ROTATION_ORDER");
			PrivateDefinitions.Add("RL5_BUILD_WITH_YXZ_ROTATION_ORDER");
			PrivateDefinitions.Add("RL5_BUILD_WITH_YZX_ROTATION_ORDER");
			PrivateDefinitions.Add("RL5_BUILD_WITH_ZXY_ROTATION_ORDER");
			PrivateDefinitions.Add("RL5_BUILD_WITH_ZYX_ROTATION_ORDER");
		}
	}
}
