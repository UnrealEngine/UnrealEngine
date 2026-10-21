// Copyright Epic Games, Inc. All Rights Reserved.

using System.Runtime.InteropServices;
using System.Text;
using EpicGames.Core;
using EpicGames.SourceGenerators.Annotations;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
#pragma warning disable IDE1006, SA1305 // Rules classes are used by Build.cs and Target.cs files, so their names can't change
	/// <summary>
	/// Apple-specific target settings
	/// </summary>
	[ReadOnlyWrapper]
	public abstract partial class AppleTargetRules
	{
		/// <summary>
		/// Whether to strip symbols or not (implied by Shipping config).
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-stripsymbols", Value = "true")]
		public bool bStripSymbols { get; set; } = false;
		
		/// <summary>
		/// Whether to create a ".stripped" flag file when stripping symbols or not.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-createstripflagfile", Value = "true")]
		public bool bCreateStripFlagFile { get; set; } = false;

		/// <summary>
		/// Whether to strip symbols into a copy of the binary (preserving the original unstripped)
		/// rather than stripping in place. Produces ".stripped" alongside the original.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration")]
		[CommandLine("-stripSymbolsInCopy", Value = "true")]
		public bool bStripSymbolsInCopy { get; set; } = false;

		/// <summary>
		/// Disables clang build verification checks on static libraries
		/// </summary>
		[CommandLine("-skipclangvalidation", Value = "true")]
		[XmlConfigFile(Category = "BuildConfiguration")]
		public bool bSkipClangValidation { get; set; } = false;
		
		/// <summary>
		/// Enables address sanitizer (ASan).
		/// </summary>
		[CommandLine("-EnableASan")]
		[XmlConfigFile(Category = "BuildConfiguration")]
		public bool bEnableAddressSanitizer { get; set; } = false;

		/// <summary>
		/// Enables thread sanitizer (TSan).
		/// </summary>
		[CommandLine("-EnableTSan")]
		[XmlConfigFile(Category = "BuildConfiguration")]
		public bool bEnableThreadSanitizer { get; set; } = false;

		/// <summary>
		/// Enables undefined behavior sanitizer (UBSan).
		/// </summary>
		[CommandLine("-EnableUBSan")]
		[XmlConfigFile(Category = "BuildConfiguration")]
		public bool bEnableUndefinedBehaviorSanitizer { get; set; } = false;

		/// <summary>
		/// Enables FAppleContactManager support by linking to the Contacts framework and adding the addressbook entitlement if needed. 
		/// NOTE: simply turning this on may introduce more paperwork during the App Store review process, so only enable this if you 
		/// need to use that class!
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Game, "/Script/AppleTargetPlatform.AppleTargetSettings", "bEnableContactsManager")]
		public bool bEnableContactsManager { get; set; } = false;

		/// <summary>
		/// Experimental: Enable portable toolchain for distributed compilation. Separates SDK-dependent
		/// files (local) from portable files (remote). Requires Auto SDK (UE_SDKS_ROOT).
		/// </summary>
		[CommandLine("-UsePortableToolchain")]
		[CommandLine("-NoPortableToolchain", Value = "false")]
		[XmlConfigFile(Category = "BuildConfiguration")]
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/AppleTargetPlatform.AppleTargetSettings", "bUsePortableToolchain")]
		public bool bUsePortableToolchain { get; set; } = false;

		/// <summary>
		/// Max number of slots FApplePlatformTLS::AllocTlsSlot can allocate.
		/// </summary>
		[RequiresUniqueBuildEnvironment]
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/AppleTargetPlatform.AppleTargetSettings", "MaxNumTlsSlots")]
		public int MaxNumTlsSlots { get; set; } = 0;

		/// <summary>
		/// Max number threads that can use FApplePlatformTLS at one time. A value of 0 or less means no cap.
		/// </summary>
		[RequiresUniqueBuildEnvironment]
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/AppleTargetPlatform.AppleTargetSettings")]
		public int ThreadsWithTlsSlotsMax { get; set; } = 0;

		/// <summary>
		/// Number of threads served from FApplePlatformTLS's statically reserved buffer before falling back to dynamic allocation.
		/// </summary>
		[RequiresUniqueBuildEnvironment]
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/AppleTargetPlatform.AppleTargetSettings")]
		public int ThreadsWithTlsSlotsInitial { get; set; } = 128;

		/// <summary>
		/// Number of ThreadDatas allocated at a time when FApplePlatformTLS runs out of ThreadData to serve threads.
		/// </summary>
		[RequiresUniqueBuildEnvironment]
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/AppleTargetPlatform.AppleTargetSettings")]
		public int ThreadsWithTlsSlotsBatchSize { get; set; } = 128;
	}
