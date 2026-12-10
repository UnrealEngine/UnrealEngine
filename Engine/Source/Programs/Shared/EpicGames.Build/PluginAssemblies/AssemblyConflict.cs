// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;

namespace UnrealBuildBase.PluginAssemblies;

/// <summary>
/// A simple assembly name for which the tree supplies more than one build, either because the assembly
/// versions differ or because different builds carry the same version.
/// </summary>
/// <param name="SimpleName">The assembly name that is ambiguous</param>
/// <param name="Sources">
/// The distinct builds, the shared one first: the host's or platform's copy if it supplies the name, a plugin
/// assembly's own file for its name, and otherwise the one the most plugin assemblies use
/// </param>
public sealed record class AssemblyConflict(string SimpleName, IReadOnlyList<AssemblySource> Sources)
{
	/// <summary>
	/// Formats the conflict as a single line for logging.
	/// </summary>
	public string Describe()
	{
		IEnumerable<string> parts = Sources.Select(x =>
		{
			string version = x.AssemblyVersion?.ToString() ?? "unversioned";
			string build = x.ModuleVersionId is Guid mvid ? $" build {mvid.ToString("N")[..8]}" : String.Empty;
			string pluginAssemblies = String.Join(", ", x.PluginAssemblies.Select(y => y.GetFileNameWithoutExtension()));
			return $"{version}{build} (from {x.LibraryName} {x.LibraryVersion}; used by {pluginAssemblies})";
		});
		return $"{SimpleName}: {String.Join(" / ", parts)}";
	}

	/// <summary>
	/// Formats where each build comes from, in the same order as <see cref="Describe"/>, so that it starts with
	/// how the shared build is reached, which for a conflict with the host is how the host has its copy. There is one line for each plugin assembly, or the host,
	/// whose own dependencies supply a build, naming the plugin assemblies that copied it from that one.
	/// </summary>
	public IEnumerable<string> DescribeChains()
	{
		// A chain starts with its origin's own library, so chains from different origins never group together.
		return Sources.SelectMany(source => source.Chains
			.GroupBy(x => x.DescribeFromOrigin(), StringComparer.OrdinalIgnoreCase)
			.OrderBy(x => x.Key, StringComparer.OrdinalIgnoreCase)
			.Select(x =>
			{
				string[] copiedTo = [.. x.Where(y => y.PluginAssembly != y.Origin).Select(y => y.PluginAssembly.GetFileNameWithoutExtension()).Distinct()];
				return copiedTo.Length == 0
					? x.Key
					: $"{x.Key}, and copied from {x.First().Origin.GetFileNameWithoutExtension()} to {String.Join(", ", copiedTo)}";
			}));
	}
}
