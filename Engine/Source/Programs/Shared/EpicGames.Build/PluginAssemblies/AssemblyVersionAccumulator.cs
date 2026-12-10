// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.DependencyModel;

namespace UnrealBuildBase.PluginAssemblies;

/// <summary>
/// Collects the plugin assemblies that supply one version of a simple assembly name while
/// <see cref="PluginAssemblyGraph"/> reads their dependency files.
/// </summary>
internal sealed class AssemblyVersionAccumulator(Version? assemblyVersion, string libraryName)
{
	public Version? AssemblyVersion { get; } = assemblyVersion;
	public string LibraryName { get; } = libraryName;

	/// <summary>
	/// Each plugin assembly, mapped to the library that supplies the assembly to it. Kept per
	/// plugin assembly because one assembly version can come from several library versions, and when those
	/// turn out to be different builds, the library version is what tells the reader which plugin assembly is
	/// the odd one out.
	/// </summary>
	public Dictionary<FileReference, RuntimeLibrary> LibraryByPluginAssembly { get; } = [];

	public IEnumerable<FileReference> PluginAssemblies => LibraryByPluginAssembly.Keys;

	/// <summary>
	/// Lists the distinct library versions that supply the assembly to the given plugin assemblies.
	/// </summary>
	public string DescribeLibraryVersions(IEnumerable<FileReference> pluginAssemblies)
	{
		return String.Join(", ", pluginAssemblies.Select(x => LibraryByPluginAssembly[x].Version).Distinct().Order(StringComparer.Ordinal));
	}
}