#pragma warning restore IDE1006, SA1305

	/// <summary>
	/// Architecture config for Apple platforms
	/// </summary>
	class AppleArchitectureConfig : UnrealArchitectureConfig
	{
		public AppleArchitectureConfig(IEnumerable<UnrealArch> supportedArchitectures)
			: base(UnrealArchitectureMode.SingleTargetCompileSeparately, supportedArchitectures)
		{
		}
	}
	
	abstract class AppleBuildPlatform : UEBuildPlatform
	{
		public AppleBuildPlatform(UnrealTargetPlatform platform, UEBuildPlatformSDK sdk, UnrealArchitectureConfig architectureConfig, ILogger logger)
			: base(platform, sdk, architectureConfig, logger)
		{
		}

		// Mac, IOS and TVOS all resolve to the same Apple toolchains
		static readonly Lazy<IEnumerable<EpicGames.UBA.CrossArchitecturePath>> s_cachedCrossArchitectureToolchains = new(FindCrossArchitectureToolchainPaths);

		public override IEnumerable<EpicGames.UBA.CrossArchitecturePath> GetCrossArchitectureToolchainPaths() => [.. base.GetCrossArchitectureToolchainPaths(), .. s_cachedCrossArchitectureToolchains.Value];

		// Mac helpers run the host's universal binaries as they are, so only the other operating systems need a mapping
		static IEnumerable<EpicGames.UBA.CrossArchitecturePath> FindCrossArchitectureToolchainPaths()
		{
			List<EpicGames.UBA.CrossArchitecturePath> toolchains = [];

			if (!OperatingSystem.IsMacOS())
			{
				return toolchains;
			}

			void Add(DirectoryReference native, DirectoryReference cross, OSPlatform platform, Architecture arch)
			{
				toolchains.Add(new EpicGames.UBA.CrossArchitecturePath(native, cross, platform, arch));
				Log.Logger.LogDebug("[UBA] Cross-architecture toolchain: {Path} -> {CrossPath} ({Platform} {Arch})", native, cross, platform, arch);
			}

			DirectoryReference? sdksRoot = DirectoryReference.FromString(Environment.GetEnvironmentVariable("UE_SDKS_ROOT"));
			if (sdksRoot is null)
			{
				Log.Logger.LogDebug("[UBA] UE_SDKS_ROOT not set, skipping Apple cross-architecture toolchains");
				return toolchains;
			}

			DirectoryReference macAppleDirectory = DirectoryReference.Combine(sdksRoot, "HostMac", "Apple");
			string? version = ApplePortableToolChainInfo.ResolveVersion(macAppleDirectory, Log.Logger);
			if (version == null)
			{
				Log.Logger.LogDebug("[UBA] No Apple toolchain version found in {Path}", macAppleDirectory);
				return toolchains;
			}

			DirectoryReference clangBasePath = DirectoryReference.Combine(sdksRoot, "HostMac", "Apple", version, "Clang");
			DirectoryReference macBinPath = DirectoryReference.Combine(clangBasePath, "bin");
			DirectoryReference linuxBinPath = DirectoryReference.Combine(clangBasePath, "binlinux");
			DirectoryReference windowsBinPath = DirectoryReference.Combine(clangBasePath, "binwin64");

			if (DirectoryReference.Exists(macBinPath))
			{
				if (DirectoryReference.Exists(linuxBinPath))
				{
					Add(macBinPath, linuxBinPath, OSPlatform.Linux, Architecture.X64);
				}
				if (DirectoryReference.Exists(windowsBinPath))
				{
					Add(macBinPath, windowsBinPath, OSPlatform.Windows, Architecture.X64);
				}
			}

			return toolchains;
		}

		public abstract AppleTargetRules GetAppleTargetRules(TargetRules Target);

		public abstract ReadOnlyAppleTargetRules GetAppleTargetRules(ReadOnlyTargetRules Target);

		public override void GetExternalBuildMetadata(FileReference? ProjectFile, StringBuilder Metadata)
		{
			base.GetExternalBuildMetadata(ProjectFile, Metadata);
			Metadata.AppendLine("xcode-select: {0}", ApplePlatformSDK.DeveloperDir);
		}

		public override bool IsBuildProduct(string FileName, string[] NamePrefixes, string[] NameSuffixes)
		{
			return IsBuildProductName(FileName, NamePrefixes, NameSuffixes, "")
			       || IsBuildProductName(FileName, NamePrefixes, NameSuffixes, ".dylib")
			       || IsBuildProductName(FileName, NamePrefixes, NameSuffixes, ".dSYM");
		}

		public override bool CanUseFASTBuild()
		{
			return true;
		}

		public override void ResetTarget(TargetRules Target)
		{
			base.ResetTarget(Target);

			// always strip in shipping configuration (commandline could have set it also)
			if (Target.Configuration == UnrealTargetConfiguration.Shipping)
			{
				GetAppleTargetRules(Target).bStripSymbols = true;
			}
		}

		public override void ValidateTarget(TargetRules Target)
		{
			base.ValidateTarget(Target);
			
			if (!String.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable("CLANG_STATIC_ANALYZER_MODE")))
			{
				Target.StaticAnalyzer = StaticAnalyzer.Default;
				Target.StaticAnalyzerOutputType = (Environment.GetEnvironmentVariable("CLANG_ANALYZER_OUTPUT")?.Contains("html", StringComparison.OrdinalIgnoreCase) == true) ? StaticAnalyzerOutputType.Html : StaticAnalyzerOutputType.Text;
				Target.StaticAnalyzerMode = String.Equals(Environment.GetEnvironmentVariable("CLANG_STATIC_ANALYZER_MODE"), "shallow", StringComparison.OrdinalIgnoreCase) ? StaticAnalyzerMode.Shallow : StaticAnalyzerMode.Deep;
			}
			else if (Target.StaticAnalyzer == StaticAnalyzer.Clang)
			{
				Target.StaticAnalyzer = StaticAnalyzer.Default;
			}

			// Disable linking and ignore build outputs if we're using a static analyzer
			if (Target.StaticAnalyzer is StaticAnalyzer.Default or StaticAnalyzer.ClangTidy)
			{
				Target.bDisableLinking = true;
				Target.bIgnoreBuildOutputs = true;

				// Clang static analysis requires non unity builds
				Target.bUseUnityBuild = false;
				if (Target.bStaticAnalyzerIncludeGenerated)
				{
					Target.bAlwaysUseUnityForGeneratedFiles = false;
				}

				// Disable chaining PCHs for the moment because it is crashing clang
				Target.bChainPCHs = false;
			}

			if (Target.bCompileAgainstEngine)
			{
				Target.GlobalDefinitions.Add("HAS_METAL=1");
				Target.ExtraModuleNames.Add("MetalRHI");
			}
			else
			{
				Target.GlobalDefinitions.Add("HAS_METAL=0");
			}
			
			// Force using the ANSI allocator if ASan is enabled
			if (GetAppleTargetRules(Target).bEnableAddressSanitizer)
			{
				Target.StaticAllocator = StaticAllocatorType.Ansi;
			}

			if (Target.bPGOOptimize || Target.bPGOProfile)
			{
				Target.bAllowLTCG = true;
			}
		}

		/// <summary>
		/// Get the extension to use for the given binary type
		/// </summary>
		/// <param name="InBinaryType"> The binary type being built</param>
		/// <returns>string    The binary extenstion (ie 'exe' or 'dll')</returns>
		public override string GetBinaryExtension(UEBuildBinaryType InBinaryType)
		{
			switch (InBinaryType)
			{
				case UEBuildBinaryType.DynamicLinkLibrary:
					return ".dylib";
				case UEBuildBinaryType.Executable:
					return "";
				case UEBuildBinaryType.StaticLibrary:
					return ".a";
			}

			return base.GetBinaryExtension(InBinaryType);
		}

		public override void SetUpEnvironment(ReadOnlyTargetRules Target, CppCompileEnvironment CompileEnvironment, LinkEnvironment LinkEnvironment)
		{
			// shared stuff for all apple platforms
			
			CompileEnvironment.Definitions.Add("PLATFORM_APPLE=1");
			CompileEnvironment.Definitions.Add("UE_PLATFORM_APPLE=1");
			int clampedMaxNumTLSSlots = Math.Max(0, Target.MacPlatform.MaxNumTlsSlots);
			int clampedThreadsWithTlsSlotsMax = Math.Max(0, Target.MacPlatform.ThreadsWithTlsSlotsMax);
			int clampedThreadsWithTlsSlotsInitial = Math.Max(0, Target.MacPlatform.ThreadsWithTlsSlotsInitial);
			int clampedThreadsWithTlsSlotsBatchSize = Math.Max(0, Target.MacPlatform.ThreadsWithTlsSlotsBatchSize);
			CompileEnvironment.Definitions.Add("PLATFORM_MAX_NUM_TLS_SLOTS=" + clampedMaxNumTLSSlots.ToString());
			CompileEnvironment.Definitions.Add("PLATFORM_THREADS_WITH_TLS_SLOTS_MAX=" + clampedThreadsWithTlsSlotsMax.ToString());
			CompileEnvironment.Definitions.Add("PLATFORM_THREADS_WITH_TLS_SLOTS_INITIAL=" + clampedThreadsWithTlsSlotsInitial.ToString());
			CompileEnvironment.Definitions.Add("PLATFORM_THREADS_WITH_TLS_SLOTS_BATCHSIZE=" + clampedThreadsWithTlsSlotsBatchSize.ToString());

			AppleExports.GetSwiftIntegrationSettings(Target.ProjectFile, Target.Type, Platform, out bool useSwiftUIMain, out _);
			CompileEnvironment.Definitions.Add("UE_USE_SWIFT_UI_MAIN=" + (useSwiftUIMain ? "1" : "0"));

			CompileEnvironment.Definitions.Add("WITH_TTS=0");
			CompileEnvironment.Definitions.Add("WITH_SPEECH_RECOGNITION=0");
		}
		
		protected ClangToolChainOptions GetToolChainOptionsForSanitizers(ReadOnlyTargetRules target)
		{
			ReadOnlyAppleTargetRules appleTarget = GetAppleTargetRules(target);
			ClangToolChainOptions options = ClangToolChainOptions.None;
			if (appleTarget.bEnableAddressSanitizer)
			{
				options |= ClangToolChainOptions.EnableAddressSanitizer;
			}
			if (appleTarget.bEnableThreadSanitizer)
			{
				options |= ClangToolChainOptions.EnableThreadSanitizer;
			}
			if (appleTarget.bEnableUndefinedBehaviorSanitizer)
			{
				options |= ClangToolChainOptions.EnableUndefinedBehaviorSanitizer;
			}
			return options;
		}
	}
}
