// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationUtils;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class CloudArtifactRetrieveUtilsTests
{
	[TestMethod]
	public async Task RetrieveCloudArtifactAsyncReturnsWithoutProject()
	{
		// Without a project the artifact can't be looked up; the retrieve logs an error and returns before
		// reaching cloud storage or touching the output directory.
		string outputDirName = $"CloudArtifactRetrieveUtilsTests-{Guid.NewGuid():N}";
		DirectoryReference outputDir = new(Path.Combine(Path.GetTempPath(), outputDirName));

		await CloudArtifactRetrieveUtils.RetrieveCloudArtifactAsync(new CloudArtifactRetrieveOptions
		{
			Type = "packaged-build",
			Platform = "windows",
			OutputDir = outputDir,
		});

		Assert.IsFalse(DirectoryReference.Exists(outputDir));
	}
}
