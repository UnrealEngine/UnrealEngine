// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Runtime.ExceptionServices;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool;

/// <summary>
/// Module environments of one IntelliSense request and the project file that receives them
/// </summary>
/// <param name="ProjectFile">The project file of the request</param>
/// <param name="Modules">The module environments that the filter of the request accepted, in binary then module order</param>
internal sealed record IntelliSenseTargetModules(ProjectFile ProjectFile, IReadOnlyList<TargetModuleEnvironment> Modules)
{
	/// <summary>
	/// The toolchain defines of each module environment, in the order of <see cref="Modules"/>, or empty when the producer has none
	/// </summary>
	public IReadOnlyList<ToolchainDefines> ToolchainDefines { get; init; } = [];
}

/// <summary>
/// Creates the IntelliSense requests of a <see cref="ProjectTargetPipeline"/> run and adds the module environments of their results to the project files
/// </summary>
internal static class IntelliSenseMergeConsumer
{
	/// <summary>
	/// Creates the key of the Development target of a project target for IntelliSense
	/// </summary>
	/// <param name="target">The project target</param>
	/// <param name="platform">The platform of the target</param>
	/// <param name="arguments">The command-line arguments, which follow -precompile unless the target is a program</param>
	/// <param name="usePrecompiled">Whether the target uses precompiled engine modules</param>
	/// <param name="generationContext">The project generation context of the descriptor</param>
	/// <returns>The key</returns>
	public static TargetKey CreateKey(ProjectTarget target, UnrealTargetPlatform platform, IReadOnlyList<string> arguments, bool usePrecompiled, ProjectGenerationContext generationContext)
	{
		List<string> keyArguments = new(arguments.Count + 1);
		if (target.TargetRules?.Type != TargetType.Program)
		{
			keyArguments.Add("-precompile");
		}
		keyArguments.AddRange(arguments);

		UnrealArchitectures architectures = UnrealArchitectureConfig.ForPlatform(platform).ActiveArchitectures(target.UnrealProjectFilePath, target.Name);
		return new(target.UnrealProjectFilePath, target.Name, platform, UnrealTargetConfiguration.Development, architectures, keyArguments, [], UnrealIntermediateEnvironment.GenerateProjectFiles, UnrealIntermediateEnvironment.GenerateProjectFiles, true, usePrecompiled, generationContext);
	}

	/// <summary>
	/// Creates the request of a project file for a target
	/// </summary>
	/// <param name="projectFile">The project file that receives the module environments</param>
	/// <param name="key">The key of the target</param>
	/// <param name="moduleToProjectFile">Maps the rules file of a module to the project file that owns the module, or null to request no module environments</param>
	/// <param name="addTarget">Called with the target and the accepted module environments before the consumer returns</param>
	/// <returns>A request whose filter accepts the modules that the map gives to the project file</returns>
	public static ProjectTargetRequest<IntelliSenseTargetModules> CreateRequest(ProjectFile projectFile, TargetKey key, IReadOnlyDictionary<FileReference, ProjectFile>? moduleToProjectFile, Action<TargetModel, IReadOnlyList<TargetModuleEnvironment>> addTarget)
	{
		return new(key, CreateModuleFilter(projectFile, moduleToProjectFile), (model, modules) =>
		{
			addTarget(model, modules);
			return new IntelliSenseTargetModules(projectFile, modules) { ToolchainDefines = [.. modules.Select(model.GetToolchainDefines)] };
		});
	}

	/// <summary>
	/// Creates the request of an IntelliSense combination, which gives the module environments to the combination and none to <see cref="Merge"/>
	/// </summary>
	/// <param name="combination">The combination</param>
	/// <param name="moduleToProjectFile">Maps the rules file of a module to the project file that owns the module, or null to request no module environments</param>
	/// <param name="onRead">Called after the combination has read the module environments</param>
	/// <returns>The request</returns>
	public static ProjectTargetRequest<IntelliSenseTargetModules> CreateCombinationRequest(IntelliSenseCombinationRequest combination, IReadOnlyDictionary<FileReference, ProjectFile>? moduleToProjectFile, System.Action onRead)
	{
		return new(combination.Key, CreateModuleFilter(combination.ProjectFile, moduleToProjectFile), (model, modules) =>
		{
			combination.Read(model, modules);
			onRead();
			return new IntelliSenseTargetModules(combination.ProjectFile, []);
		});
	}

