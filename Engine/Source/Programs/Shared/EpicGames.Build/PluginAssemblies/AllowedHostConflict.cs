// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace UnrealBuildBase.PluginAssemblies;

/// <summary>
/// A version of an assembly that plugin assemblies may use although the host or its platform supplies another,
/// for a conflict with the host that cannot be reconciled yet.
/// </summary>
/// <param name="SimpleName">The assembly name</param>
/// <param name="AssemblyVersion">The assembly version the plugin assemblies use</param>
/// <param name="LibraryVersion">The version of the library that supplies it to them, such as a package version</param>
public sealed record class AllowedHostConflict(string SimpleName, Version AssemblyVersion, string LibraryVersion)
{
	/// <summary>
	/// Formats the entry as a single line for logging.
	/// </summary>
	public string Describe()
	{
		return $"{SimpleName} {AssemblyVersion} (library version {LibraryVersion})";
	}
}
