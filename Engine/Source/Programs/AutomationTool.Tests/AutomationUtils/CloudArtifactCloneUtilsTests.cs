// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
