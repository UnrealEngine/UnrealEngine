// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;

namespace UnrealBuildBase.PluginAssemblies;

/// <summary>
/// How a plugin assembly comes to depend on an assembly.
/// </summary>
/// <param name="PluginAssembly">The plugin assembly that depends on the assembly</param>
/// <param name="CopiedThrough">
/// The libraries from <paramref name="PluginAssembly"/> down to <paramref name="Origin"/>'s, or empty if it is
/// the origin itself
/// </param>
/// <param name="Origin">The plugin assembly whose own dependencies supply the assembly</param>
/// <param name="Links">The libraries from <paramref name="Origin"/> down to the one that supplies the assembly</param>
/// <remarks>
/// A plugin assembly that only has a copy of another's output, because a project it references copied it there,
/// also records the libraries it copied it through.
/// </remarks>
public sealed record class DependencyChain(
	FileReference PluginAssembly,
	IReadOnlyList<string> CopiedThrough,
	FileReference Origin,
	IReadOnlyList<string> Links)
{
	/// <summary>
	/// Formats the whole chain from <see cref="PluginAssembly"/> as a single line.
	/// </summary>
	public string Describe()
	{
		return String.Join(" -> ", CopiedThrough.Concat(Links));
	}

	/// <summary>
	/// Formats the chain from <see cref="Origin"/> as a single line.
	/// </summary>
	public string DescribeFromOrigin()
	{
		return String.Join(" -> ", Links);
	}
}
