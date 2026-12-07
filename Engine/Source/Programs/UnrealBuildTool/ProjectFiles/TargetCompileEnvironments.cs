// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Options for the global step of <see cref="TargetCompileEnvironments"/>
/// </summary>
/// <param name="MetadataCacheProject">Project of the source file metadata cache, or null for the engine cache</param>
/// <param name="SetEnvironmentVariables">Whether to set the environment variables of the toolchain</param>
/// <param name="RequireUseSharedPCHs">Whether shared PCHs are only found and created when the target rules enable bUseSharedPCHs</param>
internal record TargetGlobalEnvironmentOptions(FileReference? MetadataCacheProject, bool SetEnvironmentVariables, bool RequireUseSharedPCHs)
{
	/// <summary>
	/// Options of project file generation
	/// </summary>
	/// <param name="target">The target to create the environment for</param>
	/// <returns>Options with the project of the target and no shared PCH gate</returns>
	public static TargetGlobalEnvironmentOptions ForProjectFiles(UEBuildTarget target) => new(target.ProjectFile, false, false);

	/// <summary>
	/// Options of QueryMode TargetDetails
	/// </summary>
	public static TargetGlobalEnvironmentOptions TargetDetails { get; } = new(null, true, true);
}

/// <summary>
/// Global compile environment of a target and the toolchain it was set up with
/// </summary>
/// <param name="CompileEnvironment">The global compile environment</param>
/// <param name="ToolChain">The toolchain of the target</param>
internal record TargetGlobalEnvironment(CppCompileEnvironment CompileEnvironment, UEToolChain ToolChain);

/// <summary>
/// Options for the module step of <see cref="TargetCompileEnvironments"/>
/// </summary>
/// <param name="Filter">Returns whether a module of a binary gets a compile environment</param>
/// <param name="Progress">Called once for every C++ module of every binary, including modules the filter rejects</param>
internal record TargetModuleEnvironmentOptions(Func<UEBuildBinary, UEBuildModuleCPP, bool> Filter, System.Action? Progress = null)
{
	/// <summary>
	/// Options of QueryMode TargetDetails, which accept a module only in the binary that owns it
	/// </summary>
	public static TargetModuleEnvironmentOptions TargetDetails { get; } = new((binary, module) => module.Binary == binary);
}

/// <summary>
/// Compile environment of one module of a binary
/// </summary>
/// <param name="Binary">The binary that lists the module</param>
/// <param name="Module">The module</param>
/// <param name="CompileEnvironment">The IntelliSense compile environment of the module</param>
internal record TargetModuleEnvironment(UEBuildBinary Binary, UEBuildModuleCPP Module, CppCompileEnvironment CompileEnvironment);

/// <summary>
/// Creates the compile environments of a created target for IntelliSense
/// </summary>
internal static class TargetCompileEnvironments
{
	/// <summary>
	/// Creates the global compile environment and the toolchain of a target, with its shared PCH instances
	/// </summary>
	/// <param name="target">The created target</param>
	/// <param name="builder">Builder for the shared PCH files, or null to use a new one</param>
	/// <param name="options">Options of the caller</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>The global compile environment and the toolchain</returns>
	public static TargetGlobalEnvironment CreateGlobalEnvironment(UEBuildTarget target, NullActionGraphBuilder? builder, TargetGlobalEnvironmentOptions options, ILogger logger)
	{
		CppConfiguration cppConfiguration = UEBuildTarget.GetCppConfiguration(target.Configuration);
		SourceFileMetadataCache metadataCache = SourceFileMetadataCache.CreateHierarchy(options.MetadataCacheProject, logger);

		CppCompileEnvironment globalCompileEnvironment = new(target.Platform, cppConfiguration, target.Architectures, metadataCache);
		LinkEnvironment globalLinkEnvironment = new(globalCompileEnvironment.Platform, globalCompileEnvironment.Configuration, globalCompileEnvironment.Architectures);

		UEToolChain toolChain = target.CreateToolchain(target.Platform, logger);
		if (options.SetEnvironmentVariables)
		{
			toolChain.SetEnvironmentVariables();
		}
		target.SetupGlobalEnvironment(toolChain, globalCompileEnvironment, globalLinkEnvironment);

		if (ShouldCreateSharedPCHs(target.Rules, options))
		{
			target.FindSharedPCHs(target.Binaries, globalCompileEnvironment, logger);
			UEBuildTarget.CreateSharedPCHInstances(target.Rules, toolChain, target.Binaries, globalCompileEnvironment, builder ?? new NullActionGraphBuilder(logger), logger);
		}

		return new(globalCompileEnvironment, toolChain);
	}

	/// <summary>
	/// Whether the global step finds and creates the shared PCHs of a target
	/// </summary>
	/// <param name="rules">Rules of the target</param>
	/// <param name="options">Options of the caller</param>
	/// <returns>True if the shared PCHs are found and created</returns>
	public static bool ShouldCreateSharedPCHs(ReadOnlyTargetRules rules, TargetGlobalEnvironmentOptions options) => !options.RequireUseSharedPCHs || rules.bUseSharedPCHs;

