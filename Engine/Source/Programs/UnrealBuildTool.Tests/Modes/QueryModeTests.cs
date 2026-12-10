// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the project-generation mode of each query
/// </summary>
[TestClass]
public class QueryModeTests
{
	/// <summary>
	/// Checks that the IntelliSense queries create their targets in project-generation mode
	/// </summary>
	[TestMethod]
	public void TestIntellisenseQueriesUseProjectFileGeneration()
	{
		Assert.IsTrue(QueryMode.UsesProjectFileGeneration(QueryType.Capabilities));
		Assert.IsTrue(QueryMode.UsesProjectFileGeneration(QueryType.AvailableTargets));
		Assert.IsTrue(QueryMode.UsesProjectFileGeneration(QueryType.TargetDetails));
		Assert.IsTrue(QueryMode.UsesProjectFileGeneration(QueryType.CompileDetails));
	}

	/// <summary>
	/// Checks that the queries that report on a normal build do not use project-generation mode
	/// </summary>
	[TestMethod]
	public void TestBuildQueriesDoNotUseProjectFileGeneration()
	{
		Assert.IsFalse(QueryMode.UsesProjectFileGeneration(QueryType.EnabledPlugins));
		Assert.IsFalse(QueryMode.UsesProjectFileGeneration(QueryType.TargetModuleReferences));
	}

	/// <summary>
	/// Checks that project-generation mode is used when no query is given
	/// </summary>
	[TestMethod]
	public void TestMissingQueryUsesProjectFileGeneration()
	{
		Assert.IsTrue(QueryMode.UsesProjectFileGeneration(null));
	}
}
