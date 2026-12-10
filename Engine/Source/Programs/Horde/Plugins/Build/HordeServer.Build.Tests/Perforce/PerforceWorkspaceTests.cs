// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using HordeServer.Agents;
using HordeServer.Streams;
using HordeServer.VersionControl.Perforce;

namespace HordeServer.Tests.Perforce;

/// <summary>
/// Tests for the agent workspace definitions derived from stream config. The Method string
/// produced here participates in the conform set-equality comparison, so job tasks, conform
/// tasks and UpdateAgentWorkspaces must all derive the same value.
/// </summary>
[TestClass]
public class PerforceWorkspaceTests
{
	static StreamConfig CreateStreamConfig(string? method, string? repositoryName = null, string? defaultBranchName = null)
	{
		StreamConfig streamConfig = new StreamConfig
		{
			Name = "//Test/Main",
			RepositoryName = repositoryName,
			DefaultBranchName = defaultBranchName,
		};
		streamConfig.WorkspaceTypes["Test"] = new WorkspaceConfig { Identifier = "Test", Method = method };
		return streamConfig;
	}

	static string? GetWorkspaceMethod(StreamConfig streamConfig)
	{
		AgentConfig agentType = new AgentConfig { Workspace = "Test" };
		Assert.IsTrue(streamConfig.TryGetAgentWorkspace(agentType, out AgentWorkspaceInfo? workspace, out _));
		return workspace!.Method;
	}

	[TestMethod]
	public void TryGetAgentWorkspace_AppendsRepositoryAndBranch()
	{
		string? method = GetWorkspaceMethod(CreateStreamConfig("name=Lore", repositoryName: "TestRepo", defaultBranchName: "release"));
		Assert.IsNotNull(method);
		Assert.IsTrue(method.Contains("name=Lore", StringComparison.Ordinal), $"Expected 'name=Lore' in '{method}'");
		Assert.IsTrue(method.Contains("repository=TestRepo", StringComparison.Ordinal), $"Expected 'repository=TestRepo' in '{method}'");
		Assert.IsTrue(method.Contains("branch=release", StringComparison.Ordinal), $"Expected 'branch=release' in '{method}'");
	}

	[TestMethod]
	public void TryGetAgentWorkspace_ExplicitKeysWin()
	{
		string? method = GetWorkspaceMethod(CreateStreamConfig("?name=Lore&branch=main&repository=Explicit", repositoryName: "TestRepo", defaultBranchName: "release"));
		Assert.IsNotNull(method);
		Assert.IsTrue(method.Contains("repository=Explicit", StringComparison.Ordinal), $"Expected 'repository=Explicit' in '{method}'");
		Assert.IsTrue(method.Contains("branch=main", StringComparison.Ordinal), $"Expected 'branch=main' in '{method}'");
		Assert.IsFalse(method.Contains("TestRepo", StringComparison.Ordinal), $"Configured repository must win over the stream field in '{method}'");
		Assert.IsFalse(method.Contains("release", StringComparison.Ordinal), $"Configured branch must win over the stream field in '{method}'");
	}

	[TestMethod]
	public void TryGetAgentWorkspace_NoStreamFields_MethodUnchanged()
	{
		// The exact string must be preserved - a Method change triggers a fleet conform
		Assert.AreEqual("?name=Lore&branch=main", GetWorkspaceMethod(CreateStreamConfig("?name=Lore&branch=main")));
		Assert.AreEqual("name=managedWorkspace&useHaveTable=false", GetWorkspaceMethod(CreateStreamConfig("name=managedWorkspace&useHaveTable=false")));
	}

	[TestMethod]
	public void TryGetAgentWorkspace_EmptyMethod_StaysEmpty()
	{
		// An empty method names no materializer; the parameters would serve nothing
		Assert.IsNull(GetWorkspaceMethod(CreateStreamConfig(null, repositoryName: "TestRepo", defaultBranchName: "release")));
	}
}
