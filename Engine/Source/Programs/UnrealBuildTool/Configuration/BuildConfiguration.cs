// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Global settings for building. Should not contain any target-specific settings.
	/// </summary>
	internal sealed class BuildConfiguration
	{
		/// <summary>
		/// Whether to ignore import library files that are out of date when building targets. Set this to true to improve iteration time.
		/// By default, we do not bother re-linking targets if only a dependent .lib has changed, as chances are that
		/// the import library was not actually different unless a dependent header file of this target was also changed,
		/// in which case the target would automatically be rebuilt.
		/// </summary>
		[XmlConfigFile(Name = "bIgnoreOutdatedImportLibraries")]
		public bool IgnoreOutdatedImportLibraries { get; set; } = true;

		/// <summary>
		/// Use existing static libraries for all engine modules in this target.
		/// </summary>
		[CommandLine("-UsePrecompiled")]
		public bool UsePrecompiled { get; set; } = false;

		/// <summary>
		/// Priority order for remote executors (XGE, SNDBS, FASTBuild, UBA)
		/// </summary>
		[XmlConfigFile]
		public string[] RemoteExecutorPriority { get; set; } = [XGE.ExecutorName, SNDBS.ExecutorName, FASTBuild.ExecutorName, UBAExecutor.ExecutorName];

		/// <summary>
		/// Whether the UnrealBuildAccelerator executor will be used.
		/// </summary>
		[XmlConfigFile(Name = "bAllowUBAExecutor")]
		[CommandLine("-UBA", Value = "true")]
		[CommandLine("-NoUBA", Value = "false")]
		public bool AllowUBA { get; set; } = true;

		/// <summary>
		/// Whether XGE may be used if available, default is true.
		/// </summary>
		[XmlConfigFile(Name = "bAllowXGE")]
		[CommandLine("-NoXGE", Value = "false")]
		public bool AllowXGE { get; set; } = true;

		/// <summary>
		/// Whether FASTBuild may be used if available, default is true.
		/// </summary>
		[XmlConfigFile(Name = "bAllowFASTBuild")]
		[CommandLine("-NoFASTBuild", Value = "false")]
		public bool AllowFASTBuild { get; set; } = true;

		/// <summary>
		/// Whether SN-DBS may be used if available, default is true.
		/// </summary>
		[XmlConfigFile(Name = "bAllowSNDBS")]
		[CommandLine("-NoSNDBS", Value = "false")]
		public bool AllowSNDBS { get; set; } = true;

		/// <summary>
		/// Number of actions that can be executed in parallel. If 0 then code will pick a default based
		/// on the number of cores and memory available. Applies to UBA executor.
		/// </summary>
		[XmlConfigFile]
		[CommandLine("-MaxParallelActions")]
		public int MaxParallelActions { get; set; } = 0;

		/// <summary>
		/// Consider logical cores when determining how many total cpu cores are available.
		/// </summary>
		[XmlConfigFile(Name = "bAllCores")]
		[CommandLine("-AllCores")]
		public bool AllCores { get; set; } = false;

		/// <summary>
		/// If true, force header regeneration. Intended for the build machine.
		/// </summary>
		[CommandLine("-ForceHeaderGeneration")]
		[XmlConfigFile(Category = "UEBuildConfiguration", Name = "bForceHeaderGeneration")]
		public bool ForceHeaderGeneration { get; set; } = false;

		/// <summary>
		/// If true, enable the UHT input cache for both reading and writing
		/// </summary>
		[CommandLine("-EnableUHTInputCache")]
		[XmlConfigFile(Category = "UEBuildConfiguration", Name = "bEnableUHTInputCache")]
		public bool EnableUHTInputCache { get; set; } = false;

		/// <summary>
		/// If true, enable the UHT output hash cache used to skip reading unchanged generated files back for comparison
		/// </summary>
		[CommandLine("-NoUHTOutputCache", Value = "false")]
		[XmlConfigFile(Category = "UEBuildConfiguration", Name = "bEnableUHTOutputCache")]
		public bool EnableUHTOutputCache { get; set; } = false;

		/// <summary>
		/// If true, fail if any of the generated header files is out of date.
		/// </summary>
		[CommandLine("-FailIfGeneratedCodeChanges")]
		[XmlConfigFile(Category = "UEBuildConfiguration", Name = "bFailIfGeneratedCodeChanges")]
		public bool FailIfGeneratedCodeChanges { get; set; } = false;

		/// <summary>
		/// True if hot-reload from IDE is allowed.
		/// </summary>
		[CommandLine("-NoHotReloadFromIDE", Value = "false")]
		[XmlConfigFile(Category = "UEBuildConfiguration", Name = "bAllowHotReloadFromIDE")]
		public bool AllowHotReloadFromIDE { get; set; } = true;

		/// <summary>
		/// Whether to skip compiling rules assemblies and just assume they are valid
		/// </summary>
		[CommandLine("-SkipRulesCompile")]
		public bool SkipRulesCompile { get; set; } = false;

		/// <summary>
		/// Whether to force compiling rules assemblies, regardless of whether they are valid
		/// </summary>
		[CommandLine("-ForceRulesCompile")]
		public bool ForceRulesCompile { get; set; } = false;

		/// <summary>
		/// Maximum recommended root path length.
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform")]
		public int MaxRootPathLength { get; set; } = 50;

		/// <summary>
		/// Maximum length of a path relative to the root directory. Used on Windows to ensure paths are portable between machines.
		/// </summary>
		[XmlConfigFile(Category = "WindowsPlatform")]
		public int MaxNestedPathLength { get; set; } = 200;

		/// <summary>
		/// When single file targets are specified, via -File=, -SingleFile=, or -FileList=
		/// If this option is set, no error will be produced if the source file is not included in the target.
		/// Additionally, if any file or file list is specified, the target will not be built if none of the specified files are part of that target,
		/// including the case where a file specified via -FileList= is empty.
		/// </summary>
		[CommandLine("-IgnoreInvalidFiles")]
		public bool IgnoreInvalidFiles { get; set; } = false;

		/// <summary>
		/// Instruct the executor to write compact output e.g. only errors, if supported by the executor.
		/// This field is used to hold the value when specified from the command line or XML
		/// </summary>
		[XmlConfigFile(Name = "bCompactOutput")]
		[CommandLine("-CompactOutput")]
		public bool CompactOutputCommandLine { get; set; } = false;

		/// <summary>
		/// Instruct the executor to write compact output e.g. only errors, if supported by the executor,
		/// and only if output is not being redirected e.g. during a build from within Visual Studio
		/// </summary>
		public bool CompactOutput => CompactOutputCommandLine && !Console.IsOutputRedirected;

		/// <summary>
		/// Whether to unify C++ code into larger files for faster compilation.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bUseUnityBuild")]
		public bool UseUnityBuild { get; set; } = true;

		/// <summary>
		/// Whether to force C++ source files to be combined into larger files for faster compilation.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bForceUnityBuild")]
		public bool ForceUnityBuild { get; set; } = false;

		/// <summary>
		/// Whether to generate target makefiles in parallel.
		/// </summary>
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bParallelMakefileGeneration")]
		public bool ParallelMakefileGeneration { get; set; } = true;

		/// <summary>
		/// Intermediate environment. Determines if the intermediates end up in a different folder than normal.
		/// </summary>
		public UnrealIntermediateEnvironment? IntermediateEnvironment
		{
			get
			{
				if (ForceUnityBuild)
				{
					return UnrealIntermediateEnvironment.Default;
				}
				if (!UseUnityBuild)
				{
					return UnrealIntermediateEnvironment.NonUnity;
				}
				return null;
			}
		}
	}
}
