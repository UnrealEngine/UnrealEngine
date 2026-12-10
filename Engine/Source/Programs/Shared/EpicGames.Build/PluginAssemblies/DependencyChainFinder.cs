// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.DependencyModel;

namespace UnrealBuildBase.PluginAssemblies;

/// <summary>
/// Finds how each plugin assembly comes to depend on an assembly, by walking its .deps.json from its own project
/// library. Not thread-safe, since it caches what it finds.
/// </summary>
/// <remarks>
/// When a project reference copies a referenced project's output into a plugin assembly's, the SDK records each
/// copied assembly as a "reference" library, with the assembly version as its version and no dependencies, so the
/// plugin assembly's own graph cannot say where it came from. Those are followed into the referenced projects that
/// are plugin assemblies themselves, nearest first, since the nearest one that supplies the assembly is the one it
/// was copied from.
/// </remarks>
internal sealed class DependencyChainFinder
{
	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="pluginAssemblyDeps">
	/// Every assembly whose dependencies chains can be found for, with its dependency context: the plugin assemblies
	/// that were read, and the host
	/// </param>
	public DependencyChainFinder(IReadOnlyDictionary<FileReference, DependencyContext> pluginAssemblyDeps)
	{
		_pluginAssemblyDeps = pluginAssemblyDeps;
		foreach ((FileReference pluginAssembly, DependencyContext deps) in pluginAssemblyDeps)
		{
			RuntimeLibrary? root = FindRoot(pluginAssembly, deps);
			if (root != null)
			{
				_pluginAssemblyByProject.TryAdd(root.Name, pluginAssembly);
			}
		}
	}

	/// <summary>
	/// Finds how a plugin assembly comes to depend on an assembly.
	/// </summary>
	/// <param name="pluginAssembly">The plugin assembly</param>
	/// <param name="simpleName">Simple name of the assembly it depends on</param>
	/// <returns>The chain, or null if the plugin assembly's dependencies do not supply the assembly</returns>
	public DependencyChain? Find(FileReference pluginAssembly, string simpleName)
	{
		return Search(pluginAssembly, simpleName)?.Chain;
	}

	/// <summary>
	/// Finds the library that really supplies an assembly to a plugin assembly. For a copy of another plugin
	/// assembly's output, that is the library that supplies it to the other plugin assembly.
	/// </summary>
	/// <param name="pluginAssembly">The plugin assembly</param>
	/// <param name="simpleName">Simple name of the assembly it depends on</param>
	/// <returns>The library, or null if the plugin assembly's dependencies do not supply the assembly</returns>
	public RuntimeLibrary? FindSupplier(FileReference pluginAssembly, string simpleName)
	{
		return Search(pluginAssembly, simpleName)?.Supplier;
	}

	private readonly IReadOnlyDictionary<FileReference, DependencyContext> _pluginAssemblyDeps;
	private readonly Dictionary<string, FileReference> _pluginAssemblyByProject = new(StringComparer.OrdinalIgnoreCase);
	private readonly Dictionary<FileReference, LibraryWalk?> _walks = [];
	private readonly Dictionary<SearchKey, ChainSearch?> _searches = [];

	private ChainSearch? Search(FileReference pluginAssembly, string simpleName)
	{
		SearchKey key = new(pluginAssembly, simpleName);
		if (!_searches.TryGetValue(key, out ChainSearch? search))
		{
			// Recorded before searching, so that a cycle of project references, which MSBuild does not allow
			// anyway, ends instead of recursing forever.
			_searches[key] = null;
			search = SearchUncached(pluginAssembly, simpleName);
			_searches[key] = search;
		}
		return search;
	}

	private ChainSearch? SearchUncached(FileReference pluginAssembly, string simpleName)
	{
		LibraryWalk? found = GetWalk(pluginAssembly);
		if (found is not LibraryWalk walk || !walk.SuppliersByName.TryGetValue(simpleName, out List<RuntimeLibrary>? suppliers))
		{
			return null;
		}

		// A library the plugin assembly reaches through real dependencies gives the chain directly.
		RuntimeLibrary? reached = suppliers
			.Where(x => !IsReference(x) && walk.OrderIndex.ContainsKey(x.Name))
			.OrderBy(x => walk.OrderIndex[x.Name])
			.FirstOrDefault();
		if (reached != null)
		{
			return new ChainSearch(new DependencyChain(pluginAssembly, [], pluginAssembly, [.. PathTo(walk, reached).Select(Describe)]), reached);
		}

		// Otherwise it is a copy of a referenced project's output, so the chain continues from that project, which
		// is the referenced plugin assembly's own library.
		foreach (RuntimeLibrary project in walk.Order.Skip(1).Where(IsProject))
		{
			if (_pluginAssemblyByProject.TryGetValue(project.Name, out FileReference? referenced) && referenced != pluginAssembly)
			{
				ChainSearch? copied = Search(referenced, simpleName);
				if (copied is ChainSearch copy)
				{
					List<string> copiedThrough = [.. PathTo(walk, project).SkipLast(1).Select(Describe), .. copy.Chain.CopiedThrough];
					return new ChainSearch(copy.Chain with { PluginAssembly = pluginAssembly, CopiedThrough = copiedThrough }, copy.Supplier);
				}
			}
		}

		// Nothing says where it came from, as for an assembly referenced directly by its path, so the chain ends at
		// the library that lists it.
		RuntimeLibrary listed = suppliers[0];
		return new ChainSearch(new DependencyChain(pluginAssembly, [], pluginAssembly, [Describe(walk.Root), Describe(listed)]), listed);
	}

