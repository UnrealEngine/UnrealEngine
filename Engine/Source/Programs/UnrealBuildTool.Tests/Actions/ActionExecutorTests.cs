// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for <see cref="ActionExecutor"/>.
/// </summary>
[TestClass]
public sealed class ActionExecutorTests
{
	/// <summary>
	/// BuildMode can dispose an executor again after an exception, so only the first call may release its resources.
	/// </summary>
	[TestMethod]
	public async Task DisposeAsync_CalledTwice_ReleasesResourcesOnceAsync()
	{
		TestActionExecutor executor = new();
		await executor.DisposeAsync();
		await executor.DisposeAsync();
		Assert.AreEqual(1, executor.DisposeCount);
	}
}