	/// <summary>
	/// Creates the IntelliSense compile environments of the modules of a target
	/// </summary>
	/// <param name="target">The created target</param>
	/// <param name="globalCompileEnvironment">The global compile environment of the target</param>
	/// <param name="builder">Builder for the definition and PCH wrapper files, or null to use a new one for each module</param>
	/// <param name="options">Options of the caller</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>The module environments in binary order, then module order within the binary</returns>
	public static List<TargetModuleEnvironment> CreateModuleEnvironments(UEBuildTarget target, CppCompileEnvironment globalCompileEnvironment, NullActionGraphBuilder? builder, TargetModuleEnvironmentOptions options, ILogger logger)
	{
		List<(UEBuildBinary Binary, UEBuildModuleCPP Module, Lazy<CppCompileEnvironment> BinaryEnvironment)> items = [];
		foreach (UEBuildBinary binary in target.Binaries)
		{
			Lazy<CppCompileEnvironment> binaryEnvironment = new(() => binary.CreateBinaryCompileEnvironment(globalCompileEnvironment));
			items.AddRange(binary.Modules.OfType<UEBuildModuleCPP>().Select(module => (binary, module, binaryEnvironment)));
		}

		CppCompileEnvironment?[] moduleEnvironments = new CppCompileEnvironment?[items.Count];
		Parallel2.For(0, items.Count, index =>
		{
			(UEBuildBinary binary, UEBuildModuleCPP module, Lazy<CppCompileEnvironment> binaryEnvironment) = items[index];
			if (options.Filter(binary, module))
			{
				moduleEnvironments[index] = module.CreateCompileEnvironmentForIntellisense(target.Rules, binaryEnvironment.Value, logger, builder);
			}
			options.Progress?.Invoke();
		});

		List<TargetModuleEnvironment> result = [];
		for (int index = 0; index < items.Count; index++)
		{
			if (moduleEnvironments[index] is CppCompileEnvironment moduleEnvironment)
			{
				result.Add(new(items[index].Binary, items[index].Module, moduleEnvironment));
			}
		}
		return result;
	}

	/// <summary>
	/// Creates the TargetDetails compile settings of a module
	/// </summary>
	/// <param name="moduleCompileEnvironment">The module environment; its PCH include is added first to its forced includes</param>
	/// <param name="toolChain">The toolchain of the target</param>
	/// <param name="windowsSdkVersion">The Windows SDK version of the target rules</param>
	/// <returns>The compile settings</returns>
	public static TargetIntellisenseInfo.CompileSettings CreateCompileSettings(CppCompileEnvironment moduleCompileEnvironment, UEToolChain toolChain, string? windowsSdkVersion)
	{
		if (moduleCompileEnvironment.PrecompiledHeaderAction == PrecompiledHeaderAction.Include)
		{
			FileReference precompiledHeaderIncludeFilename = moduleCompileEnvironment.PrecompiledHeaderIncludeFilename ?? throw new BuildException("Compile environment includes a precompiled header but has no precompiled header file name");
			moduleCompileEnvironment.ForceIncludeFiles.Insert(0, FileItem.GetItemByFileReference(precompiledHeaderIncludeFilename));
		}

		// Remove include paths and definitions from an environment used to get the command line args
		CppCompileEnvironment moduleCompileEnvironmentForArgs = new(moduleCompileEnvironment);
		moduleCompileEnvironmentForArgs.SystemIncludePaths.Clear();
		moduleCompileEnvironmentForArgs.UserIncludePaths.Clear();
		moduleCompileEnvironmentForArgs.Definitions.Clear();

		TargetIntellisenseInfo.CompileSettings settings = new();
		settings.IncludePaths.AddRange(moduleCompileEnvironment.UserIncludePaths.Select(x => x.ToString()));
		settings.IncludePaths.AddRange(moduleCompileEnvironment.SystemIncludePaths.Select(x => x.ToString()));
		if (toolChain is VCToolChain vcToolChain)
		{
			settings.IncludePaths.AddRange(vcToolChain.GetVCIncludePaths().Select(x => x.ToString()));
		}
		settings.Defines = moduleCompileEnvironment.Definitions;
		settings.Standard = moduleCompileEnvironment.CppStandard.ToString();
		settings.ForcedIncludes = [.. moduleCompileEnvironment.ForceIncludeFiles.Select(x => x.ToString())];
		settings.CompilerPath = toolChain.GetCppCompilerPath()?.ToString();
		settings.CompilerArgs = [.. toolChain.GetGlobalCommandLineArgs(moduleCompileEnvironmentForArgs)];
		settings.CompilerAdditionalArgs.Add("c", [.. toolChain.GetCCommandLineArgs(moduleCompileEnvironmentForArgs)]);
		settings.CompilerAdditionalArgs.Add("cpp", [.. toolChain.GetCPPCommandLineArgs(moduleCompileEnvironmentForArgs)]);
		settings.WindowsSdkVersion = windowsSdkVersion;
		return settings;
	}
}