	private LibraryWalk? GetWalk(FileReference pluginAssembly)
	{
		if (!_walks.TryGetValue(pluginAssembly, out LibraryWalk? walk))
		{
			walk = CreateWalk(pluginAssembly);
			_walks.Add(pluginAssembly, walk);
		}
		return walk;
	}

	/// <summary>
	/// Walks a plugin assembly's dependencies breadth first from its own library, so that the first path found to
	/// each library is a shortest one.
	/// </summary>
	private LibraryWalk? CreateWalk(FileReference pluginAssembly)
	{
		if (!_pluginAssemblyDeps.TryGetValue(pluginAssembly, out DependencyContext? deps) || FindRoot(pluginAssembly, deps) is not RuntimeLibrary root)
		{
			return null;
		}

		// A dependency names a library without saying what kind it is, and one dependency context has one library
		// of each name.
		Dictionary<string, RuntimeLibrary> librariesByName = new(StringComparer.OrdinalIgnoreCase);
		foreach (RuntimeLibrary library in deps.RuntimeLibraries)
		{
			librariesByName.TryAdd(library.Name, library);
		}

		List<RuntimeLibrary> order = [root];
		Dictionary<string, int> orderIndex = new(StringComparer.OrdinalIgnoreCase) { [root.Name] = 0 };
		Dictionary<string, RuntimeLibrary> parents = new(StringComparer.OrdinalIgnoreCase);
		for (int idx = 0; idx < order.Count; idx++)
		{
			foreach (Dependency dependency in order[idx].Dependencies)
			{
				if (librariesByName.TryGetValue(dependency.Name, out RuntimeLibrary? child) && orderIndex.TryAdd(child.Name, order.Count))
				{
					order.Add(child);
					parents.Add(child.Name, order[idx]);
				}
			}
		}

		Dictionary<string, List<RuntimeLibrary>> suppliersByName = new(StringComparer.OrdinalIgnoreCase);
		foreach (RuntimeAssembly asset in PluginAssemblyGraph.GetRuntimeAssemblies(deps))
		{
			if (!suppliersByName.TryGetValue(asset.SimpleName, out List<RuntimeLibrary>? suppliers))
			{
				suppliers = [];
				suppliersByName.Add(asset.SimpleName, suppliers);
			}
			suppliers.Add(asset.Library);
		}

		return new LibraryWalk(root, order, orderIndex, parents, suppliersByName);
	}

	/// <summary>
	/// Finds the plugin assembly's own library, which is the project library that supplies the plugin assembly.
	/// </summary>
	private static RuntimeLibrary? FindRoot(FileReference pluginAssembly, DependencyContext deps)
	{
		string ownName = pluginAssembly.GetFileNameWithoutExtension();
		return PluginAssemblyGraph.GetRuntimeAssemblies(deps)
			.Where(x => IsProject(x.Library) && String.Equals(x.SimpleName, ownName, StringComparison.OrdinalIgnoreCase))
			.Select(x => x.Library)
			.FirstOrDefault();
	}

	private static List<RuntimeLibrary> PathTo(LibraryWalk walk, RuntimeLibrary library)
	{
		List<RuntimeLibrary> path = [library];
		while (walk.Parents.TryGetValue(path[^1].Name, out RuntimeLibrary? parent))
		{
			path.Add(parent);
		}
		path.Reverse();
		return path;
	}

	private static string Describe(RuntimeLibrary library)
	{
		// A project library carries the project's own version, which says nothing about where it came from.
		if (IsProject(library))
		{
			return library.Name;
		}
		return IsReference(library) ? $"{library.Name} {library.Version} (file reference)" : $"{library.Name} {library.Version}";
	}

	private static bool IsProject(RuntimeLibrary library)
	{
		return String.Equals(library.Type, "project", StringComparison.OrdinalIgnoreCase);
	}

	private static bool IsReference(RuntimeLibrary library)
	{
		return String.Equals(library.Type, "reference", StringComparison.OrdinalIgnoreCase);
	}

	/// <summary>
	/// A plugin assembly's libraries in breadth-first order from its own, with the parent each was first reached
	/// from, and the libraries that supply each assembly name.
	/// </summary>
	private readonly record struct LibraryWalk(
		RuntimeLibrary Root,
		IReadOnlyList<RuntimeLibrary> Order,
		IReadOnlyDictionary<string, int> OrderIndex,
		IReadOnlyDictionary<string, RuntimeLibrary> Parents,
		IReadOnlyDictionary<string, List<RuntimeLibrary>> SuppliersByName);

	/// <summary>
	/// A chain found for a plugin assembly and an assembly name, with the library at its end.
	/// </summary>
	private readonly record struct ChainSearch(DependencyChain Chain, RuntimeLibrary Supplier);

	/// <summary>
	/// A plugin assembly and the name of an assembly it depends on.
	/// </summary>
	private readonly record struct SearchKey(FileReference PluginAssembly, string SimpleName);
}
