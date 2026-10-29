// Copyright Epic Games, Inc. All Rights Reserved.

using AutomationUtils;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class CloudArtifactCloneUtilsTests
{
	[TestMethod]
	public async Task CloneCloudArtifactAsyncReturnsWithoutProject()
	{
		// Without a project the artifact can't be looked up; the clone logs an error and returns before
		// reaching cloud storage.
		CloudArtifactCloneOptions options = new() { Type = "packaged-build", Platform = "windows" };
		await CloudArtifactCloneUtils.CloneCloudArtifactAsync(options);
	}
}
