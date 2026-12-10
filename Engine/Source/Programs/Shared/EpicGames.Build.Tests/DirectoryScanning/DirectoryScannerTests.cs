// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase.DirectoryScanning;

namespace EpicGames.Build.Tests.DirectoryScanning;

[TestClass]
public sealed class DirectoryScannerTests
{
	[TestInitialize]
	public void SaveVariable() => _savedValue = Environment.GetEnvironmentVariable(DirectoryScanner.DisableEnvironmentVariable);

	[TestCleanup]
	public void RestoreVariable() => Environment.SetEnvironmentVariable(DirectoryScanner.DisableEnvironmentVariable, _savedValue);

	[TestMethod]
	public void DefaultScannerSavesResults()
	{
		Environment.SetEnvironmentVariable(DirectoryScanner.DisableEnvironmentVariable, null);

		Assert.IsInstanceOfType<CachedDirectoryScanner>(DirectoryScanner.CreateDefault(NullLogger.Instance));
	}

	[TestMethod]
	[DataRow("1", true)]
	[DataRow("0", false)]
	[DataRow("", false)]
	public void EnvironmentVariableTurnsOffSavingResults(string value, bool expectUncached)
	{
		Environment.SetEnvironmentVariable(DirectoryScanner.DisableEnvironmentVariable, value);

		Assert.AreEqual(expectUncached, DirectoryScanner.CreateDefault(NullLogger.Instance) is UncachedDirectoryScanner);
	}

	private string? _savedValue;
}
