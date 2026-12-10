// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.InteropServices;
using EpicGames.Core;
using EpicGames.SourceGenerators.Annotations;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	public partial struct UnrealArch
	{
		private static readonly IReadOnlyDictionary<UnrealArch, string> s_linuxToolchainArchitectures = new Dictionary<UnrealArch, string>()
		{
			{ UnrealArch.Arm64,         "aarch64-unknown-linux-gnueabi" },
			{ UnrealArch.X64,           "x86_64-unknown-linux-gnu" },
		};

		/// <summary>
		/// Returns the low-architecture specific string for the generic architectures
		/// </summary>
		public string LinuxName
		{
			get
			{
				if (s_linuxToolchainArchitectures.ContainsKey(this))
				{
					return s_linuxToolchainArchitectures[this];
				}

				throw new BuildException($"Unknown architecture {ToString()} passed to UnrealArch.LinuxName");
			}
		}
	}
	
	/// <summary>
	/// Available runtime ray tracing modes on Linux platform
	/// </summary>
	public enum LinuxRayTracingRuntimeMode
	{
		/// <summary>
		/// Raytracing is disabled
		/// </summary>
		Disabled,

		/// <summary>
		/// Only inline raytracing is enabled
		/// </summary>
		Inline,

		/// <summary>
		/// Inline raytracing plus simplified material CHS
		/// </summary>
		SimplifiedMaterial,

		/// <summary>
		/// Full raytracing with RTPSOs and hit shaders are available
		/// </summary>
		Full,
	}

