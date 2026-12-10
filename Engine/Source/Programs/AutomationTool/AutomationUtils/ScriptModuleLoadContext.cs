// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Runtime.Loader;
using EpicGames.Core;

namespace AutomationTool;

/// <summary>
/// The load context of a script module that uses some non-shared dependencies.
/// </summary>
internal sealed class ScriptModuleLoadContext : AssemblyLoadContext
{
	/// <param name="scriptModule">The script module's assembly</param>
	/// <param name="privateNames">The dependencies to load from the module's own files rather than the shared ones</param>
	public ScriptModuleLoadContext(FileReference scriptModule, IEnumerable<string> privateNames)
		: base(scriptModule.GetFileNameWithoutExtension())
	{
		_resolver = new AssemblyDependencyResolver(scriptModule.FullName);
		_privateNames = new HashSet<string>(privateNames, StringComparer.OrdinalIgnoreCase);
		_scriptModule = new Lazy<Assembly>(() => LoadFromAssemblyPath(scriptModule.FullName));
	}

	/// <summary>
	/// The script module itself, loaded lazily to prevent multiple loads.
	/// </summary>
	public Assembly ScriptModule => _scriptModule.Value;

	/// <inheritdoc/>
	protected override Assembly? Load(AssemblyName assemblyName)
	{
		if (assemblyName.Name == null || !_privateNames.Contains(assemblyName.Name))
		{
			return null;
		}
		// Returning null would fall back to the default context, whose build of the name is one this module wasn't built against
		string path = _resolver.ResolveAssemblyToPath(assemblyName)
			?? throw new FileNotFoundException($"{Name} loads {assemblyName.Name} from its own output, which doesn't contain it", assemblyName.Name);
		return LoadFromAssemblyPath(path);
	}

	/// <inheritdoc/>
	protected override IntPtr LoadUnmanagedDll(string unmanagedDllName)
	{
		// Asked before the runtime's own probing, which searches PATH, so another program's library of the same name can't
		// take the place of the module's own.
		string? path = _resolver.ResolveUnmanagedDllToPath(unmanagedDllName);
		return path != null ? LoadUnmanagedDllFromPath(path) : IntPtr.Zero;
	}

	private readonly AssemblyDependencyResolver _resolver;
	private readonly HashSet<string> _privateNames;
	private readonly Lazy<Assembly> _scriptModule;
}
