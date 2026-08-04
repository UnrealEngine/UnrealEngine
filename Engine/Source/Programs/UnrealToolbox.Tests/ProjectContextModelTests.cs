// Copyright Epic Games, Inc. All Rights Reserved.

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