#pragma warning disable IDE1006, SA1305 // Rules classes are used by Build.cs and Target.cs files, so their names can't change
	/// <summary>
	/// Linux-specific target settings
	/// </summary>
	[ReadOnlyWrapper]
	public partial class LinuxTargetRules
	{
		/// <summary>
		/// Constructor
		/// </summary>
		public LinuxTargetRules()
		{
			XmlConfig.ApplyTo(this);
		}

		/// <summary>
		/// Enables address sanitizer (ASan)
		/// </summary>
		[CommandLine("-EnableASan")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bEnableAddressSanitizer")]
		public bool bEnableAddressSanitizer { get; set; } = false;

		/// <summary>
		/// Enables LibFuzzer
		/// </summary>
		[CommandLine("-EnableLibFuzzer")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bEnableLibFuzzer")]
		public bool bEnableLibFuzzer { get; set; } = false;

		/// <summary>
		/// Enables thread sanitizer (TSan)
		/// </summary>
		[CommandLine("-EnableTSan")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bEnableThreadSanitizer")]
		public bool bEnableThreadSanitizer { get; set; } = false;

		/// <summary>
		/// Enables undefined behavior sanitizer (UBSan)
		/// </summary>
		[CommandLine("-EnableUBSan")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bEnableUndefinedBehaviorSanitizer")]
		public bool bEnableUndefinedBehaviorSanitizer { get; set; } = false;

		/// <summary>
		/// Enables memory sanitizer (MSan)
		/// </summary>
		[CommandLine("-EnableMSan")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bEnableMemorySanitizer")]
		public bool bEnableMemorySanitizer { get; set; } = false;

		/// <summary>
		/// Enables AutoRTFM sanitizer (AutoRTFMSan)
		/// </summary>
		[CommandLine("-EnableAutoRTFMSan")]
		[CommandLine("-EnableRTFMSan")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bEnableAutoRTFMSanitizer")]
		public bool bEnableAutoRTFMSanitizer { get; set; } = false;

		/// <summary>
		/// Whether or not to preserve the portable symbol file produced by dump_syms
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/LinuxPlatform.LinuxTargetSettings")]
		public bool bPreservePSYM { get; set; } = false;

		/// <summary>
		/// Whether to generate 64-bit DWARF. 32-bit DWARF offsets limit each linked debug section to 4 GiB, which a large binary can exceed.
		/// On by default so that targets which need it (monolithic servers, the modular editor) still match the default targets and can share a build environment.
		/// Turning it off in a shared build environment changes engine build products, so it still requires a unique build environment.
		/// </summary>
		[RequiresUniqueBuildEnvironment]
		public bool bUseDwarf64 { get; set; } = true;

		/// <summary>
		/// Turns on tuning of debug info for LLDB
		/// </summary>
		[CommandLine("-EnableLLDB")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bTuneDebugInfoForLLDB")]
		public bool bTuneDebugInfoForLLDB { get; set; } = false;

		/// <summary>
		/// Whether to globally disable calling dump_syms
		/// </summary>
		[CommandLine("-NoDumpSyms")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bDisableDumpSyms")]
		public bool bDisableDumpSyms { get; set; } = false;

		/// <summary>
		/// Whether to globally skip symbol stripping
		/// </summary>
		[CommandLine("-NoStripSymbols")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bDisableStripSymbols")]
		public bool bDisableStripSymbols { get; set; } = false;

		/// <summary>
		/// If specified along with -PGOProfile, use sample-based PGO instead of instrumented.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-LinuxSampleBasedPGO")]
		public bool bLinuxSampleBasedPGO { get; set; } = false;

		/// <summary>
		/// Enables runtime ray tracing support.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/LinuxTargetPlatform.LinuxTargetSettings", "RayTracingMode")]
		public LinuxRayTracingRuntimeMode RayTracingMode { get; set; } = LinuxRayTracingRuntimeMode.Disabled;

		/// <summary>
		/// Enables the sanitizers requested on the command line (e.g. -EnableASan). Command line arguments are applied before the
		/// target rules constructor runs, so call this afterwards to let them take precedence over the target rules.
		/// </summary>
		/// <param name="arguments">Command line arguments for the target</param>
		public void EnableSanitizersFromCommandLine(CommandLineArguments arguments)
		{
			LinuxTargetRules commandLineRules = new()
			{
				bEnableAddressSanitizer = false,
				bEnableThreadSanitizer = false,
				bEnableUndefinedBehaviorSanitizer = false,
				bEnableMemorySanitizer = false,
				bEnableAutoRTFMSanitizer = false,
				bEnableLibFuzzer = false,
			};
			arguments.ApplyTo(commandLineRules);

			bEnableAddressSanitizer |= commandLineRules.bEnableAddressSanitizer;
			bEnableThreadSanitizer |= commandLineRules.bEnableThreadSanitizer;
			bEnableUndefinedBehaviorSanitizer |= commandLineRules.bEnableUndefinedBehaviorSanitizer;
			bEnableMemorySanitizer |= commandLineRules.bEnableMemorySanitizer;
			bEnableAutoRTFMSanitizer |= commandLineRules.bEnableAutoRTFMSanitizer;
			bEnableLibFuzzer |= commandLineRules.bEnableLibFuzzer;
		}

		/// <summary>
		/// Returns the suffix appended to the target name when sanitizers or AutoRTFM instrumentation modes are enabled (e.g. "ASan"
		/// gives "MyGame-ASan"), or null if none.
		/// Tools that locate build products by target name (e.g. staging in UAT) must apply the same suffix.
		/// </summary>
		/// <param name="bAutoRTFMCoverage">The target's TargetRules.bAutoRTFMCoverage</param>
		/// <param name="bAutoRTFMEarlyInstrumentation">The target's TargetRules.bAutoRTFMEarlyInstrumentation</param>
		/// <returns>The suffix, or null if neither a sanitizer nor an AutoRTFM instrumentation mode is enabled</returns>
		public string? GetSanitizerTargetNameSuffix(bool bAutoRTFMCoverage, bool bAutoRTFMEarlyInstrumentation)
		{
			string? sanitizerSuffix = null;

			if (bEnableAddressSanitizer)
			{
				sanitizerSuffix = "ASan";
			}
			else if (bEnableThreadSanitizer)
			{
				sanitizerSuffix = "TSan";
			}
			else if (bEnableUndefinedBehaviorSanitizer)
			{
				sanitizerSuffix = "UBSan";
			}
			else if (bEnableMemorySanitizer)
			{
				sanitizerSuffix = "MSan";
			}
			if (bEnableAutoRTFMSanitizer)
			{
				sanitizerSuffix += "AutoRTFMSan";
			}
			if (bEnableLibFuzzer)
			{
				sanitizerSuffix += "LibFuzzer";
			}
			if (bAutoRTFMCoverage)
			{
				sanitizerSuffix += "AutoRTFMCoverage";
			}
			else if (bAutoRTFMEarlyInstrumentation)
			{
				sanitizerSuffix += "AutoRTFMEarly";
			}

			return sanitizerSuffix;
		}
	}
#pragma warning restore IDE1006, SA1305

	// Usable by both Linux and LinuxArm64 (platform passed to constructor)
	class LinuxArchitectureConfig : UnrealArchitectureConfig
	{
		public LinuxArchitectureConfig(UnrealTargetPlatform platform)
			: base(platform == UnrealTargetPlatform.Linux ? UnrealArch.X64 : UnrealArch.Arm64)
		{
		}
	}

	class LinuxPlatform : UEBuildPlatform
	{
		/// <summary>
		/// Linux host architecture (compiler target triplet)
		/// @todo Remove this and get the actual Host architecture?
		/// </summary>
		public static readonly UnrealArch DefaultHostArchitecture = UnrealArch.X64;

		/// <summary>
		/// SDK in use by the platform
		/// </summary>
		protected LinuxPlatformSDK SDK;

		/// <summary>
		/// Constructor
		/// </summary>
		public LinuxPlatform(LinuxPlatformSDK inSDK, ILogger logger)
			: this(UnrealTargetPlatform.Linux, inSDK, logger)
		{
			SDK = inSDK;
		}

		public LinuxPlatform(UnrealTargetPlatform unrealTarget, LinuxPlatformSDK inSDK, ILogger logger)
			: base(unrealTarget, inSDK, new LinuxArchitectureConfig(unrealTarget), logger)
		{
			SDK = inSDK;
		}

		// Linux and LinuxArm64 resolve to the same host toolchains
		static readonly Lazy<IEnumerable<EpicGames.UBA.CrossArchitecturePath>> s_cachedCrossArchitectureToolchains = new(FindCrossArchitectureToolchainPaths);

		// The Linux cross-toolchain may ship a native Linux clang in binlinux next to the host clang in bin
		public override IEnumerable<EpicGames.UBA.CrossArchitecturePath> GetCrossArchitectureToolchainPaths() => [.. base.GetCrossArchitectureToolchainPaths(), .. s_cachedCrossArchitectureToolchains.Value];

		static IEnumerable<EpicGames.UBA.CrossArchitecturePath> FindCrossArchitectureToolchainPaths()
		{
			List<EpicGames.UBA.CrossArchitecturePath> toolchains = [];

			AddEpicClangToolchains(toolchains);

			DirectoryReference? sdksRoot = DirectoryReference.FromString(Environment.GetEnvironmentVariable("UE_SDKS_ROOT"));
			if (sdksRoot == null)
			{
				return toolchains;
			}

			DirectoryReference linuxRoot = DirectoryReference.Combine(sdksRoot, $"Host{BuildHostPlatform.Current.Platform}", "Linux_x64");
			if (!DirectoryReference.Exists(linuxRoot))
			{
				return toolchains;
			}

			List<DirectoryReference> hostArchPaths = [];
			foreach (DirectoryReference versionDir in DirectoryReference.EnumerateDirectories(linuxRoot))
			{
				hostArchPaths.AddRange(DirectoryReference.EnumerateDirectories(versionDir).Where(x => DirectoryReference.Exists(DirectoryReference.Combine(x, "bin"))));
			}

			foreach (DirectoryReference archPath in hostArchPaths)
			{
				DirectoryReference hostBin = DirectoryReference.Combine(archPath, "bin");
				DirectoryReference linuxBin = DirectoryReference.Combine(archPath, "binlinux");
				if (DirectoryReference.Exists(linuxBin))
				{
					// ArchPath names the target triple, not the arch these binaries run on, which is always x64 here
					toolchains.Add(new EpicGames.UBA.CrossArchitecturePath(hostBin, linuxBin, OSPlatform.Linux, Architecture.X64));
					Log.Logger.LogDebug("[UBA] Cross-architecture toolchain: {Path} -> {CrossPath} (Linux X64)", hostBin, linuxBin);
				}
			}

			return toolchains;
		}

		// AutoRTFM compiles Linux targets with the host's in-tree EpicClang, which is laid out per host arch
		private static void AddEpicClangToolchains(List<EpicGames.UBA.CrossArchitecturePath> toolchains)
		{
			bool hostIsX64 = RuntimeInformation.ProcessArchitecture == Architecture.X64;
			string hostArch = hostIsX64 ? "x64" : "arm64";
			string crossArch = hostIsX64 ? "arm64" : "x64";
			Architecture crossArchitecture = hostIsX64 ? Architecture.Arm64 : Architecture.X64;
			OSPlatform hostOs = UBAExecutor.GetHostPlatform();

			DirectoryReference epicClangBaseDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), "EpicClang");
			if (!DirectoryReference.Exists(epicClangBaseDir))
			{
				return;
			}

			void Add(DirectoryReference native, DirectoryReference cross, OSPlatform platform, Architecture arch)
			{
				if (!DirectoryReference.Exists(native) || !DirectoryReference.Exists(cross))
				{
					return;
				}
				toolchains.Add(new EpicGames.UBA.CrossArchitecturePath(native, cross, platform, arch));
				Log.Logger.LogDebug("[UBA] Cross-architecture toolchain: {Path} -> {CrossPath} ({Os} {Arch})", native, cross, platform, arch);
			}

			foreach (DirectoryReference versionDir in DirectoryReference.EnumerateDirectories(epicClangBaseDir))
			{
				DirectoryReference hostBin = DirectoryReference.Combine(versionDir, "bin", hostArch);
				Add(hostBin, DirectoryReference.Combine(versionDir, "bin", crossArch), hostOs, crossArchitecture);
			}
		}

		public override void ResetTarget(TargetRules target)
		{
			ValidateTarget(target);
		}

		public static bool IsLTOEnabled(ReadOnlyTargetRules target)
		{
			// Force LTO on if using PGO, or if specified in the target rules.
			return target.bAllowLTCG || target.bPGOOptimize || target.bPGOProfile;
		}

		public override void ValidateTarget(TargetRules target)
		{
			base.ValidateTarget(target);

			if (!String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("CLANG_STATIC_ANALYZER_MODE")))
			{
				target.StaticAnalyzer = StaticAnalyzer.Default;
				target.StaticAnalyzerOutputType = (Environment.GetEnvironmentVariable("CLANG_ANALYZER_OUTPUT")?.Contains("html", StringComparison.OrdinalIgnoreCase) == true) ? StaticAnalyzerOutputType.Html : StaticAnalyzerOutputType.Text;
				target.StaticAnalyzerMode = String.Equals(Environment.GetEnvironmentVariable("CLANG_STATIC_ANALYZER_MODE"), "shallow", StringComparison.OrdinalIgnoreCase) ? StaticAnalyzerMode.Shallow : StaticAnalyzerMode.Deep;
			}
			else if (target.StaticAnalyzer == StaticAnalyzer.Clang)
			{
				target.StaticAnalyzer = StaticAnalyzer.Default;
			}

			// Disable linking and ignore build outputs if we're using a static analyzer
			if (target.StaticAnalyzer is StaticAnalyzer.Default or StaticAnalyzer.ClangTidy)
			{
				target.bDisableLinking = true;
				target.bIgnoreBuildOutputs = true;

				// Clang static analysis requires non unity builds
				target.bUseUnityBuild = false;
				if (target.bStaticAnalyzerIncludeGenerated)
				{
					target.bAlwaysUseUnityForGeneratedFiles = false;
				}
			}

			// Editor target types get overwritten in UEBuildTarget.cs so lets avoid adding this here. ResetTarget is called with
			// default settings for TargetRules meanings Type == Game once then Type == Editor a 2nd time when building the Editor.
			// BuildVersion string is not set at this point so we can avoid setting a Sanitizer suffix if this is the first ResetTarget
			// with an unset TargetType. This avoids creating UnrealEditor-ASan.target while the binary is UnrealEditor.
			// These need to be promoted to higher level concepts vs this hacky solution
			if (!target.IsNameOverriden() && !String.IsNullOrEmpty(target.BuildVersion) && target.Type != TargetType.Editor)
			{
				string? sanitizerSuffix = target.LinuxPlatform.GetSanitizerTargetNameSuffix(target.bAutoRTFMCoverage, target.bAutoRTFMEarlyInstrumentation);
				if (!String.IsNullOrEmpty(sanitizerSuffix))
				{
					target.Name = target.Name + "-" + sanitizerSuffix;
				}
			}

			if (target.GlobalDefinitions.Contains("USE_NULL_RHI=1"))
			{
				target.bCompileCEF3 = false;
			}

			// check if OS update invalidated our build
			target.bCheckSystemHeadersForModification = (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux);

			// The Mac ISPC compiler cannot target Linux, so disable ISPC when cross-compiling Linux from a Mac host.
			target.bCompileISPC = BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Mac;

			if (target.bIWYU)
			{
				IWYUToolChain.ValidateTarget(target);
			}

			// Disable chaining PCHs for the moment because it is crashing clang
			target.bChainPCHs = false;

			if (target.StaticAllocator == StaticAllocatorType.None)
			{
				// default to FMallocBinned2 as it uses less Virtual Memory Areas
				target.StaticAllocator = StaticAllocatorType.Binned2;
			}
			if (target.LinuxPlatform.bEnableAddressSanitizer || target.LinuxPlatform.bEnableThreadSanitizer || target.LinuxPlatform.bEnableMemorySanitizer)
			{
				target.StaticAllocator = StaticAllocatorType.Ansi;
			}
		}

		public override bool CanUseXGE()
		{
			// [RCL] 2018-05-02: disabling XGE even during a native build because the support is not ready and you can have mysterious build failures when ib_console is installed.
			// [RCL] 2018-07-10: enabling XGE for Windows to see if the crash from 2016 still persists. Please disable if you see spurious build errors that don't repro without XGE
			// [bschaefer] 2018-08-24: disabling XGE due to a bug where XGE seems to be lower casing folders names that are headers ie. misc/Header.h vs Misc/Header.h
			// [bschaefer] 2018-10-04: enabling XGE as an update in xgConsole seems to have fixed it for me
			// [bschaefer] 2018-12-17: disable XGE again, as the same issue before seems to still be happening but intermittently
			// [bschaefer] 2019-6-13: enable XGE, as the bug from before is now fixed
			return BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Win64;
		}

		public override bool ShouldCreateImportLibrariesSeparately()
		{
			return true;
		}

		/// <summary>
		/// Determines if the given name is a build product for a target.
		/// </summary>
		/// <param name="fileName">The name to check</param>
		/// <param name="namePrefixes">Target or application names that may appear at the start of the build product name (eg. "UnrealEditor", "ShooterGameEditor")</param>
		/// <param name="nameSuffixes">Suffixes which may appear at the end of the build product name</param>
		/// <returns>True if the string matches the name of a build product, false otherwise</returns>
		public override bool IsBuildProduct(string fileName, string[] namePrefixes, string[] nameSuffixes)
		{
			if (fileName.StartsWith("lib", StringComparison.Ordinal))
			{
				return IsBuildProductName(fileName, 3, fileName.Length - 3, namePrefixes, nameSuffixes, ".a")
					|| IsBuildProductName(fileName, 3, fileName.Length - 3, namePrefixes, nameSuffixes, ".so")
					|| IsBuildProductName(fileName, 3, fileName.Length - 3, namePrefixes, nameSuffixes, ".sym")
					|| IsBuildProductName(fileName, 3, fileName.Length - 3, namePrefixes, nameSuffixes, ".debug");
			}
			else
			{
				return IsBuildProductName(fileName, namePrefixes, nameSuffixes, "")
					|| IsBuildProductName(fileName, namePrefixes, nameSuffixes, ".so")
					|| IsBuildProductName(fileName, namePrefixes, nameSuffixes, ".a")
					|| IsBuildProductName(fileName, namePrefixes, nameSuffixes, ".sym")
					|| IsBuildProductName(fileName, namePrefixes, nameSuffixes, ".debug");
			}
		}

		/// <summary>
		/// Get the extension to use for the given binary type
		/// </summary>
		/// <param name="inBinaryType"> The binary type being built</param>
		/// <returns>string    The binary extension (i.e. 'exe' or 'dll')</returns>
		public override string GetBinaryExtension(UEBuildBinaryType inBinaryType)
		{
			switch (inBinaryType)
			{
				case UEBuildBinaryType.DynamicLinkLibrary:
					return ".so";
				case UEBuildBinaryType.Executable:
					return "";
				case UEBuildBinaryType.StaticLibrary:
					return ".a";
			}
			return base.GetBinaryExtension(inBinaryType);
		}

		/// <summary>
		/// Get the extensions to use for debug info for the given binary type
		/// </summary>
		/// <param name="inTarget">Rules for the target being built</param>
		/// <param name="inBinaryType"> The binary type being built</param>
		/// <returns>string[]    The debug info extensions (i.e. 'pdb')</returns>
		public override string[] GetDebugInfoExtensions(ReadOnlyTargetRules inTarget, UEBuildBinaryType inBinaryType)
		{
			switch (inBinaryType)
			{
				case UEBuildBinaryType.DynamicLinkLibrary:
				case UEBuildBinaryType.Executable:
					if (inTarget.LinuxPlatform.bPreservePSYM)
					{
						return [".psym", ".sym", ".debug"];
					}
					else
					{
						return [".sym", ".debug"];
					}
			}
			return [];
		}

		/// <summary>
		/// Modify the rules for a newly created module, where the target is a different host platform.
		/// This is not required - but allows for hiding details of a particular platform.
		/// </summary>
		/// <param name="moduleName">The name of the module</param>
		/// <param name="rules">The module rules</param>
		/// <param name="target">The target being build</param>
		public override void ModifyModuleRulesForOtherPlatform(string moduleName, ModuleRules rules, ReadOnlyTargetRules target)
		{
			// don't do any target platform stuff if SDK is not available
			if (!UEBuildPlatform.IsPlatformAvailableForTarget(Platform, target, ignoreSDKCheck: true))
			{
				return;
			}

			if (target.Platform == UnrealTargetPlatform.Win64)
			{
				if (!target.bBuildRequiresCookedData)
				{
					if (moduleName == "Engine")
					{
						if (target.bBuildDeveloperTools)
						{
							rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatformSettings");
							rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatformControls");
							rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatform");
							rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatformSettings");
							rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatformControls");
							rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatform");
						}
					}
				}

				// allow standalone tools to use targetplatform modules, without needing Engine
				if (target.bForceBuildTargetPlatforms && moduleName == "TargetPlatform")
				{
					rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatformSettings");
					rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatformControls");
					rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatform");
					rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatformSettings");
					rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatformControls");
					rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatform");
				}
			}
		}

		/// <summary>
		/// Modify the rules for a newly created module, in a target that's being built for this platform.
		/// This is not required - but allows for hiding details of a particular platform.
		/// </summary>
		/// <param name="moduleName">The name of the module</param>
		/// <param name="rules">The module rules</param>
		/// <param name="target">The target being build</param>
		public override void ModifyModuleRulesForActivePlatform(string moduleName, ModuleRules rules, ReadOnlyTargetRules target)
		{
			bool buildShaderFormats = target.bForceBuildShaderFormats;

			if (!target.bBuildRequiresCookedData && target.bBuildWithEditorOnlyData && target.Type != TargetType.Program)
			{
				if (moduleName == ShaderFormatAnchorModuleName)
				{
					buildShaderFormats = true;
				}
			}

			// allow standalone tools to use target platform modules, without needing Engine
			if (moduleName == "TargetPlatform")
			{
				if (target.bForceBuildTargetPlatforms)
				{
					rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatformSettings");
					rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatformControls");
					rules.DynamicallyLoadedModuleNames.Add("LinuxTargetPlatform");
					rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatformSettings");
					rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatformControls");
					rules.DynamicallyLoadedModuleNames.Add("LinuxArm64TargetPlatform");
				}
			}

			if (moduleName == ShaderFormatAnchorModuleName && buildShaderFormats)
			{
				rules.DynamicallyLoadedModuleNames.Add("ShaderFormatOpenGL");
				rules.DynamicallyLoadedModuleNames.Add("VulkanShaderFormat");
				rules.DynamicallyLoadedModuleNames.Add("ShaderFormatVectorVM");
			}
		}

		public virtual void SetUpSpecificEnvironment(ReadOnlyTargetRules target, CppCompileEnvironment compileEnvironment, LinkEnvironment linkEnvironment)
		{
			compileEnvironment.Definitions.Add("PLATFORM_LINUX=1");
			compileEnvironment.Definitions.Add("PLATFORM_UNIX=1");
			compileEnvironment.Definitions.Add("UE_PLATFORM_LINUX=1");
			compileEnvironment.Definitions.Add("UE_PLATFORM_UNIX=1");

			compileEnvironment.Definitions.Add("LINUX=1"); // For libOGG

			// this define does not set jemalloc as default, just indicates its support
			compileEnvironment.Definitions.Add("PLATFORM_SUPPORTS_JEMALLOC=1");

			// LinuxArm64 uses only Linux header files
			compileEnvironment.Definitions.Add("OVERRIDE_PLATFORM_HEADER_NAME=Linux");

			compileEnvironment.Definitions.Add("PLATFORM_LINUXARM64=" +
				(target.Platform == UnrealTargetPlatform.LinuxArm64 ? "1" : "0"));
		}

		/// <inheritdoc/>
		public override void SetUpEnvironment(ReadOnlyTargetRules target, CppCompileEnvironment compileEnvironment, LinkEnvironment linkEnvironment)
		{
			// During the native builds, check the system includes as well (check toolchain when cross-compiling?)
			DirectoryReference? baseLinuxPath = SDK.GetBaseLinuxPathForArchitecture(target.Architecture);
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Linux && baseLinuxPath == null)
			{
				compileEnvironment.SystemIncludePaths.Add(new DirectoryReference("/usr/include"));
			}

			if (compileEnvironment.PGOOptimize != linkEnvironment.PGOOptimize)
			{
				throw new BuildException("Inconsistency between PGOOptimize settings in Compile ({0}) and Link ({1}) environments",
					compileEnvironment.PGOOptimize,
					linkEnvironment.PGOOptimize
				);
			}

			if (compileEnvironment.PGOProfile != linkEnvironment.PGOProfile)
			{
				throw new BuildException("Inconsistency between PGOProfile settings in Compile ({0}) and Link ({1}) environments",
					compileEnvironment.PGOProfile,
					linkEnvironment.PGOProfile
				);
			}

			linkEnvironment.CodeCoverage = compileEnvironment.CodeCoverage;

			// For consistency with other platforms, also enable LTO whenever doing profile-guided optimizations.
			// Obviously both PGI (instrumented) and PGO (optimized) binaries need to have that
			if (compileEnvironment.PGOProfile || compileEnvironment.PGOOptimize)
			{
				compileEnvironment.AllowLTCG = true;
				linkEnvironment.AllowLTCG = true;
			}

			if (compileEnvironment.AllowLTCG != linkEnvironment.AllowLTCG)
			{
				throw new BuildException("Inconsistency between LTCG settings in Compile ({0}) and Link ({1}) environments",
					compileEnvironment.AllowLTCG,
					linkEnvironment.AllowLTCG
				);
			}

			compileEnvironment.Definitions.Add("INT64_T_TYPES_NOT_LONG_LONG=1");
			
			if (target.LinuxPlatform.RayTracingMode != LinuxRayTracingRuntimeMode.Disabled && target.Type != TargetType.Server)
			{
				compileEnvironment.Definitions.Add("RHI_RAYTRACING=1");
			}

			// link with Linux libraries.
			linkEnvironment.SystemLibraries.Add("pthread");

			if (target.bUseAutoRTFMCompiler)
			{
				// #jira SOL-9041: Sections prefixes cause relocation errors and thus we avoid using them.
				string disableSectionsGuidedSectionPrefix = "-bbsections-guided-section-prefix=0";
				string disableProfileGuidedSectionPrefix = "-profile-guided-section-prefix=0";

				compileEnvironment.AdditionalArguments += $" -Xclang -mllvm -Xclang {disableSectionsGuidedSectionPrefix} -Xclang -mllvm -Xclang {disableProfileGuidedSectionPrefix}";
				linkEnvironment.AdditionalArguments += $" -Wl,-mllvm -Wl,{disableSectionsGuidedSectionPrefix} -Wl,-mllvm -Wl,{disableProfileGuidedSectionPrefix}";
			}

			// let this class or a sub class do settings specific to that class
			SetUpSpecificEnvironment(target, compileEnvironment, linkEnvironment);
		}

		/// <summary>
		/// Whether this platform should create debug information or not
		/// </summary>
		/// <param name="target">The target being built</param>
		/// <returns>bool    true if debug info should be generated, false if not</returns>
		public override bool ShouldCreateDebugInfo(ReadOnlyTargetRules target)
		{
			switch (target.Configuration)
			{
				case UnrealTargetConfiguration.Development:
				case UnrealTargetConfiguration.Shipping:
				case UnrealTargetConfiguration.Test:
				case UnrealTargetConfiguration.Debug:
				default:
					return true;
			}
		}

		/// <summary>
		/// Creates a toolchain instance for the given platform.
		/// </summary>
		/// <param name="target">The target being built</param>
		/// <returns>New toolchain instance.</returns>
		public override UEToolChain CreateToolChain(ReadOnlyTargetRules target)
		{
			// Dead stripping applies to shared libraries too: exported symbols and init/fini arrays are roots, so anything reachable from another module is kept
			ClangToolChainOptions options = ClangToolChainOptions.EnableDeadStripping;

			if (target.LinuxPlatform.bEnableAddressSanitizer)
			{
				options |= ClangToolChainOptions.EnableAddressSanitizer;

				if (target.LinkType != TargetLinkType.Monolithic)
				{
					options |= ClangToolChainOptions.EnableSharedSanitizer;
				}
			}
			if (target.LinuxPlatform.bEnableThreadSanitizer)
			{
				options |= ClangToolChainOptions.EnableThreadSanitizer;

				if (target.LinkType != TargetLinkType.Monolithic)
				{
					throw new BuildException("Thread Sanitizer (TSan) unsupported for non-monolithic builds");
				}
			}
			if (target.LinuxPlatform.bEnableUndefinedBehaviorSanitizer)
			{
				options |= ClangToolChainOptions.EnableUndefinedBehaviorSanitizer;

				if (target.LinkType != TargetLinkType.Monolithic)
				{
					options |= ClangToolChainOptions.EnableSharedSanitizer;
				}
			}
			if (target.LinuxPlatform.bEnableMemorySanitizer)
			{
				options |= ClangToolChainOptions.EnableMemorySanitizer;

				if (target.LinkType != TargetLinkType.Monolithic)
				{
					throw new BuildException("Memory Sanitizer (MSan) unsupported for non-monolithic builds");
				}
			}
			if (target.LinuxPlatform.bEnableAutoRTFMSanitizer)
			{
				options |= ClangToolChainOptions.EnableAutoRTFMSanitizer;
			}
			if (target.LinuxPlatform.bDisableDumpSyms)
			{
				options |= ClangToolChainOptions.DisableDumpSyms;
			}
			if (target.LinuxPlatform.bDisableStripSymbols)
			{
				options |= ClangToolChainOptions.DisableStripSymbols;
			}
			if (target.LinuxPlatform.bEnableLibFuzzer)
			{
				options |= ClangToolChainOptions.EnableLibFuzzer;

				if (target.LinkType != TargetLinkType.Monolithic)
				{
					throw new BuildException("LibFuzzer is unsupported for non-monolithic builds.");
				}
			}

			if (IsLTOEnabled(target))
			{
				options |= ClangToolChainOptions.EnableLinkTimeOptimization;

				// Prefer Thin LTO for PGO builds, even if it's not explicitly specified
				if (target.bPreferThinLTO || target.bPGOOptimize || target.bPGOProfile)
				{
					options |= ClangToolChainOptions.EnableThinLTO;
				}
			}

			if (target.LinuxPlatform.bLinuxSampleBasedPGO)
			{
				options |= ClangToolChainOptions.SampleBasedPGO;
			}

			if (target.bUseAutoRTFMCompiler)
			{
				options |= ClangToolChainOptions.UseAutoRTFMCompiler;
			}

			if (target.bCompressDebugFile)
			{
				options |= ClangToolChainOptions.CompressDebugFile;
			}

			if (target.LinuxPlatform.bTuneDebugInfoForLLDB)
			{
				options |= ClangToolChainOptions.TuneDebugInfoForLLDB;
			}

			if (target.LinuxPlatform.bPreservePSYM)
			{
				options |= ClangToolChainOptions.PreservePSYM;
			}

			if (target.LinuxPlatform.bUseDwarf64)
			{
				options |= ClangToolChainOptions.UseDwarf64;
			}

			// Disable color logging if we are on a build machine
			if (Unreal.IsBuildMachine())
			{
				Log.ColorConsoleOutput = false;
			}

			LinuxToolChain toolChain = new(target.Architecture, SDK, options, Logger);

			if (target.bIWYU)
			{
				return new IWYUToolChain(target, toolChain, Logger);
			}

			return toolChain;
		}

		/// <inheritdoc/>
		public override void Deploy(TargetReceipt receipt)
		{
			new UEDeployLinux(Logger).PrepTargetForDeployment(receipt);
		}
	}

	class UEDeployLinux : UEBuildDeploy
	{
		public UEDeployLinux(ILogger inLogger)
			: base(inLogger)
		{
		}

		public override bool PrepTargetForDeployment(TargetReceipt receipt)
		{
			return base.PrepTargetForDeployment(receipt);
		}
	}

	class LinuxPlatformFactory : UEBuildPlatformFactory
	{
		public override UnrealTargetPlatform TargetPlatform => UnrealTargetPlatform.Linux;

		/// <summary>
		/// Register the platform with the UEBuildPlatform class
		/// </summary>
		public override void RegisterBuildPlatforms(ILogger logger)
		{
			LinuxPlatformSDK sdk = new(logger);
			LinuxPlatformSDK sdkArm64 = new(logger);

			// Register this build platform for Linux x86-64 and Arm64
			UEBuildPlatform.RegisterBuildPlatform(new LinuxPlatform(UnrealTargetPlatform.Linux, sdk, logger), logger);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Linux, UnrealPlatformGroup.Linux);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Linux, UnrealPlatformGroup.Unix);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Linux, UnrealPlatformGroup.Desktop);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Linux, UnrealPlatformGroup.PosixOS);

			UEBuildPlatform.RegisterBuildPlatform(new LinuxPlatform(UnrealTargetPlatform.LinuxArm64, sdkArm64, logger), logger);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.LinuxArm64, UnrealPlatformGroup.Linux);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.LinuxArm64, UnrealPlatformGroup.Unix);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.LinuxArm64, UnrealPlatformGroup.Desktop);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.LinuxArm64, UnrealPlatformGroup.PosixOS);
		}
	}
}
