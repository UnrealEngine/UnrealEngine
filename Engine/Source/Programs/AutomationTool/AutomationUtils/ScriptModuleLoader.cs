// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Loader;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase.PluginAssemblies;

namespace AutomationTool;

/// <summary>
/// Loads script modules using their <c>deps.json</c>. Both non-conflicting dependencies and the most common conflicting
/// dependencies load into the default context. Conflicts and their dependents load into private per-module contexts.
/// </summary>
internal sealed class ScriptModuleLoader
{
	private ScriptModuleLoader(IEnumerable<FileReference> scriptModules, PluginAssemblyGraph graph)
	{
		_sharedAssemblies = new Dictionary<string, FileReference>(graph.SharedAssemblies, StringComparer.OrdinalIgnoreCase);
		foreach (FileReference scriptModule in scriptModules)
		{
			// The analysis only shares the names some module depends on, so a module nothing references is added here
			_sharedAssemblies.TryAdd(scriptModule.GetFileNameWithoutExtension(), scriptModule);
			_scriptModuleDirectories.TryAdd(scriptModule.Directory, scriptModule);
		}
		foreach ((FileReference scriptModule, IReadOnlyList<string> privateNames) in graph.PrivateAssemblies)
		{
			_moduleContexts.TryAdd(scriptModule.GetFileNameWithoutExtension(), new ScriptModuleLoadContext(scriptModule, privateNames));
		}
	}

	/// <summary>
	/// Classifies script module dependencies as shared, private, or a host conflict.
	/// </summary>
	public static PluginAssemblyGraph Analyse(IEnumerable<FileReference> scriptModules)
	{
		// The trusted platform assemblies are the ones the default load context binds itself, such as the shared
		// frameworks', so they are compared against like the host's own.
		string[] platformAssemblies = ((string?)AppContext.GetData("TRUSTED_PLATFORM_ASSEMBLIES") ?? String.Empty)
			.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries);
		return PluginAssemblyGraph.Create(scriptModules, new FileReference(Assembly.GetEntryAssembly()!.Location),
			platformAssemblies.Select(x => new FileReference(x)), s_allowedHostConflicts);
	}

	/// <summary>
	/// Creates a loader for script modules to ensure safe plugin isolation. Must be called a maximum of once per process.
	/// </summary>
	public static ScriptModuleLoader Create(IReadOnlyCollection<FileReference> scriptModules, ILogger logger, Tracer tracer)
	{
		PluginAssemblyGraph graph;
		using (tracer.StartActiveSpan("PluginAssemblyGraph"))
		{
			graph = Analyse(scriptModules);
		}
		if (graph.HasFindings)
		{
			graph.LogFindings(logger, asErrors: false);
		}

		ScriptModuleLoader loader = new(scriptModules, graph);
		AssemblyLoadContext.Default.Resolving += loader.ResolveSharedAssembly;
		AssemblyLoadContext.Default.ResolvingUnmanagedDll += loader.ResolveSharedNativeLibrary;
		return loader;
	}

	/// <summary>
	/// Loads a script module with the given path, handling any dependency conflicts.
	/// </summary>
	public Assembly Load(FileReference scriptModule)
	{
		if (_moduleContexts.TryGetValue(scriptModule.GetFileNameWithoutExtension(), out ScriptModuleLoadContext? context))
		{
			return context.ScriptModule;
		}
		return AssemblyLoadContext.Default.LoadFromAssemblyName(AssemblyName.GetAssemblyName(scriptModule.FullName));
	}

	/// <summary>
	/// Conflicts with the host that cannot be reconciled yet. Pins only the version script modules use, so that the
	/// host's copy can be updated without changing the entry, while any other version on the script module side still
	/// fails the check.
	/// </summary>
	private static readonly AllowedHostConflict[] s_allowedHostConflicts =
	[
		// MySql.Data 6.10.9, used by Gauntlet and LowLevelTests, depends on this version, which the Windows Desktop
		// framework supersedes. Later versions of MySql.Data depend on the framework's version, but need a newer
		// Google.Protobuf than the host's.
		new AllowedHostConflict("System.Security.Permissions", new Version(4, 0, 0, 0), "4.4.1"),
	];

	/// <summary>
	/// Simple name to the file it is shared from.
	/// </summary>
	private readonly Dictionary<string, FileReference> _sharedAssemblies;

	/// <summary>
	/// Simple name of each script module that has a context of its own.
	/// </summary>
	private readonly Dictionary<string, ScriptModuleLoadContext> _moduleContexts = new(StringComparer.OrdinalIgnoreCase);

	/// <summary>
	/// Each script module's output directory, mapped to the module.
	/// </summary>
	private readonly Dictionary<DirectoryReference, FileReference> _scriptModuleDirectories = [];

	/// <summary>
	/// Resolvers for the native libraries of assemblies in the default context, by the module whose output holds them.
	/// </summary>
	private readonly ConcurrentDictionary<FileReference, AssemblyDependencyResolver?> _nativeLibraryResolvers = new();

	private Assembly? ResolveSharedAssembly(AssemblyLoadContext context, AssemblyName assemblyName)
	{
		if (assemblyName.Name == null)
		{
			return null;
		}

		// A module with a context of its own is loaded there for the modules that reference it too, so that it loads once
		if (_moduleContexts.TryGetValue(assemblyName.Name, out ScriptModuleLoadContext? moduleContext))
		{
			return moduleContext.ScriptModule;
		}
		if (_sharedAssemblies.TryGetValue(assemblyName.Name, out FileReference? file))
		{
			return context.LoadFromAssemblyPath(file.FullName);
		}
		return null;
	}

	/// <summary>
	/// Raised when the runtime's probing has failed, and only for assemblies in the default context. A module with a
	/// context of its own resolves its native libraries there. An assembly shared from a module's output lists its
	/// native libraries in that module's <c>deps.json</c>.
	/// </summary>
	private IntPtr ResolveSharedNativeLibrary(Assembly assembly, string libraryName)
	{
		FileReference? scriptModule = FindScriptModule(assembly);
		if (scriptModule == null)
		{
			return IntPtr.Zero;
		}
		AssemblyDependencyResolver? resolver = _nativeLibraryResolvers.GetOrAdd(scriptModule, CreateResolver);
		string? path = resolver?.ResolveUnmanagedDllToPath(libraryName);
		return path != null ? NativeLibrary.Load(path) : IntPtr.Zero;
	}

	private FileReference? FindScriptModule(Assembly assembly)
	{
		if (String.IsNullOrEmpty(assembly.Location))
		{
			return null;
		}

		// Assemblies built for a particular runtime are in a runtimes subdirectory of the module's output
		for (DirectoryReference? directory = new FileReference(assembly.Location).Directory; directory != null; directory = directory.ParentDirectory)
		{
			if (_scriptModuleDirectories.TryGetValue(directory, out FileReference? scriptModule))
			{
				return scriptModule;
			}
		}
		return null;
	}

	private static AssemblyDependencyResolver? CreateResolver(FileReference scriptModule)
	{
		try
		{
			return new AssemblyDependencyResolver(scriptModule.FullName);
		}
		catch (InvalidOperationException)
		{
			// The analysis reports a module whose dependencies can't be read
			return null;
		}
	}
}
