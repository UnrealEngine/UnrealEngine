// Copyright Epic Games, Inc. All Rights Reserved.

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

		public override string ConvertToReadableArchitecture(UnrealArch Architecture)
		{
			if (Architecture == UnrealArch.X64)
			{
				return "Intel";
			}
			if (Architecture == UnrealArch.Arm64)
			{
				return "Apple";
			}
			return base.ConvertToReadableArchitecture(Architecture);
		}

		public override UnrealArchitectures ActiveArchitectures(FileReference? ProjectFile, string? TargetName)
		{
			return GetProjectArchitectures(ProjectFile, TargetName, false, false);
		}

		public override UnrealArchitectures DistributionArchitectures(FileReference? ProjectFile, string? TargetName)
		{
			return GetProjectArchitectures(ProjectFile, TargetName, false, true);
		}

		public override UnrealArchitectures ProjectSupportedArchitectures(FileReference? ProjectFile, string? TargetName = null)
		{
			return GetProjectArchitectures(ProjectFile, TargetName, true, false);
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
					TargetRules? rules = rulesAsm.CreateTargetRules(targetName, UnrealTargetPlatform.Mac, UnrealTargetConfiguration.Development, dummyArchitectures, projectFile, null, Log.Logger, ValidationOptions: TargetRulesValidationOptions.ValidateNothing);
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

		public override void ValidateTarget(TargetRules Target)
		{
			base.ValidateTarget(Target);

				if (Target.bStaticAnalyzerIncludeGenerated)
				{
					Target.bAlwaysUseUnityForGeneratedFiles = false;
				}

			if (BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Mac)
			{
				// @todo: Temporarily disable precompiled header files when building remotely due to errors
				Target.bUsePCHFiles = false;
			}

			if (Target.StaticAllocator == StaticAllocatorType.None)
			{
				Target.StaticAllocator = StaticAllocatorType.Binned3;
			}

			Target.GlobalDefinitions.Add("GL_SILENCE_DEPRECATION=1");

			if (Target.bIWYU)
			{
				IWYUToolChain.ValidateTarget(Target);
				// IWYU always takes MacToolChain's local-SDK arguments, so the portable toolchain's module flags would be mixed in
				Target.MacPlatform.bUsePortableToolchain = false;
			}

			Target.bUsePDBFiles = Target.DebugInfo != DebugInfoMode.None && ShouldCreateDebugInfo(new ReadOnlyTargetRules(Target));
			Target.bUsePDBFiles &= Target.MacPlatform.bUseDSYMFiles;

			// we always deploy - the build machines need to be able to copy the files back, which needs the full bundle
			// (IWYU builds produce no binaries, so there is nothing to deploy)
			Target.bDeployAfterCompile = !Target.bIWYU;

			Target.bCheckSystemHeadersForModification = BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Mac;
		}

		public override AppleTargetRules GetAppleTargetRules(TargetRules Target)
		{
			return Target.MacPlatform;
		}

		public override ReadOnlyAppleTargetRules GetAppleTargetRules(ReadOnlyTargetRules Target)
		{
			return Target.MacPlatform;
		}

		/// <summary>
		/// Determines if the given name is a build product for a target.
		/// </summary>
		/// <param name="FileName">The name to check</param>
		/// <param name="NamePrefixes">Target or application names that may appear at the start of the build product name (eg. "UnrealEditor", "ShooterGameEditor")</param>
		/// <param name="NameSuffixes">Suffixes which may appear at the end of the build product name</param>
		/// <returns>True if the string matches the name of a build product, false otherwise</returns>
		public override bool IsBuildProduct(string FileName, string[] NamePrefixes, string[] NameSuffixes)
		{
			return base.IsBuildProduct(FileName, NamePrefixes, NameSuffixes)
				|| IsBuildProductName(FileName, NamePrefixes, NameSuffixes, ".a")
				|| IsBuildProductName(FileName, NamePrefixes, NameSuffixes, ".app");
		}

		/// <summary>
		/// Get the extensions to use for debug info for the given binary type
		/// </summary>
		/// <param name="Target">Rules for the target being built</param>
		/// <param name="InBinaryType"> The binary type being built</param>
		/// <returns>string[]    The debug info extensions (i.e. 'pdb')</returns>
		public override string[] GetDebugInfoExtensions(ReadOnlyTargetRules Target, UEBuildBinaryType InBinaryType)
		{
			switch (InBinaryType)
			{
				case UEBuildBinaryType.DynamicLinkLibrary:
				case UEBuildBinaryType.Executable:
					return Target.bUsePDBFiles ? [".dSYM"] : [];
				case UEBuildBinaryType.StaticLibrary:
				default:
					return [];
			}
		}

		/// <summary>
		/// Modify the rules for a newly created module, where the target is a different host platform.
		/// This is not required - but allows for hiding details of a particular platform.
		/// </summary>
		/// <param name="ModuleName">The name of the module</param>
		/// <param name="Rules">The module rules</param>
		/// <param name="Target">The target being build</param>
		public override void ModifyModuleRulesForOtherPlatform(string ModuleName, ModuleRules Rules, ReadOnlyTargetRules Target)
		{
			// don't do any target platform stuff if SDK is not available
			bool isPlatformAvailableForTarget = UEBuildPlatform.IsPlatformAvailableForTarget(Platform, Target, ignoreSDKCheck: true);
			bool isPlatformAvailableForTargetWithSDK = UEBuildPlatform.IsPlatformAvailableForTarget(Platform, Target);

			if (!isPlatformAvailableForTarget)
			{
				return;
			}

			if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Type == TargetType.Editor)
			{
				// because remote IOS building needs the new XcodeProject Settings to show up in the editor, we bring in the Mac bits that expose it
				if (ModuleName == "Engine")
				{
					Rules.DynamicallyLoadedModuleNames.Add("MacTargetPlatformSettings");
					if (isPlatformAvailableForTargetWithSDK)
					{
						Rules.DynamicallyLoadedModuleNames.AddAll("MacTargetPlatform", "MacTargetPlatformControls", "MacPlatformEditor");
					}
				}
			}
		}

		public override DirectoryReference? GetBundleDirectory(ReadOnlyTargetRules Rules, List<FileReference> OutputFiles)
		{
			if (Rules.bIsBuildingConsoleApplication)
			{
				return null;
			}
			else
			{
				return OutputFiles[0].Directory.ParentDirectory!.ParentDirectory;
			}
		}

		/// <summary>
		/// For platforms that need to output multiple files per binary (ie Android "fat" binaries)
		/// this will emit multiple paths. By default, it simply makes an array from the input
		/// </summary>
		public override List<FileReference> FinalizeBinaryPaths(FileReference BinaryName, FileReference? ProjectFile, ReadOnlyTargetRules Target)
		{
			// Xcode now builds binary outside of .app, instead Xcode will be responsible of generating .app
			List<FileReference> binaryPaths =
			[
				BinaryName
			];
			
			return binaryPaths;
		}

		/// <summary>
		/// Modify the rules for a newly created module, in a target that's being built for this platform.
		/// This is not required - but allows for hiding details of a particular platform.
		/// </summary>
		/// <param name="ModuleName">The name of the module</param>
		/// <param name="Rules">The module rules</param>
		/// <param name="Target">The target being build</param>
		public override void ModifyModuleRulesForActivePlatform(string ModuleName, ModuleRules Rules, ReadOnlyTargetRules Target)
		{
			bool buildShaderFormats = Target.bForceBuildShaderFormats;

			// Shader format modules require editor-only data
			if (!Target.bBuildRequiresCookedData && Target.bBuildWithEditorOnlyData)
			{
				if (ModuleName == "TargetPlatform")
				{
					buildShaderFormats = true;
				}
			}

			// allow standalone tools to use target platform modules, without needing Engine
			if (ModuleName == "TargetPlatform")
			{
				if (Target.bForceBuildTargetPlatforms)
				{
					Rules.DynamicallyLoadedModuleNames.Add("MacTargetPlatform");
					Rules.DynamicallyLoadedModuleNames.Add("MacTargetPlatformSettings");
					Rules.DynamicallyLoadedModuleNames.Add("MacTargetPlatformControls");
				}

				if (buildShaderFormats)
				{
					// Rules.DynamicallyLoadedModuleNames.Add("ShaderFormatD3D");
					Rules.DynamicallyLoadedModuleNames.Add("ShaderFormatOpenGL");
					Rules.DynamicallyLoadedModuleNames.Add("MetalShaderFormat");
					Rules.DynamicallyLoadedModuleNames.Add("ShaderFormatVectorVM");

					Rules.DynamicallyLoadedModuleNames.Remove("VulkanRHI");
					Rules.DynamicallyLoadedModuleNames.Add("VulkanShaderFormat");
				}
			}
		}

		/// <summary>
		/// Setup the target environment for building
		/// </summary>
		/// <param name="Target">Settings for the target being compiled</param>
		/// <param name="CompileEnvironment">The compile environment for this target</param>
		/// <param name="LinkEnvironment">The link environment for this target</param>
		public override void SetUpEnvironment(ReadOnlyTargetRules Target, CppCompileEnvironment CompileEnvironment, LinkEnvironment LinkEnvironment)
		{
			base.SetUpEnvironment(Target, CompileEnvironment, LinkEnvironment);

			CompileEnvironment.Definitions.Add("PLATFORM_MAC=1");
			CompileEnvironment.Definitions.Add("UE_PLATFORM_MAC=1");

			if (Target.MacPlatform.bEnableRayTracing && Target.Type != TargetType.Server)
			{
				CompileEnvironment.Definitions.Add("RHI_RAYTRACING=1");
			}
		}

		/// <summary>
		/// Whether this platform should create debug information or not
		/// </summary>
		/// <param name="Target">The target being built</param>
		/// <returns>true if debug info should be generated, false if not</returns>
		public override bool ShouldCreateDebugInfo(ReadOnlyTargetRules Target)
		{
			// Always generate debug symbols on the build machines.
			bool isBuildMachine = Unreal.IsBuildMachine();

			switch (Target.Configuration)
			{
				case UnrealTargetConfiguration.Development:
				case UnrealTargetConfiguration.Shipping:
				case UnrealTargetConfiguration.Test:
					return !Target.bOmitPCDebugInfoInDevelopment || isBuildMachine;
				case UnrealTargetConfiguration.DebugGame:
				case UnrealTargetConfiguration.Debug:
				default:
					return true;
			}
		}

		/// <summary>
		/// Creates a toolchain instance for the given platform.
		/// </summary>
		/// <param name="Target">The target being built</param>
		/// <returns>New toolchain instance.</returns>
		public override UEToolChain CreateToolChain(ReadOnlyTargetRules Target)
		{
			ClangToolChainOptions options = GetToolChainOptionsForSanitizers(Target);
			if (Target.bShouldCompileAsDLL)
			{
				options |= ClangToolChainOptions.OutputDylib;
			}

			MacToolChain toolChain = new(Target, options, Logger);
			if (Target.bIWYU)
			{
				return new IWYUToolChain(Target, toolChain, Logger);
			}
			return toolChain;
		}

		/// <inheritdoc/>
		public override void Deploy(TargetReceipt Receipt)
		{
			new UEDeployMac(Logger).PrepTargetForDeployment(Receipt);
		}
	}

	class MacPlatformFactory : UEBuildPlatformFactory
	{
		public override UnrealTargetPlatform TargetPlatform => UnrealTargetPlatform.Mac;

		/// <summary>
		/// Register the platform with the UEBuildPlatform class
		/// </summary>
		public override void RegisterBuildPlatforms(ILogger Logger)
		{
			ApplePlatformSDK sdk = new(Logger);

			// Register this build platform for Mac
			UEBuildPlatform.RegisterBuildPlatform(new MacPlatform(sdk, Logger), Logger);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Mac, UnrealPlatformGroup.Apple);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Mac, UnrealPlatformGroup.Desktop);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.Mac, UnrealPlatformGroup.PosixOS);
		}
	}
}
