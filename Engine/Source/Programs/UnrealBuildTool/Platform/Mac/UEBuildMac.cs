// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.SourceGenerators.Annotations;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
#pragma warning disable IDE1006, SA1305 // Rules classes are used by Build.cs and Target.cs files, so their names can't change
	/// <summary>
	/// Mac-specific target settings
	/// </summary>
	[ReadOnlyWrapper]
	public partial class MacTargetRules : AppleTargetRules
	{
		/// <summary>
		/// Enables LibFuzzer.
		/// </summary>
		[CommandLine("-EnableLibFuzzer")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bEnableLibFuzzer")]
		public bool bEnableLibFuzzer { get; set; } = false;

		/// <summary>
		/// Enables the generation of .dsym files. This can be disabled to enable faster iteration times during development.
		/// </summary>
		[CommandLine("-EnableDSYM", Value = "true")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bUseDSYMFiles")]
		public bool bUseDSYMFiles { get; set; } = false;

		/// <summary>
		/// Enables runtime ray tracing support.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/MacTargetPlatform.MacTargetSettings", "bEnableRayTracing")]
		public bool bEnableRayTracing { get; set; } = false;

		/// <summary>
		/// When generating a project file for an editor target, forces the exe name to match the target name instead of being overridden to 'UnrealEditor'. 
		/// </summary>
		public bool bForceTargetNameAsExeName { get; set; } = false;

		/// <summary>
		/// Constructor
		/// </summary>
		public MacTargetRules()
		{
			string? addressSanitizer = Environment.GetEnvironmentVariable("ENABLE_ADDRESS_SANITIZER");
			if (addressSanitizer != null && addressSanitizer == "YES")
			{
				bEnableAddressSanitizer = true;
			}

			string? threadSanitizer = Environment.GetEnvironmentVariable("ENABLE_THREAD_SANITIZER");
			if (threadSanitizer != null && threadSanitizer == "YES")
			{
				bEnableThreadSanitizer = true;
			}

			string? undefSanitizerMode = Environment.GetEnvironmentVariable("ENABLE_UNDEFINED_BEHAVIOR_SANITIZER");
			if (undefSanitizerMode != null && undefSanitizerMode == "YES")
			{
				bEnableUndefinedBehaviorSanitizer = true;
			}
		}
	}
#pragma warning restore IDE1006, SA1305

	class MacArchitectureConfig : AppleArchitectureConfig
	{
		public MacArchitectureConfig()
			: base([UnrealArch.X64, UnrealArch.Arm64])
		{
		}

		public override UnrealArch GetHostArchitecture()
		{
			return MacExports.IsRunningOnAppleArchitecture ? UnrealArch.Arm64 : UnrealArch.X64;
		}

		public override string ConvertToReadableArchitecture(UnrealArch architecture)
		{
			if (architecture == UnrealArch.X64)
			{
				return "Intel";
			}
			if (architecture == UnrealArch.Arm64)
			{
				return "Apple";
			}
			return base.ConvertToReadableArchitecture(architecture);
		}

		public override UnrealArchitectures ActiveArchitectures(FileReference? projectFile, string? targetName)
		{
			return GetProjectArchitectures(projectFile, targetName, false, false);
		}

		public override UnrealArchitectures DistributionArchitectures(FileReference? projectFile, string? targetName)
		{
			return GetProjectArchitectures(projectFile, targetName, false, true);
		}

		public override UnrealArchitectures ProjectSupportedArchitectures(FileReference? projectFile, string? targetName = null)
		{
			return GetProjectArchitectures(projectFile, targetName, true, false);
		}

		private static readonly Dictionary<string, UnrealArchitectures> s_projectArchitectureCache = [];
		private static UnrealArchitectures GetProjectArchitectures(FileReference? projectFile, string? targetName, bool getAllSupported, bool isDistributionMode)
		{
			string key = $"{projectFile}{targetName}{getAllSupported}{isDistributionMode}";
			lock (s_projectArchitectureCache)
			{
				UnrealArchitectures? cachedArches;
				if (s_projectArchitectureCache.TryGetValue(key, out cachedArches))
				{
					return cachedArches;
				}
			}

			bool isEditor = false;
			bool isBuildMachine = Unreal.IsBuildMachine();

			// get project ini from ProjetFile, or if null, then try to get it from the target rules
			if (targetName != null)
			{
				RulesAssembly rulesAsm;
				if (projectFile == null)
				{
					rulesAsm = RulesCompiler.CreateEngineRulesAssembly(Unreal.IsEngineInstalled(), false, false, Log.Logger);
				}
				else
				{
					rulesAsm = RulesCompiler.CreateProjectRulesAssembly(projectFile, Unreal.IsEngineInstalled(), false, false, Log.Logger);
				}

				try
				{
					// CreateTargetRules here needs to have an UnrealArchitectures object, because otherwise with 'null', it will call
					// back to this function to get the ActiveArchitectures! in this case the arch is unimportant
					UnrealArchitectures dummyArchitectures = new(UnrealArch.X64);
					TargetRules? rules = rulesAsm.CreateTargetRules(targetName, UnrealTargetPlatform.Mac, UnrealTargetConfiguration.Development, dummyArchitectures, projectFile, null, Log.Logger, validationOptions: TargetRulesValidationOptions.ValidateNothing);
					isEditor = rules.Type == TargetType.Editor;

					// the projectfile passed in may be a game's uproject file that we are compiling a program in the context of, 
					// but we still want the settings for the program
					if (rules.Type == TargetType.Program)
					{
						projectFile = rules.ProjectFile;
					}
				}
				catch (Exception)
				{
					// do nothing if it fails, assume no project
				}
			}

			ConfigHierarchy engineIni = ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectFile?.Directory, UnrealTargetPlatform.Mac);

			// get values from project ini
			string supportKey = isEditor ? "EditorTargetArchitecture" : "TargetArchitecture";
			string defaultKey = isEditor ? "EditorDefaultArchitecture" : "DefaultArchitecture";
			string supportedArchitecture;
			string defaultArchitecture;
			bool buildAllSupportedOnBuildMachine;
			engineIni.GetString("/Script/MacTargetPlatform.MacTargetSettings", supportKey, out supportedArchitecture);
			engineIni.GetString("/Script/MacTargetPlatform.MacTargetSettings", defaultKey, out defaultArchitecture);
			engineIni.GetBool("/Script/MacTargetPlatform.MacTargetSettings", "bBuildAllSupportedOnBuildMachine", out buildAllSupportedOnBuildMachine);

			bool supportsArm64 = supportedArchitecture.Contains("universal", StringComparison.OrdinalIgnoreCase) || supportedArchitecture.Contains("apple", StringComparison.OrdinalIgnoreCase);
			bool supportsX86 = supportedArchitecture.Contains("universal", StringComparison.OrdinalIgnoreCase) || supportedArchitecture.Contains("intel", StringComparison.OrdinalIgnoreCase);

			// make sure we found a good value
			if (!supportsArm64 && !supportsX86)
			{
				throw new BuildException($"Unknown {supportKey} value found ('{supportedArchitecture}') in .ini");
			}

			// choose a supported architecture(s) based on desired type
			List<UnrealArch> architectures = [];

			// return all supported if getting supported, compiling for distribution, or we want active, and "universal" is selected
			if (getAllSupported || isDistributionMode || defaultArchitecture.Contains("universal", StringComparison.OrdinalIgnoreCase) ||
				(isBuildMachine && buildAllSupportedOnBuildMachine))
			{
				if (supportsArm64)
				{
					architectures.Add(UnrealArch.Arm64);
				}
				if (supportsX86)
				{
					architectures.Add(UnrealArch.X64);
				}
			}
			else if (defaultArchitecture.Contains("host", StringComparison.OrdinalIgnoreCase))
			{
				// if we don't support Arm, then always use X64, otherwise use whatever the host arch is
				architectures.Add(supportsArm64 ? UnrealArch.Host.Value : UnrealArch.X64);
			}
			else if (defaultArchitecture.Contains("apple", StringComparison.OrdinalIgnoreCase))
			{
				if (!supportsArm64)
				{
					throw new BuildException($"{defaultKey} is set to {defaultArchitecture}, but AppleSilicon is not a supported architecture");
				}
				architectures.Add(UnrealArch.Arm64);
			}
			else if (defaultArchitecture.Contains("intel", StringComparison.OrdinalIgnoreCase))
			{
				if (!supportsX86)
				{
					throw new BuildException($"{defaultKey} is set to {defaultArchitecture}, but Intel is not a supported architecture");
				}
				architectures.Add(UnrealArch.X64);
			}
			else
			{
				throw new BuildException($"Unknown {defaultKey} value found ('{defaultArchitecture}') in .ini");
			}

			UnrealArchitectures result = new(architectures);
			lock (s_projectArchitectureCache)
			{
				// Another thread could have beaten us to the add
				s_projectArchitectureCache.TryAdd(key, result);
			}
			return result;
		}
	}

	class MacPlatform : AppleBuildPlatform
	{
		public MacPlatform(UEBuildPlatformSDK inSDK, ILogger inLogger)
			: base(UnrealTargetPlatform.Mac, inSDK, new MacArchitectureConfig(), inLogger)
		{
		}

		public override void ValidateTarget(TargetRules target)
		{
			base.ValidateTarget(target);

			// Xcode skips the deduplication pass in Debug, otherwise linking takes very long
			if (target.Configuration == UnrealTargetConfiguration.Debug)
			{
				target.bIdenticalCodeFolding = false;
			}

				if (target.bStaticAnalyzerIncludeGenerated)
				{
					target.bAlwaysUseUnityForGeneratedFiles = false;
				}

			if (BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Mac)
			{
				// @todo: Temporarily disable precompiled header files when building remotely due to errors
				target.bUsePCHFiles = false;
			}

			if (target.StaticAllocator == StaticAllocatorType.None)
			{
				target.StaticAllocator = StaticAllocatorType.Binned3;
			}

			target.GlobalDefinitions.Add("GL_SILENCE_DEPRECATION=1");

			if (target.bIWYU)
			{
				IWYUToolChain.ValidateTarget(target);
				// IWYU always takes MacToolChain's local-SDK arguments, so the portable toolchain's module flags would be mixed in
				target.MacPlatform.bUsePortableToolchain = false;
			}

			target.bUsePDBFiles = target.DebugInfo != DebugInfoMode.None && ShouldCreateDebugInfo(new ReadOnlyTargetRules(target));
			target.bUsePDBFiles &= target.MacPlatform.bUseDSYMFiles;

			// we always deploy - the build machines need to be able to copy the files back, which needs the full bundle
			// (IWYU builds produce no binaries, so there is nothing to deploy)
			target.bDeployAfterCompile = !target.bIWYU;

			target.bCheckSystemHeadersForModification = BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Mac;
		}

		public override AppleTargetRules GetAppleTargetRules(TargetRules target)
		{
			return target.MacPlatform;
		}

		public override ReadOnlyAppleTargetRules GetAppleTargetRules(ReadOnlyTargetRules target)
		{
			return target.MacPlatform;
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
			return base.IsBuildProduct(fileName, namePrefixes, nameSuffixes)
				|| IsBuildProductName(fileName, namePrefixes, nameSuffixes, ".a")
				|| IsBuildProductName(fileName, namePrefixes, nameSuffixes, ".app");
		}

		/// <summary>
		/// Get the extensions to use for debug info for the given binary type
		/// </summary>
		/// <param name="target">Rules for the target being built</param>
		/// <param name="inBinaryType"> The binary type being built</param>
		/// <returns>string[]    The debug info extensions (i.e. 'pdb')</returns>
		public override string[] GetDebugInfoExtensions(ReadOnlyTargetRules target, UEBuildBinaryType inBinaryType)
		{
			switch (inBinaryType)
			{
				case UEBuildBinaryType.DynamicLinkLibrary:
				case UEBuildBinaryType.Executable:
					return target.bUsePDBFiles ? [".dSYM"] : [];
				case UEBuildBinaryType.StaticLibrary:
				default:
					return [];
			}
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
			bool isPlatformAvailableForTarget = UEBuildPlatform.IsPlatformAvailableForTarget(Platform, target, ignoreSDKCheck: true);
			bool isPlatformAvailableForTargetWithSDK = UEBuildPlatform.IsPlatformAvailableForTarget(Platform, target);

			if (!isPlatformAvailableForTarget)
			{
				return;
			}

			if (target.Platform == UnrealTargetPlatform.Win64 && target.Type == TargetType.Editor)
			{
				// because remote IOS building needs the new XcodeProject Settings to show up in the editor, we bring in the Mac bits that expose it
				if (moduleName == "Engine")
				{
					rules.DynamicallyLoadedModuleNames.Add("MacTargetPlatformSettings");
					if (isPlatformAvailableForTargetWithSDK)
					{
						rules.DynamicallyLoadedModuleNames.AddAll("MacTargetPlatform", "MacTargetPlatformControls", "MacPlatformEditor");
					}
				}
			}

			if (moduleName == CookerLaunchModuleName && target.Platform == UnrealTargetPlatform.Win64)
			{
				// Mac has no texture format module of its own. It uses the generic ones that the cooker target lists
				rules.DynamicallyLoadedModuleNames.AddAll("MacTargetPlatformSettings", "MacTargetPlatformControls", "MacTargetPlatform", "MetalShaderFormat");
			}
		}

		public override DirectoryReference? GetBundleDirectory(ReadOnlyTargetRules rules, List<FileReference> outputFiles)
		{
			if (rules.bIsBuildingConsoleApplication)
			{
				return null;
			}
			else
			{
				return outputFiles[0].Directory.ParentDirectory!.ParentDirectory;
			}
		}

		/// <summary>
		/// For platforms that need to output multiple files per binary (ie Android "fat" binaries)
		/// this will emit multiple paths. By default, it simply makes an array from the input
		/// </summary>
		public override List<FileReference> FinalizeBinaryPaths(FileReference binaryName, FileReference? projectFile, ReadOnlyTargetRules target)
		{
			// Xcode now builds binary outside of .app, instead Xcode will be responsible of generating .app
			List<FileReference> binaryPaths =
			[
				binaryName
			];
			
			return binaryPaths;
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
					rules.DynamicallyLoadedModuleNames.Add("MacTargetPlatform");
					rules.DynamicallyLoadedModuleNames.Add("MacTargetPlatformSettings");
					rules.DynamicallyLoadedModuleNames.Add("MacTargetPlatformControls");
				}
			}

			if (moduleName == ShaderFormatAnchorModuleName && buildShaderFormats)
			{
				// Rules.DynamicallyLoadedModuleNames.Add("ShaderFormatD3D");
				rules.DynamicallyLoadedModuleNames.Add("ShaderFormatOpenGL");
				rules.DynamicallyLoadedModuleNames.Add("MetalShaderFormat");
				rules.DynamicallyLoadedModuleNames.Add("ShaderFormatVectorVM");

				rules.DynamicallyLoadedModuleNames.Remove("VulkanRHI");
				rules.DynamicallyLoadedModuleNames.Add("VulkanShaderFormat");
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
			base.SetUpEnvironment(target, compileEnvironment, linkEnvironment);

			compileEnvironment.Definitions.Add("PLATFORM_MAC=1");
			compileEnvironment.Definitions.Add("UE_PLATFORM_MAC=1");

			if (target.MacPlatform.bEnableRayTracing && target.Type != TargetType.Server)
			{
				compileEnvironment.Definitions.Add("RHI_RAYTRACING=1");
			}
		}

		/// <summary>
		/// Whether this platform should create debug information or not
		/// </summary>
		/// <param name="target">The target being built</param>
		/// <returns>true if debug info should be generated, false if not</returns>
		public override bool ShouldCreateDebugInfo(ReadOnlyTargetRules target)
		{
			// Always generate debug symbols on the build machines.
			bool isBuildMachine = Unreal.IsBuildMachine();

			switch (target.Configuration)
			{
				case UnrealTargetConfiguration.Development:
				case UnrealTargetConfiguration.Shipping:
				case UnrealTargetConfiguration.Test:
					return !target.bOmitPCDebugInfoInDevelopment || isBuildMachine;
				case UnrealTargetConfiguration.DebugGame:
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
			ClangToolChainOptions options = GetToolChainOptionsForSanitizers(target);
			if (target.bShouldCompileAsDLL)
			{
				options |= ClangToolChainOptions.OutputDylib;
			}

			MacToolChain toolChain = new(target, options, Logger);
			if (target.bIWYU)
			{
				return new IWYUToolChain(target, toolChain, Logger);
			}
			return toolChain;
		}

		/// <inheritdoc/>
		public override void Deploy(TargetReceipt receipt)
		{
			new UEDeployMac(Logger).PrepTargetForDeployment(receipt);
		}
	}

	class MacPlatformFactory : UEBuildPlatformFactory
	{
		public override UnrealTargetPlatform TargetPlatform => UnrealTargetPlatform.Mac;

		/// <summary>
		/// Register the platform with the UEBuildPlatform class
		/// </summary>
		public override void RegisterBuildPlatforms(ILogger logger)
		{
			ApplePlatformSDK sdk = new(logger);

			// Register this build platform for Mac
			UEBuildPlatform.RegisterBuildPlatform(new MacPlatform(sdk, logger), logger);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Mac, UnrealPlatformGroup.Apple);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Mac, UnrealPlatformGroup.Desktop);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Mac, UnrealPlatformGroup.PosixOS);
		}
	}
}
