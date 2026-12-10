// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	[JsonPropertyName("bBuildPluginAsLocal")]
	public bool BuildPluginAsLocal { get; init; }

	/// <inheritdoc cref="TargetDescriptor.BuildDependantPlugins"/>
	[JsonPropertyName("bBuildDependantPlugins")]
	public bool BuildDependantPlugins { get; init; }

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
	[JsonPropertyName("bSingleFileBuildDependents")]
	public bool SingleFileBuildDependents { get; init; }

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
	public bool Quiet { get; init; }

	/// <inheritdoc cref="TargetDescriptor.Rebuild"/>
	[JsonIgnore]
	public bool Rebuild { get; init; }

	/// <inheritdoc cref="TargetDescriptor.UseUnityBuild"/>
	[JsonPropertyName("bUseUnityBuild")]
	public bool UseUnityBuild { get; init; }

	/// <inheritdoc cref="TargetDescriptor.ForceUnityBuild"/>
	[JsonPropertyName("bForceUnityBuild")]
	public bool ForceUnityBuild { get; init; }

	/// <inheritdoc cref="TargetDescriptor.EnableIWYU"/>
	[JsonPropertyName("bIWYU")]
	public bool EnableIWYU { get; init; }

	/// <inheritdoc cref="TargetDescriptor.ProfilingCompile"/>
	[JsonPropertyName("bProfilingCompile")]
	public bool ProfilingCompile { get; init; }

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
			BuildPluginAsLocal = targetDescriptor.BuildPluginAsLocal,
			BuildDependantPlugins = targetDescriptor.BuildDependantPlugins,
			OnlyModuleNames = ImmutableHashSet.Create(targetDescriptor.OnlyModuleNames.Comparer, [.. targetDescriptor.OnlyModuleNames]),
			FileLists = ImmutableArray.Create(fileLists),
			SpecificFilesToCompile = ImmutableArray.Create(specificFilesToCompile),
			RelativePathsToSpecificFilesToCompile = ImmutableArray.Create(relativePathsToSpecificFiles),
			WorkingDir = targetDescriptor.WorkingDir,
			SingleFileBuildDependents = targetDescriptor.SingleFileBuildDependents,
			HotReloadMode = targetDescriptor.HotReloadMode,
			HotReloadModuleNameToSuffix = ImmutableDictionary.CreateRange<string, int>(
				targetDescriptor.HotReloadModuleNameToSuffix.Comparer,
				[.. targetDescriptor.HotReloadModuleNameToSuffix]),
			LiveCodingModules = targetDescriptor.LiveCodingModules,
			LiveCodingManifest = targetDescriptor.LiveCodingManifest,
			LiveCodingLimit = targetDescriptor.LiveCodingLimit,
			Quiet = targetDescriptor.Quiet,
			Rebuild = targetDescriptor.Rebuild,
			UseUnityBuild = targetDescriptor.UseUnityBuild,
			ForceUnityBuild = targetDescriptor.ForceUnityBuild,
			EnableIWYU = targetDescriptor.EnableIWYU,
			ProfilingCompile = targetDescriptor.ProfilingCompile,
			IntermediateEnvironment = targetDescriptor.IntermediateEnvironment,
		};
	}
}
