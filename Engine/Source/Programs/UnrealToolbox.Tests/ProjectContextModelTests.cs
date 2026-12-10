// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ProjectContextModelTests
	{
		[Fact]
		public void AvailableContextExposesItsProjectDirectory()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "Workspace");
			string projectFile = Path.Combine(workspaceRoot, "Game", "Game.uproject");
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = "fake", WorkspaceKey = "workspace" };
			ProjectContext context = new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = "Game/Game.uproject" },
				Workspace = new SourceWorkspace
				{
					Id = workspaceId,
					RootDirectory = workspaceRoot,
					DisplayName = "Workspace",
					Properties = new Dictionary<string, string>()
				},
				ProjectFile = projectFile,
				Availability = ProjectContextAvailability.Available,
				Properties = new Dictionary<string, string>()
			};

			Assert.Equal(Path.GetDirectoryName(projectFile), context.ProjectDirectory);
			Assert.Null(context.UnavailableReason);
		}

		[Fact]
		public void UnavailableContextRetainsStableIdentityAndReason()
		{
			string workspaceRoot = Path.Combine(Path.GetTempPath(), "Workspace");
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = "fake", WorkspaceKey = "workspace" };
			ProjectContext context = new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = "Game/Game.uproject" },
				Workspace = new SourceWorkspace
				{
					Id = workspaceId,
					RootDirectory = workspaceRoot,
					DisplayName = "Workspace",
					Properties = new Dictionary<string, string>()
				},
				ProjectFile = Path.Combine(workspaceRoot, "Game", "Game.uproject"),
				Availability = ProjectContextAvailability.Unavailable,
				UnavailableReason = "The branch root is not mapped.",
				Properties = new Dictionary<string, string>()
			};

			Assert.Equal("workspace", context.Id.WorkspaceId.WorkspaceKey);
			Assert.Equal(ProjectContextAvailability.Unavailable, context.Availability);
			Assert.Equal("The branch root is not mapped.", context.UnavailableReason);
		}

		[Fact]
		public void ProjectContextIdEqualityMatchesPlatformPathSemantics()
		{
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = "fake", WorkspaceKey = "workspace" };
			ProjectContextId first = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = "Game/Game.uproject" };
			ProjectContextId second = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = "game/game.uproject" };
			bool pathsAreEqual = !OperatingSystem.IsLinux();

			Assert.Equal(pathsAreEqual, first == second);
			Assert.Equal(pathsAreEqual ? 1 : 2, new HashSet<ProjectContextId> { first, second }.Count);
		}

		[Fact]
		public void ProjectContextIdIsSealedToPreserveEqualityContract()
		{
			Assert.True(typeof(ProjectContextId).IsSealed);
		}

		[Fact]
		public void ProjectContextIdPreservesProjectPathCasing()
		{
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = "fake", WorkspaceKey = "workspace" };
			ProjectContextId contextId = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = "Game/Game.uproject" };

			Assert.Equal(Path.Combine("Game", "Game.uproject"), contextId.ProjectPath);
		}

		[Fact]
		public void ProjectContextIdEqualityNormalizesWindowsPathSeparators()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows path separator semantics.");
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = "fake", WorkspaceKey = "workspace" };
			ProjectContextId first = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = "Game/Game.uproject" };
			ProjectContextId second = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = "Game\\Game.uproject" };

			Assert.Equal(first.ProjectPath, second.ProjectPath);
			Assert.Equal(first, second);
			Assert.Single(new HashSet<ProjectContextId> { first, second });
		}

		[Theory]
		[InlineData(true, false)]
		[InlineData(false, true)]
		public void LocalPathComparisonMatchesEnginePlatformConvention(bool isLinux, bool pathsAreEqual)
		{
			Assert.Equal(pathsAreEqual, ProjectContextPath.GetComparer(isLinux).Equals("Root/Game", "root/game"));
		}

		[Theory]
		[InlineData(true, false)]
		[InlineData(false, true)]
		public void LocalPathContainmentMatchesEnginePlatformConvention(bool isLinux, bool isContained)
		{
			string rootDirectory = Path.Combine(Path.GetTempPath(), "MixedCaseWorkspace");
			string projectFile = Path.Combine(rootDirectory.ToLowerInvariant(), "Game", "Game.uproject");

			Assert.Equal(isContained, ProjectContextPath.TryGetRelativePath(
				rootDirectory,
				projectFile,
				ProjectContextPath.GetComparison(isLinux),
				out _));
		}
	}
}
