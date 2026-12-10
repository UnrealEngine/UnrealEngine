// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Threading;
using EpicGames.Core;
using UnrealBuildBase.DirectoryScanning;

namespace EpicGames.Build.Tests.DirectoryScanning;

/// <summary>
/// Counts the scans that another scanner had no saved result for, and so had to run in full.
/// </summary>
/// <param name="inner">Scanner that saves the results</param>
internal sealed class CountingDirectoryScanner(IDirectoryScanner inner) : IDirectoryScanner
{
	/// <summary>
	/// Number of scans that had no saved result
	/// </summary>
	public int ScanCount => _scanCount;

	/// <inheritdoc/>
	public bool TryGetSavedScan(string name, DirectoryReference baseDirectory, [NotNullWhen(true)] out DirectoryScan? scan)
	{
		if (inner.TryGetSavedScan(name, baseDirectory, out scan))
		{
			return true;
		}
		Interlocked.Increment(ref _scanCount);
		return false;
	}

	/// <inheritdoc/>
	public void SaveScan(string name, DirectoryReference baseDirectory, DirectoryScan scan)
		=> inner.SaveScan(name, baseDirectory, scan);

	/// <summary>
	/// Number of scans that had no saved result, counted atomically since scans can run on several threads at once
	/// </summary>
	private int _scanCount;
}
