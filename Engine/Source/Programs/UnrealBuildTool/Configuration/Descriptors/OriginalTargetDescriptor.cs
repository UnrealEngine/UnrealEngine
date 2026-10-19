// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Immutable;
using System.Runtime.InteropServices;
using System.Text.Json.Serialization;
using EpicGames.Core;

namespace UnrealBuildTool;

/// <summary>
/// A target descriptor that is read-only and suitable for serialization and equality comparison.
/// This should be kept up-to-date with <inheritdoc cref="TargetDescriptor"/>.
/// "Original" because it stores the state of the descriptor when it was created.
/// </summary>
internal record class OriginalTargetDescriptor
{
	/// <inheritdoc cref="TargetDescriptor.ProjectFile"/>
	public FileReference? ProjectFile { get; init; }

	/// <inheritdoc cref="TargetDescriptor.Name"/>
	public required string Name { get; init; }

	/// <inheritdoc cref="TargetDescriptor.Platform"/>
	public UnrealTargetPlatform Platform { get; init; }

	/// <inheritdoc cref="TargetDescriptor.Configuration"/>
	public UnrealTargetConfiguration Configuration { get; init; }

	/// <inheritdoc cref="TargetDescriptor.Architectures"/>
	public required UnrealArchitectures Architectures { get; init; }

	/// <inheritdoc cref="TargetDescriptor.AdditionalArguments"/>
	public required CommandLineArguments AdditionalArguments { get; init; }

	/// <inheritdoc cref="TargetDescriptor.IsTestsTarget"/>
	public bool IsTestsTarget { get; init; }

	/// <inheritdoc cref="TargetDescriptor.ForeignPlugin"/>
	public FileReference? ForeignPlugin { get; init; }

	/// <inheritdoc cref="TargetDescriptor.BuildPluginAsLocal"/>
	public bool bBuildPluginAsLocal { get; init; }

	/// <inheritdoc cref="TargetDescriptor.BuildDependantPlugins"/>
	public bool bBuildDependantPlugins { get; init; }

	/// <inheritdoc cref="TargetDescriptor.OnlyModuleNames"/>
	public required ImmutableHashSet<string> OnlyModuleNames { get; init; }

	/// <inheritdoc cref="TargetDescriptor.FileLists"/>
	public ImmutableArray<FileReference> FileLists { get; init; }

	/// <inheritdoc cref="TargetDescriptor.SpecificFilesToCompile"/>
	public ImmutableArray<FileReference> SpecificFilesToCompile { get; init; }

	/// <inheritdoc cref="TargetDescriptor.RelativePathsToSpecificFilesToCompile"/>
	public ImmutableArray<string> RelativePathsToSpecificFilesToCompile { get; init; }

	/// <inheritdoc cref="TargetDescriptor.WorkingDir"/>
	public string? WorkingDir { get; init; }

	/// <inheritdoc cref="TargetDescriptor.SingleFileBuildDependents"/>
	public bool bSingleFileBuildDependents { get; init; }

	/// <inheritdoc cref="TargetDescriptor.HotReloadMode"/>
	public HotReloadMode HotReloadMode { get; set; }

	/// <inheritdoc cref="TargetDescriptor.HotReloadModuleNameToSuffix"/>
	public required ImmutableDictionary<string, int> HotReloadModuleNameToSuffix { get; init; }

	/// <inheritdoc cref="TargetDescriptor.LiveCodingModules"/>
	public FileReference? LiveCodingModules { get; init; }

	/// <inheritdoc cref="TargetDescriptor.LiveCodingManifest"/>
	public FileReference? LiveCodingManifest { get; init; }

	/// <inheritdoc cref="TargetDescriptor.LiveCodingLimit"/>
	public uint LiveCodingLimit { get; init; }

	/// <inheritdoc cref="TargetDescriptor.Quiet"/>
	[JsonIgnore]
	public bool bQuiet { get; init; }

	/// <inheritdoc cref="TargetDescriptor.Rebuild"/>
	[JsonIgnore]
	public bool bRebuild { get; init; }

	/// <inheritdoc cref="TargetDescriptor.UseUnityBuild"/>
	public bool bUseUnityBuild { get; init; }

	/// <inheritdoc cref="TargetDescriptor.ForceUnityBuild"/>
	public bool bForceUnityBuild { get; init; }

	/// <inheritdoc cref="TargetDescriptor.EnableIWYU"/>
	public bool bIWYU { get; init; }

	/// <inheritdoc cref="TargetDescriptor.ProfilingCompile"/>
	public bool bProfilingCompile { get; init; }

	/// <inheritdoc cref="TargetDescriptor.IntermediateEnvironment"/>
	public UnrealIntermediateEnvironment IntermediateEnvironment { get; init; }

	public static OriginalTargetDescriptor From(TargetDescriptor targetDescriptor)
	{
		Span<FileReference> fileLists = CollectionsMarshal.AsSpan(targetDescriptor.FileLists);
		Span<FileReference> specificFilesToCompile = CollectionsMarshal.AsSpan(targetDescriptor.SpecificFilesToCompile);
		Span<string> relativePathsToSpecificFiles = CollectionsMarshal.AsSpan(targetDescriptor.RelativePathsToSpecificFilesToCompile);
		return new()
		{
			ProjectFile = targetDescriptor.ProjectFile,
			Name = targetDescriptor.Name,
			Platform = targetDescriptor.Platform,
			Configuration = targetDescriptor.Configuration,
			Architectures = new(targetDescriptor.Architectures),
			AdditionalArguments = targetDescriptor.AdditionalArguments,
			IsTestsTarget = targetDescriptor.IsTestsTarget,
			ForeignPlugin = targetDescriptor.ForeignPlugin,
			bBuildPluginAsLocal = targetDescriptor.BuildPluginAsLocal,
			bBuildDependantPlugins = targetDescriptor.BuildDependantPlugins,
			OnlyModuleNames = ImmutableHashSet.Create(targetDescriptor.OnlyModuleNames.Comparer, [.. targetDescriptor.OnlyModuleNames]),
			FileLists = ImmutableArray.Create(fileLists),
			SpecificFilesToCompile = ImmutableArray.Create(specificFilesToCompile),
			RelativePathsToSpecificFilesToCompile = ImmutableArray.Create(relativePathsToSpecificFiles),
			WorkingDir = targetDescriptor.WorkingDir,
			bSingleFileBuildDependents = targetDescriptor.SingleFileBuildDependents,
			HotReloadMode = targetDescriptor.HotReloadMode,
			HotReloadModuleNameToSuffix = ImmutableDictionary.CreateRange<string, int>(
				targetDescriptor.HotReloadModuleNameToSuffix.Comparer,
				[.. targetDescriptor.HotReloadModuleNameToSuffix]),
			LiveCodingModules = targetDescriptor.LiveCodingModules,
			LiveCodingManifest = targetDescriptor.LiveCodingManifest,
			LiveCodingLimit = targetDescriptor.LiveCodingLimit,
			bQuiet = targetDescriptor.Quiet,
			bRebuild = targetDescriptor.Rebuild,
			bUseUnityBuild = targetDescriptor.UseUnityBuild,
			bForceUnityBuild = targetDescriptor.ForceUnityBuild,
			bIWYU = targetDescriptor.EnableIWYU,
			bProfilingCompile = targetDescriptor.ProfilingCompile,
			IntermediateEnvironment = targetDescriptor.IntermediateEnvironment,
		};
	}
}
