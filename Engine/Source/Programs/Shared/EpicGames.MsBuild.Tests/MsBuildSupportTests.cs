// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.MsBuild.Tests;

[TestClass]
public sealed class MsBuildSupportTests
{
	[TestInitialize]
	public void CreateDotnetDirectory()
	{
		DirectoryReference.CreateDirectory(_dotnetDirectory);
	}

	[TestCleanup]
	public void DeleteDotnetDirectory()
	{
		FileUtils.ForceDeleteDirectory(_dotnetDirectory);
	}

	[TestMethod]
	public void TheOnlySdkIsFound()
	{
		WriteSdk("10.0.401");

		Assert.AreEqual(SdkDirectory("10.0.401"), MsBuildSupport.FindSdkDirectory(_dotnetDirectory));
	}

	[TestMethod]
	public void SdkDirectoryWithoutDotnetDllIsLeftOut()
	{
		WriteSdk("10.0.401");

		// As a sync leaves an old SDK's directories behind once their files are deleted
		DirectoryReference.CreateDirectory(DirectoryReference.Combine(SdkDirectory("10.0.300"), "Sdks"));

		Assert.AreEqual(SdkDirectory("10.0.401"), MsBuildSupport.FindSdkDirectory(_dotnetDirectory));
	}

	[TestMethod]
	public void TwoSdksAreAnError()
	{
		WriteSdk("10.0.300");
		WriteSdk("10.0.401");

		InvalidOperationException exception = Assert.ThrowsExactly<InvalidOperationException>(() => MsBuildSupport.FindSdkDirectory(_dotnetDirectory));
		StringAssert.Contains(exception.Message, "10.0.300", StringComparison.Ordinal);
		StringAssert.Contains(exception.Message, "10.0.401", StringComparison.Ordinal);
	}

	[TestMethod]
	public void InstallWithoutSdksIsAnError()
	{
		InvalidOperationException exception = Assert.ThrowsExactly<InvalidOperationException>(() => MsBuildSupport.FindSdkDirectory(_dotnetDirectory));
		StringAssert.Contains(exception.Message, DirectoryReference.Combine(_dotnetDirectory, "sdk").FullName, StringComparison.Ordinal);
	}

	private readonly DirectoryReference _dotnetDirectory = DirectoryReference.Combine(new DirectoryReference(Path.GetTempPath()), $"MsBuildSupportTests_{Guid.NewGuid():N}");

	/// <summary>
	/// The directory of an SDK in the dotnet install
	/// </summary>
	/// <param name="version">Version of the SDK</param>
	/// <returns>The directory</returns>
	private DirectoryReference SdkDirectory(string version) => DirectoryReference.Combine(_dotnetDirectory, "sdk", version);

	/// <summary>
	/// Writes an SDK into the dotnet install, as far as finding it looks
	/// </summary>
	/// <param name="version">Version of the SDK</param>
	private void WriteSdk(string version)
	{
		DirectoryReference.CreateDirectory(SdkDirectory(version));
		FileReference.WriteAllText(FileReference.Combine(SdkDirectory(version), "dotnet.dll"), "");
	}
}
