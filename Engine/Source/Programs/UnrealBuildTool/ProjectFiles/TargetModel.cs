// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool;

/// <summary>
/// Identifies a target of project file generation by every value that its caller passes to the target descriptor and to <see cref="UEBuildTarget.Create(TargetDescriptor, bool, bool, bool, UnrealIntermediateEnvironment, ILogger)"/>
/// </summary>
/// <param name="ProjectFile">The project file of the target, or null for an engine target</param>
/// <param name="TargetName">The name of the target</param>
/// <param name="Platform">The platform of the target</param>
/// <param name="Configuration">The configuration of the target</param>
/// <param name="Architectures">The architectures of the target</param>
/// <param name="Arguments">The command-line arguments of the target descriptor</param>
/// <param name="UsedArgumentIndices">The indices of the arguments that are marked as used before the descriptor applies them</param>
/// <param name="DescriptorIntermediateEnvironment">The intermediate environment set on the descriptor, or null for the value that the descriptor computes from the arguments</param>
/// <param name="RulesIntermediateEnvironment">The intermediate environment passed to UEBuildTarget.Create</param>
/// <param name="SkipRulesCompile">Whether UEBuildTarget.Create skips the rules compile</param>
/// <param name="UsePrecompiled">Whether UEBuildTarget.Create uses precompiled engine modules</param>
/// <param name="GenerationContext">The project generation context of the descriptor</param>
internal sealed record TargetKey(FileReference? ProjectFile, string TargetName, UnrealTargetPlatform Platform, UnrealTargetConfiguration Configuration, UnrealArchitectures Architectures, IReadOnlyList<string> Arguments, IReadOnlyList<int> UsedArgumentIndices, UnrealIntermediateEnvironment? DescriptorIntermediateEnvironment, UnrealIntermediateEnvironment RulesIntermediateEnvironment, bool SkipRulesCompile, bool UsePrecompiled, ProjectGenerationContext? GenerationContext)
{
	/// <inheritdoc/>
	public bool Equals(TargetKey? other)
	{
		return other is not null && ProjectFile == other.ProjectFile && String.Equals(TargetName, other.TargetName, StringComparison.Ordinal) && Platform == other.Platform && Configuration == other.Configuration && String.Equals(Architectures.ToString(), other.Architectures.ToString(), StringComparison.Ordinal) && Arguments.SequenceEqual(other.Arguments, StringComparer.Ordinal) && UsedArgumentIndices.SequenceEqual(other.UsedArgumentIndices) && DescriptorIntermediateEnvironment == other.DescriptorIntermediateEnvironment && RulesIntermediateEnvironment == other.RulesIntermediateEnvironment && SkipRulesCompile == other.SkipRulesCompile && UsePrecompiled == other.UsePrecompiled && GenerationContext == other.GenerationContext;
	}

	/// <inheritdoc/>
	public override int GetHashCode()
	{
		HashCode hashCode = new();
		hashCode.Add(ProjectFile);
		hashCode.Add(TargetName, StringComparer.Ordinal);
		hashCode.Add(Platform);
		hashCode.Add(Configuration);
		hashCode.Add(Architectures.ToString(), StringComparer.Ordinal);
		hashCode.Add(Arguments.Count);
		foreach (string argument in Arguments)
		{
			hashCode.Add(argument, StringComparer.Ordinal);
		}
		foreach (int usedArgumentIndex in UsedArgumentIndices)
		{
			hashCode.Add(usedArgumentIndex);
		}
		hashCode.Add(DescriptorIntermediateEnvironment);
		hashCode.Add(RulesIntermediateEnvironment);
		hashCode.Add(SkipRulesCompile);
		hashCode.Add(UsePrecompiled);
		hashCode.Add(GenerationContext);
		return hashCode.ToHashCode();
	}

	/// <summary>
	/// Creates the target descriptor that the caller of the key creates today
	/// </summary>
	/// <returns>A new descriptor, with new arguments that carry the used marks of the key</returns>
	public TargetDescriptor CreateDescriptor()
	{
		CommandLineArguments arguments = new([.. Arguments]);
		foreach (int usedArgumentIndex in UsedArgumentIndices)
		{
			arguments.MarkAsUsed(usedArgumentIndex);
		}

		TargetDescriptor descriptor = new(ProjectFile, TargetName, Platform, Configuration, Architectures, arguments);
		if (DescriptorIntermediateEnvironment.HasValue)
		{
			descriptor.IntermediateEnvironment = DescriptorIntermediateEnvironment.Value;
		}
		descriptor.GenerationContext = GenerationContext;
		return descriptor;
	}
}

