// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;

namespace UnrealBuildBase.DirectoryScanning;

/// <summary>
/// Saves no scans, so that every scan runs in full.
/// </summary>
public sealed class UncachedDirectoryScanner : IDirectoryScanner
{
	/// <inheritdoc/>
	public bool TryGetSavedScan(string name, DirectoryReference baseDirectory, [NotNullWhen(true)] out DirectoryScan? scan)
	{
		scan = null;
		return false;
	}

	/// <inheritdoc/>
	public void SaveScan(string name, DirectoryReference baseDirectory, DirectoryScan scan)
	{
	}
}
