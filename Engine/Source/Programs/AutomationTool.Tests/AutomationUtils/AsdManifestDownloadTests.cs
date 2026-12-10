// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class AsdManifestDownloadTests
{
	DirectoryReference _directory = null!;
	FileReference _result = null!;

	[TestInitialize]
	public void Initialize()
	{
		_directory = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"AsdManifestDownload-{Guid.NewGuid():N}"));
		DirectoryReference.CreateDirectory(_directory);
		_result = FileReference.Combine(_directory, "BaselineManifest.json");
	}

	[TestCleanup]
	public void Cleanup()
	{
		Directory.Delete(_directory.FullName, recursive: true);
	}

	[TestMethod]
	public void ExistingManifestPreservesExactBytes()
	{
		byte[] bytes = System.Text.Encoding.UTF8.GetBytes("{\r\n  \"sourceBuild\": \"Build-123\", \"files\": []\r\n}\r\n");
		File.WriteAllBytes(_result.FullName, bytes);

		Assert.AreEqual(_result, AsdToolUtils.ReadDownloadedManifest(_result));
		Assert.AreEqual(_result, AsdToolUtils.ReadDownloadedManifest(_result, allowMissing: true));
		CollectionAssert.AreEqual(bytes, File.ReadAllBytes(_result.FullName));
	}

	[TestMethod]
	public void ConfirmedAbsenceRequiresOptIn()
	{
		File.WriteAllText(_result.FullName, "null\n");

		Assert.IsNull(AsdToolUtils.ReadDownloadedManifest(_result, allowMissing: true));
		Assert.ThrowsExactly<AutomationException>(() => AsdToolUtils.ReadDownloadedManifest(_result));
	}

	[TestMethod]
	public void LostFetchResultCannotBecomeInitialPublication()
	{
		File.WriteAllText(_result.FullName, "null\n");
		File.Delete(_result.FullName);

		AutomationException error = Assert.ThrowsExactly<AutomationException>(
			() => AsdToolUtils.ReadDownloadedManifest(_result, allowMissing: true));
		StringAssert.Contains(error.Message, "Rerun the manifest fetch node");
	}

	[TestMethod]
	[DataRow("")]
	[DataRow("{")]
	[DataRow("[]")]
	[DataRow("false")]
	[DataRow("\"null\"")]
	[DataRow("null {}")]
	public void InvalidFetchResultCannotBecomeInitialPublication(string contents)
	{
		File.WriteAllText(_result.FullName, contents);

		Assert.ThrowsExactly<AutomationException>(() => AsdToolUtils.ReadDownloadedManifest(_result, allowMissing: true));
	}
}