/// <summary>
/// One target that a <see cref="ProjectTargetPipeline"/> run created, and its facts, valid while the consumers of its key run.
/// Each fact is computed at most once and can be read from any thread. Consumers do not write into the target, its modules or any environment they receive.
/// </summary>
internal sealed class TargetModel
{
	/// <summary>
	/// The key of the target
	/// </summary>
	public TargetKey Key { get; }

	/// <summary>
	/// The created target
	/// </summary>
	public UEBuildTarget Target { get; }

	/// <summary>
	/// The binaries of the target
	/// </summary>
	public IReadOnlyList<UEBuildBinary> Binaries => Target.Binaries;

	/// <summary>
	/// The plugins of the target, or an empty list if it has none
	/// </summary>
	public IReadOnlyList<UEBuildPlugin> Plugins => Target.BuildPlugins ?? [];

	/// <summary>
	/// The global compile environment: the cached environment of the key if the pipeline finds one, or else the environment of the global step
	/// </summary>
	public CppCompileEnvironment GlobalEnvironment => _globalEnvironment.Value;

	/// <summary>
	/// The toolchain of the global step, which runs it if the global environment came from the cache
	/// </summary>
	public UEToolChain ToolChain => _globalStep.Value.ToolChain;

	private readonly Lazy<TargetGlobalEnvironment> _globalStep;
	private readonly Lazy<CppCompileEnvironment> _globalEnvironment;
	private readonly Dictionary<TargetModuleEnvironment, Lazy<ToolchainDefines>> _toolchainDefines = new(ReferenceEqualityComparer.Instance);
	private readonly NullActionGraphBuilder _builder;
	private readonly ILogger _logger;

	/// <summary>
	/// Creates the model of a created target
	/// </summary>
	/// <param name="key">The key of the target</param>
	/// <param name="target">The created target</param>
	/// <param name="createGlobalEnvironment">Runs the global step of a target</param>
	/// <param name="findCachedGlobalEnvironment">Returns the cached global environment of a key, or null</param>
	/// <param name="builder">The builder of the run</param>
	/// <param name="logger">Logger for output</param>
	internal TargetModel(TargetKey key, UEBuildTarget target, Func<UEBuildTarget, NullActionGraphBuilder, ILogger, TargetGlobalEnvironment> createGlobalEnvironment, Func<TargetKey, CppCompileEnvironment?>? findCachedGlobalEnvironment, NullActionGraphBuilder builder, ILogger logger)
	{
		Key = key;
		Target = target;
		_builder = builder;
		_logger = logger;
		_globalStep = new(() => createGlobalEnvironment(target, builder, logger), LazyThreadSafetyMode.ExecutionAndPublication);
		_globalEnvironment = new(() => findCachedGlobalEnvironment?.Invoke(key) ?? _globalStep.Value.CompileEnvironment, LazyThreadSafetyMode.ExecutionAndPublication);
	}

	/// <summary>
	/// Gets the preprocessor definitions and undefinitions that the toolchain adds to the compiler arguments of a module
	/// </summary>
	/// <param name="moduleEnvironment">A module environment that this model created</param>
	/// <returns>The definitions and undefinitions of the module</returns>
	public ToolchainDefines GetToolchainDefines(TargetModuleEnvironment moduleEnvironment)
	{
		if (!_toolchainDefines.TryGetValue(moduleEnvironment, out Lazy<ToolchainDefines>? toolchainDefines))
		{
			throw new ArgumentException($"The module environment of {moduleEnvironment.Module.Name} was not created by the model of {Key.TargetName}", nameof(moduleEnvironment));
		}
		return toolchainDefines.Value;
	}

	/// <summary>
	/// Creates the module environments of the target. The pipeline calls this once, before the first consumer of the key
	/// </summary>
	/// <param name="filter">Returns whether a module of a binary gets an environment</param>
	/// <param name="progress">Called once for every C++ module of every binary</param>
	/// <returns>The module environments in binary order, then module order within the binary</returns>
	internal IReadOnlyList<TargetModuleEnvironment> CreateModuleEnvironments(Func<UEBuildBinary, UEBuildModuleCPP, bool> filter, System.Action? progress)
	{
		List<TargetModuleEnvironment> moduleEnvironments = TargetCompileEnvironments.CreateModuleEnvironments(Target, GlobalEnvironment, _builder, new TargetModuleEnvironmentOptions(filter, progress), _logger);
		foreach (TargetModuleEnvironment moduleEnvironment in moduleEnvironments)
		{
			_toolchainDefines.Add(moduleEnvironment, new(() => TargetCompileEnvironments.CreateToolchainDefines(moduleEnvironment.CompileEnvironment, ToolChain), LazyThreadSafetyMode.ExecutionAndPublication));
		}
		return moduleEnvironments;
	}
}
