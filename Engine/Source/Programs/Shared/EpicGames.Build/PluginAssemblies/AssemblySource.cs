// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Core;

namespace UnrealBuildBase.PluginAssemblies;

/// <summary>
/// One build of a simple assembly name, and the plugin assemblies that use it.
/// </summary>
/// <param name="AssemblyVersion">Version of the assembly, or null if .deps.json recorded none</param>
/// <param name="ModuleVersionId">
/// MVID of the file the plugin assemblies resolve, or null if builds were not compared for this source
/// </param>
/// <param name="LibraryName">Library supplying it, for diagnostics</param>
/// <param name="LibraryVersion">Version of that library, for diagnostics</param>
/// <param name="PluginAssemblies">Plugin assemblies whose dependency graph includes this build</param>
public sealed record class AssemblySource(
	Version? AssemblyVersion,
	Guid? ModuleVersionId,
	string LibraryName,
	string LibraryVersion,
	IReadOnlyList<FileReference> PluginAssemblies)
{
	/// <summary>
	/// How each of <see cref="PluginAssemblies"/> comes to depend on this build, for those whose dependencies say.
	/// </summary>
	public IReadOnlyList<DependencyChain> Chains { get; init; } = [];
}
