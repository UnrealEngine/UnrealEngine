// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	public partial struct UnrealTargetPlatform
	{
		/// <summary>
		/// Wasm target platform
		/// </summary>
		[SuppressMessage("Usage", "CA2211:Non-constant fields should not be visible", Justification = "@TODO Make a get-only property; UAT script modules compiled against the field fail with MissingFieldException")]
		public static UnrealTargetPlatform Wasm = FindOrAddByName("Wasm");
	}

	public partial struct UnrealArch
	{
		/// <summary>
		/// Web assembly
		/// </summary>
		[SuppressMessage("Usage", "CA2211:Non-constant fields should not be visible", Justification = "@TODO Make a get-only property; UAT script modules compiled against the field fail with MissingFieldException")]
		public static UnrealArch Wasm64 = FindOrAddByName("Wasm64", isX64: false);
	}

#pragma warning disable IDE1006, SA1305 // Rules classes are used by Build.cs and Target.cs files, so their names can't change
	/// <summary>
	/// Wasm-specific target settings
	/// </summary>
	[EpicGames.SourceGenerators.Annotations.ReadOnlyWrapper]
	public partial class WasmTargetRules
	{
		/// <summary>
		/// Constructor
		/// </summary>
		public WasmTargetRules()
		{
			XmlConfig.ApplyTo(this);
		}

		/// <summary>
		/// Use LLVM Wasm backend
		/// </summary>
		public string libExt { get; set; } = WasmToolChain.LibExt;
	}

	/// <summary>
	/// Read-only wrapper for Wasm-specific target settings
	/// </summary>
	public partial class ReadOnlyWasmTargetRules
	{
		/// <summary>
		/// Directory containing Wasm-specific third-party source, used from module build files.
		/// </summary>
#pragma warning disable CA1822 // Mark members as static - used in module build files, leave as-is
		public string PlatformThirdPartySourceDirectory => DirectoryReference.Combine(Unreal.EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty").FullName;
#pragma warning restore CA1822
	}

	public partial class TargetRules
	{
		/// <summary>
		/// DPX-specific target settings.
		/// </summary>
		internal WasmTargetRules _wasmPlatform = new();
	}

	public partial class ReadOnlyTargetRules
	{
		private ReadOnlyWasmTargetRules? _wasmPlatform = null;

		/// <summary>
		/// Wasm-specific target settings
		/// </summary>
		public ReadOnlyWasmTargetRules WasmPlatform
		{
			get
			{
				_wasmPlatform ??= new ReadOnlyWasmTargetRules(Inner._wasmPlatform);
				return _wasmPlatform;
			}
		}

		/// <summary>
		/// Return an optimization suffix for all standard Wasm libs based on Target settings
		/// </summary>
#pragma warning disable CA1822 // Mark members as static - used in module build files, leave as-is
		public string WasmOptimizationSuffix => "_O2";
		//if (Configuration == UnrealTargetConfiguration.Development)
		//{
		//	return "_O2";
		//}
		//else if (Configuration == UnrealTargetConfiguration.Shipping)
		//{
		//	// @todo wasm: make _O3 versions of everything? or just remove the suffix like other platforms just have one
		//	return "_O2";
		//}
		//return "";
#pragma warning restore CA1822

		/// <summary>
		/// 
		/// </summary>
#pragma warning disable CA1822 // Mark members as static - used in module build files, leave as-is
		public string WasmMemoryModeSuffix => "b";
#pragma warning restore CA1822
	}
#pragma warning restore IDE1006, SA1305

	class WasmPlatform : UEBuildPlatform
	{
		public WasmPlatform(WasmPlatformSDK inSDK, ILogger logger)
			: base(UnrealTargetPlatform.Wasm, inSDK, new UnrealArchitectureConfig(UnrealArch.Wasm64), logger)
		{
		}

		public override void ResetTarget(TargetRules target)
		{
			ValidateTarget(target);
		}

		public override void ValidateTarget(TargetRules target)
		{
			target.OptimizationLevel = OptimizationMode.Speed;			// {true:[all:-Oz], false:[developer:-O2, shipping:-O3]}  WARNING: need emscripten version >= 1.37.13
			target.bUsePCHFiles = false;
			target.bDeployAfterCompile = true;
			target.bCompileFreeType = true;
			target.bCompileICU = true;

			// we have disabled automation stuff all over the place, this is some more of that
			target.bForceDisableAutomationTests = true;

			//Always force ansi allocator on WASM
			target.StaticAllocator = StaticAllocatorType.Ansi;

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
		}

		public override bool CanUseXGE()
		{
			// this doesn't actually work with XGE, but if this returns false then multi-target builds, with say BuildCookRun,
			// then nothing will build with XGE, making those builds take a long time. Instead, return true here and then 
			// we disable XGE per-action in WasmToolchain.GetCompileArguments_FileType()
			return true;
		}

		/// <summary>
		/// Determines if the given name is a build product for a target.
		/// </summary>
		/// <param name="fileName">The name to check</param>
		/// <param name="namePrefixes">Target or application names that may appear at the start of the build product name (eg. "UE4Editor", "ShooterGameEditor")</param>
		/// <param name="nameSuffixes">Suffixes which may appear at the end of the build product name</param>
		/// <returns>True if the string matches the name of a build product, false otherwise</returns>
		public override bool IsBuildProduct(string fileName, string[] namePrefixes, string[] nameSuffixes)
		{
			return IsBuildProductName(fileName, namePrefixes, nameSuffixes, ".js")
				|| IsBuildProductName(fileName, namePrefixes, nameSuffixes, WasmToolChain.LibExt);
		}

		/// <summary>
		/// Get the extension to use for the given binary type
		/// </summary>
		/// <param name="inBinaryType"> The binary type being built</param>
		/// <returns>string    The binary extension (ie 'exe' or 'dll')</returns>
		public override string GetBinaryExtension(UEBuildBinaryType inBinaryType)
		{
			switch (inBinaryType)
			{
				case UEBuildBinaryType.DynamicLinkLibrary:
					return ".js";
				case UEBuildBinaryType.Executable:
					return ".js";
				case UEBuildBinaryType.StaticLibrary:
					return WasmToolChain.LibExt;
			}

			return base.GetBinaryExtension(inBinaryType);
		}

		/// <summary>
		/// Get the extensions to use for debug info for the given binary type
		/// </summary>
		/// <param name="inTarget">The target being built</param>
		/// <param name="inBinaryType"> The binary type being built</param>
		/// <returns>string[]    The debug info extensions (i.e. 'pdb')</returns>
		public override string[] GetDebugInfoExtensions(ReadOnlyTargetRules inTarget, UEBuildBinaryType inBinaryType)
		{
			return [];
		}

		/// <summary>
		/// Whether this platform should build a monolithic binary
		/// </summary>
		public override bool ShouldCompileMonolithicBinary(UnrealTargetPlatform inPlatform)
		{
			// This platform currently always compiles monolithic
			return true;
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
			AddPlatformStaticShaders(target, rules, 
				[
					new() { Name = "WEBGPU_MOBILE", Index = 42 }
				]
			);

			if (!IsPlatformAvailableForTarget(Platform, target, ignoreSDKCheck: true))
			{
				return;
			}

			UnrealTargetPlatform[] webGPURHISupportedPlatforms = [
				UnrealTargetPlatform.Win64
			];

			bool enableRHIForOtherPlatforms = false;
			if (moduleName == "RHI" && webGPURHISupportedPlatforms.Contains(target.Platform) && enableRHIForOtherPlatforms)
			{
				// TEMP: Disabling until build issues with MSVC is resolved. 
				//Rules.DynamicallyLoadedModuleNames.Add("WebGPURHI");
				//Rules.AddEngineThirdPartyPrivateDynamicDependencies(Target, "Dawn");
			}

			if (target.Platform == UnrealTargetPlatform.Win64 ||
				target.Platform == UnrealTargetPlatform.Mac ||
				target.Platform == UnrealTargetPlatform.Linux)
			{
				bool buildShaderFormats = target.bForceBuildShaderFormats;
				if (!target.bBuildRequiresCookedData)
				{
					if (moduleName == "Engine")
					{
						if (target.bBuildDeveloperTools)
						{
							rules.DynamicallyLoadedModuleNames.Add("WasmTargetPlatform");
							rules.DynamicallyLoadedModuleNames.Add("WasmTargetPlatformSettings");
							rules.DynamicallyLoadedModuleNames.Add("WasmTargetPlatformControls");
						}
					}
					else if (moduleName == ShaderFormatAnchorModuleName)
					{
						if (buildShaderFormats || (target.bBuildDeveloperTools && target.Type != TargetType.Program))
						{
							rules.DynamicallyLoadedModuleNames.Add("WebGPUShaderFormat");
						}
					}
				}
            }

			if (moduleName == "UnrealEd")
			{
				rules.DynamicallyLoadedModuleNames.Add("WasmPlatformEditor");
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
			// enable the platform define in modules that explicitly allow it (ie licensee game modules)
			// leaving for future reference...
			//			if (Rules.bAllowConfidentialPlatformDefines)
			//			{
			//				Rules.PrivateDefinitions.Add("PLATFORM_Wasm=1");
			//			}

			rules.PrivateDefinitions.Add("PLATFORM_WASM=1");
			rules.PrivateDefinitions.Add("UE_PLATFORM_WASM=1");
			// overridable #ifdef's
			rules.PublicDefinitions.Add("PLATFORM_USE_SHOWFLAGS_ALWAYS_BITFIELD=0"); // i.e. use boolean version
			rules.PublicDefinitions.Add("ALLOW_LQ_LIGHTMAPS=1");
			rules.PublicDefinitions.Add("ULANG_PLATFORM_WASM=1");

			rules.PublicDefinitions.Add("CSV_PROFILER=0");
			rules.PublicDefinitions.Add("UE_USE_MALLOC_FILL_BYTES=0");
			rules.PublicDefinitions.Add("DISABLE_NONUFS_INI_WHEN_COOKED=1");

			// @todo wasm - this conflicts with the SETJMP/LNGJMP
			rules.bEnableExceptions = false;

			if (moduleName == "Core")
			{
				rules.PublicDependencyModuleNames.Add("zlib");
			}
			else if (moduleName == "Engine")
			{
				rules.PrivateDependencyModuleNames.Add("zlib");
				rules.PrivateDependencyModuleNames.Add("UElibPNG");
				rules.PublicDependencyModuleNames.Add("UEOgg");
				rules.PublicDependencyModuleNames.Add("Vorbis");
			}
		}

		/// <summary>
		/// Setup the target environment for building
		/// </summary>
		/// <param name="target">Settings for the target being compiled</param>
		/// <param name="compileEnvironment">The compile environment for this target</param>
		/// <param name="linkEnvironment">The link environment for this target</param>
		public override void SetUpEnvironment(ReadOnlyTargetRules target, CppCompileEnvironment compileEnvironment, LinkEnvironment linkEnvironment)
		{
			compileEnvironment.Definitions.Add("PLATFORM_IS_EXTENSION=1");

			// @todo needed?
			compileEnvironment.Definitions.Add("UNICODE");
			compileEnvironment.Definitions.Add("_UNICODE");
			compileEnvironment.Definitions.Add("WITH_AUTOMATION_WORKER=0");
			compileEnvironment.Definitions.Add("WITH_AUTOMATION_TESTS=0");
			compileEnvironment.Definitions.Add("WITH_OGGVORBIS=1");
			compileEnvironment.Definitions.Add("USE_SCENE_LOCK=0");

			compileEnvironment.Definitions.Add("WITH_COTF=0");
		}

		/// <summary>
		/// Whether this platform should create debug information or not
		/// </summary>
		/// <param name="target">The target being built</param>
		/// <returns>true if debug info should be generated, false if not</returns>
		public override bool ShouldCreateDebugInfo(ReadOnlyTargetRules target)
		{
			switch (target.Configuration)
			{
				case UnrealTargetConfiguration.Development:
				case UnrealTargetConfiguration.Shipping:
				case UnrealTargetConfiguration.Test:
					return !target.bOmitPCDebugInfoInDevelopment;
				case UnrealTargetConfiguration.Debug:
				default:
					// We don't need debug info for Emscripten, and it causes a bunch of issues with linking
					return true;
			}
		}

		/// <summary>
		/// Setup the binaries for this specific platform.
		/// </summary>
		/// <param name="target">The target being built</param>
		/// <param name="extraModuleNames"></param>
		public override void AddExtraModules(ReadOnlyTargetRules target, List<string> extraModuleNames)
		{
			if (target.Type != TargetType.Program)
			{
				extraModuleNames.Add("WasmPlatformFeatures");
				extraModuleNames.Add("WasmAudioMixer");
			}
		}

		public override UEToolChain CreateToolChain(ReadOnlyTargetRules target)
		{
			ClangToolChainOptions options = ClangToolChainOptions.None;

			if (target.Configuration != UnrealTargetConfiguration.Shipping &&
				target.Configuration != UnrealTargetConfiguration.Test)
			{
				// @todo wasm
				//if (Target.WasmPlatform.bOptimizeForDebugging)
				//{
				//	Options |= ClangToolChainOptions.OptimizeForDebugging;
				//
				//	Logger.LogInformation("Code generation optimized for debugging (bOptimizeForDebugging)");
				//}
			}

			return new WasmToolChain(target.ProjectFile, options, Logger);
		}

		/// <summary>
		/// Deploys the given target
		/// </summary>
		/// <param name="receipt">Receipt for the target being deployed</param>
		public override void Deploy(TargetReceipt receipt)
		{
		}
	}

	class WasmPlatformFactory : UEBuildPlatformFactory
	{
		public override UnrealTargetPlatform TargetPlatform => UnrealTargetPlatform.Wasm;

		/// <summary>
		/// Register the platform with the UEBuildPlatform class
		/// </summary>
		public override void RegisterBuildPlatforms(ILogger logger)
		{
			WasmPlatformSDK sdk = new(logger);

			// Register this build platform for IOS
			UEBuildPlatform.RegisterBuildPlatform(new WasmPlatform(sdk, logger), logger);
		}
	}
}
