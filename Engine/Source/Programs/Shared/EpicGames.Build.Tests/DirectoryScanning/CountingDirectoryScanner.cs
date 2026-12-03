// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.CodeAnalysis;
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
	public int ScanCount { get; private set; }

	/// <inheritdoc/>
	public bool TryGetSavedScan(string name, DirectoryReference baseDirectory, [NotNullWhen(true)] out DirectoryScan? scan)
	{
		if (inner.TryGetSavedScan(name, baseDirectory, out scan))
		{
			return true;
		}
		ScanCount++;
		return false;
	}

	/// <inheritdoc/>
	public void SaveScan(string name, DirectoryReference baseDirectory, DirectoryScan scan)
		=> inner.SaveScan(name, baseDirectory, scan);
}
