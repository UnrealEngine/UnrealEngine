// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Text.Json.Serialization;

namespace UnrealBuildBase.DirectoryScanning;

/// <summary>
/// A directory scan's result as <see cref="CachedDirectoryScanner"/> saves it.
/// </summary>
/// <param name="Version">Version of the layout</param>
/// <param name="BaseDirectory">Directory that the scan searched, which the other paths are relative to</param>
/// <param name="DirectoryWriteTimes">
/// Write time in ticks of each directory whose listing the scan read, or -1 for one that doesn't exist
/// </param>
/// <param name="Files">Files that the scan found</param>
internal sealed record SavedDirectoryScan(
	[property: JsonRequired] int Version,
	[property: JsonRequired] string BaseDirectory,
	[property: JsonRequired] IReadOnlyDictionary<string, long> DirectoryWriteTimes,
	[property: JsonRequired] IReadOnlyList<string> Files);