	/// <summary>
	/// Restricts the module filter of a request to the modules of a set of rules files
	/// </summary>
	/// <param name="request">The request</param>
	/// <param name="rulesFiles">The rules files of the modules that the filter may accept. The set must not change while a pipeline runs the request</param>
	/// <returns>The request itself when it has no module filter, otherwise a copy whose filter accepts a module when its rules file is in the set and the filter of the request accepts it</returns>
	public static ProjectTargetRequest<IntelliSenseTargetModules> WithModuleClosure(ProjectTargetRequest<IntelliSenseTargetModules> request, IReadOnlySet<FileReference> rulesFiles)
	{
		if (request.ModuleFilter == null)
		{
			return request;
		}
		Func<TargetModel, Func<UEBuildBinary, UEBuildModuleCPP, bool>> createFilter = request.ModuleFilter;
		return request with
		{
			ModuleFilter = model =>
			{
				Func<UEBuildBinary, UEBuildModuleCPP, bool> filter = createFilter(model);
				return (binary, module) => rulesFiles.Contains(module.RulesFile) && filter(binary, module);
			}
		};
	}

	/// <summary>
	/// Creates the module filter of the requests of a project file
	/// </summary>
	/// <param name="projectFile">The project file</param>
	/// <param name="moduleToProjectFile">Maps the rules file of a module to the project file that owns the module, or null</param>
	/// <returns>A filter that accepts the modules whose rules file maps to the project file, or null when there is no map</returns>
	private static Func<TargetModel, Func<UEBuildBinary, UEBuildModuleCPP, bool>>? CreateModuleFilter(ProjectFile projectFile, IReadOnlyDictionary<FileReference, ProjectFile>? moduleToProjectFile)
	{
		if (moduleToProjectFile == null)
		{
			return null;
		}
		return model => (binary, module) => moduleToProjectFile.TryGetValue(module.RulesFile, out ProjectFile? owner) && owner == projectFile;
	}

	/// <summary>
	/// Logs a warning for each failed target creation, rethrows the first other failure, and adds the module environments of the successful results to their project files
	/// </summary>
	/// <param name="results">The results of a pipeline run, in request order</param>
	/// <param name="logger">Logger for output</param>
	public static void Merge(IReadOnlyList<ProjectTargetResult<IntelliSenseTargetModules>> results, ILogger logger)
	{
		foreach (ProjectTargetResult<IntelliSenseTargetModules> result in results)
		{
			if (result.CreateException != null)
			{
				logger.LogWarning("Exception while creating build target for {Target}: {Ex}", result.Request.Key.TargetName, result.CreateException.ToString());
			}
		}

		foreach (ProjectTargetResult<IntelliSenseTargetModules> result in results)
		{
			if (result.ConsumerException != null)
			{
				ExceptionDispatchInfo.Capture(result.ConsumerException).Throw();
			}
		}

		List<(ProjectFile ProjectFile, List<(UEBuildModuleCPP, CppCompileEnvironment, ToolchainDefines?)> Modules)> groups = [];
		Dictionary<ProjectFile, int> projectFileToGroup = new(ReferenceEqualityComparer.Instance);
		foreach (ProjectTargetResult<IntelliSenseTargetModules> result in results)
		{
			if (result.Value is IntelliSenseTargetModules value)
			{
				if (!projectFileToGroup.TryGetValue(value.ProjectFile, out int groupIndex))
				{
					groupIndex = groups.Count;
					projectFileToGroup.Add(value.ProjectFile, groupIndex);
					groups.Add((value.ProjectFile, []));
				}
				groups[groupIndex].Modules.AddRange(value.Modules.Select((x, index) => (x.Module, x.CompileEnvironment, value.ToolchainDefines.Count > 0 ? value.ToolchainDefines[index] : null)));
			}
		}

		Parallel2.ForEach(groups, group =>
		{
			// We have to sort this array because there are multiple .build.cs that shares same Source folder (WireInterface among others)
			// And the source files end up under different module if this list is not sorted.
			(UEBuildModuleCPP, CppCompileEnvironment, ToolchainDefines?)[] moduleAndEnv = [.. group.Modules];
			Array.Sort(moduleAndEnv, static (a, b) => a.Item1.IntermediateDirectory.CompareTo(b.Item1.IntermediateDirectory));
			foreach ((UEBuildModuleCPP module, CppCompileEnvironment compileEnv, _) in moduleAndEnv)
			{
				group.ProjectFile.AddModuleForIntelliSense(module, compileEnv);
			}
			foreach ((UEBuildModuleCPP module, _, ToolchainDefines? toolchainDefines) in moduleAndEnv)
			{
				if (toolchainDefines != null)
				{
					group.ProjectFile.AddToolchainDefinesForIntelliSense(module, toolchainDefines);
				}
			}
		});
	}
}
