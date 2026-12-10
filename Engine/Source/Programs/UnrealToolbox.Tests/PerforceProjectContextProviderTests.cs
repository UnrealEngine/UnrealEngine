// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class PerforceProjectContextProviderTests
	{
		[Fact]
		public async Task AvailableProjectContainsEveryExpectedCommandProperty()
		{
			string workspaceRoot = WorkspaceRoot;
			string projectFile = Path.Combine(workspaceRoot, "Game", "Game.uproject");
			PerforceDiscoveryResult result = CreateDiscovery(new PerforceProjectCandidate
			{
				ProjectRelativePath = "Game/Game.uproject",
				ProjectFile = projectFile,
				DepotFile = "//Depot/Main/Game/Game.uproject",
				BranchDirectory = workspaceRoot,
				BranchDepotFile = "//Depot/Main/Engine/Build/Build.version",
				Availability = ProjectContextAvailability.Available
			});

			ProjectContext context = Assert.Single((await CreateProvider(result).DiscoverAsync(default)).Contexts);

			Assert.Equal(ProjectContextAvailability.Available, context.Availability);
			Assert.Equal(workspaceRoot, context.Properties["WorkspaceRoot"]);
			Assert.Equal("client-main", context.Properties["DisplayName"]);
			Assert.Equal("client-main", context.Properties["P4CLIENT"]);
			Assert.Equal(projectFile, context.Properties["ProjectFile"]);
			Assert.Equal(Path.GetDirectoryName(projectFile), context.Properties["ProjectDir"]);
			Assert.Equal(workspaceRoot, context.Properties["BranchDir"]);
			Assert.Equal("//Depot/Main", context.Properties["Stream"]);
			Assert.Equal("perforce", context.Properties["SourceControlProvider"]);
			Assert.Equal("//Depot/Main", context.Properties["SourceControlLine"]);
			Assert.Equal("client-main", context.Properties["Perforce.Client"]);
			Assert.Equal("//Depot/Main", context.Properties["Perforce.Stream"]);
		}

		[Fact]
		public async Task OneWorkspaceCanExposeMultipleProjects()
		{
			PerforceDiscoveryResult result = CreateDiscovery(
				CreateProject("Game/Game.uproject"),
				CreateProject("Samples/ShooterGame.uproject"));

			IReadOnlyList<ProjectContext> contexts = (await CreateProvider(result).DiscoverAsync(default)).Contexts;

			Assert.Equal(2, contexts.Count);
			Assert.Single(contexts.Select(x => x.Workspace.Id).Distinct());
		}

		[Fact]
		public async Task MissingBranchMappingMakesProjectUnavailable()
		{
			PerforceProjectCandidate project = CreateProject("Game/Game.uproject") with
			{
				BranchDirectory = null,
				BranchDepotFile = null,
				Availability = ProjectContextAvailability.Unavailable,
				UnavailableReason = "No mapped Engine/Build/Build.version was found."
			};

			ProjectContext context = Assert.Single((await CreateProvider(CreateDiscovery(project)).DiscoverAsync(default)).Contexts);

			Assert.Equal(ProjectContextAvailability.Unavailable, context.Availability);
			Assert.Equal(project.UnavailableReason, context.UnavailableReason);
			Assert.False(context.Properties.ContainsKey("BranchDir"));
		}

		[Fact]
		public async Task AmbiguousBranchMappingCannotLaunch()
		{
			PerforceProjectCandidate project = CreateProject("Game/Game.uproject") with
			{
				BranchDirectory = null,
				BranchDepotFile = null,
				Availability = ProjectContextAvailability.Ambiguous,
				UnavailableReason = "The branch marker has multiple depot mappings."
			};

			ProjectContext context = Assert.Single((await CreateProvider(CreateDiscovery(project)).DiscoverAsync(default)).Contexts);

			Assert.Equal(ProjectContextAvailability.Ambiguous, context.Availability);
			Assert.Equal(project.UnavailableReason, context.UnavailableReason);
			Assert.False(context.Properties.ContainsKey("BranchDir"));
		}

		[Fact]
		public async Task ConflictingProjectDepotMappingsAreAmbiguous()
		{
			PerforceProjectCandidate first = CreateProject("Game/Game.uproject");
			PerforceProjectCandidate second = first with { DepotFile = "//Overlay/Game/Game.uproject" };

			ProjectContext context = Assert.Single((await CreateProvider(CreateDiscovery(first, second)).DiscoverAsync(default)).Contexts);

			Assert.Equal(ProjectContextAvailability.Ambiguous, context.Availability);
			Assert.Equal("Project 'Game/Game.uproject' has multiple depot mappings in client 'client-main'.", context.UnavailableReason);
		}

		[Fact]
		public async Task WorkspaceInspectionIssueDoesNotHideHealthyContexts()
		{
			PerforceDiscoveryResult result = CreateDiscovery(CreateProject("Game/Game.uproject")) with
			{
				Issues = new[] { new PerforceWorkspaceIssue { ClientName = "broken-client", Message = "inspection failed", IsTransient = true } }
			};

			ProjectContextDiscoveryResult discovery = await CreateProvider(result).DiscoverAsync(default);

			Assert.False(discovery.IsComplete);
			Assert.Single(discovery.Contexts);
		}

		[Fact]
		public async Task PermanentWorkspaceInspectionIssueAllowsAuthoritativeDiscovery()
		{
			PerforceDiscoveryResult result = CreateDiscovery(CreateProject("Game/Game.uproject")) with
			{
				Issues = new[] { new PerforceWorkspaceIssue { ClientName = "stale-client", Message = "client root is unavailable", IsTransient = false } }
			};

			ProjectContextDiscoveryResult discovery = await CreateProvider(result).DiscoverAsync(default);

			Assert.True(discovery.IsComplete);
			Assert.Single(discovery.Contexts);
		}

		[Theory]
		[InlineData(true, "Client-Main", "server-id|Client-Main")]
		[InlineData(false, "Client-Main", "server-id|CLIENT-MAIN")]
		public async Task WorkspaceIdentityUsesAuthoritativeServerIdentityAndCaseHandling(bool isCaseSensitive, string clientName, string expectedKey)
		{
			PerforceDiscoveryResult result = CreateDiscovery(CreateProject("Game/Game.uproject"));
			PerforceWorkspaceCandidate workspace = Assert.Single(result.Workspaces) with { ClientName = clientName };
			result = result with { ServerIdentity = "server-id", IsCaseSensitive = isCaseSensitive, Workspaces = new[] { workspace } };

			ProjectContext context = Assert.Single((await CreateProvider(result).DiscoverAsync(default)).Contexts);

			Assert.Equal(expectedKey, context.Workspace.Id.WorkspaceKey);
		}

		[Fact]
		public async Task TimedOutDiscoveryKeepsCompletedContextsAndReportsIncompleteRefresh()
		{
			PerforceDiscoveryResult result = CreateDiscovery(CreateProject("Game/Game.uproject")) with { TimedOut = true };

			ProjectContextDiscoveryResult discovery = await CreateProvider(result).DiscoverAsync(default);

			Assert.Single(discovery.Contexts);
			Assert.False(discovery.IsComplete);
			Assert.True(discovery.TimedOut);
			ProjectContextDiscoveryStatus status = Assert.Single(discovery.Statuses);
			Assert.False(status.Succeeded);
			Assert.Contains("timed out", status.Message);
		}

		[Fact]
		public async Task MissingCommandLineClientIsReportedInsteadOfConnectionGuidance()
		{
			ProjectContextDiscoveryResult discovery = await CreateFailingProvider(new Win32Exception(2)).DiscoverAsync(default);

			ProjectContextDiscoveryStatus status = Assert.Single(discovery.Statuses);
			Assert.False(status.Succeeded);
			Assert.Contains("command-line client (p4) not found", status.Message);
			Assert.DoesNotContain("Check the server", status.Message);
		}

		[Fact]
		public async Task OtherProcessStartFailureKeepsConnectionGuidance()
		{
			ProjectContextDiscoveryResult discovery = await CreateFailingProvider(new Win32Exception(5)).DiscoverAsync(default);

			ProjectContextDiscoveryStatus status = Assert.Single(discovery.Statuses);
			Assert.False(status.Succeeded);
			Assert.Contains("Check the server", status.Message);
		}

		static PerforceProjectContextProvider CreateProvider(PerforceDiscoveryResult result)
		{
			return new PerforceProjectContextProvider(new FakeSource(result), NullLogger<PerforceProjectContextProvider>.Instance);
		}

		static PerforceProjectContextProvider CreateFailingProvider(Exception exception)
		{
			return new PerforceProjectContextProvider(new FailingSource(exception), NullLogger<PerforceProjectContextProvider>.Instance);
		}

		static PerforceDiscoveryResult CreateDiscovery(params PerforceProjectCandidate[] projects)
		{
			return new PerforceDiscoveryResult
			{
				ServerIdentity = "perforce:1666",
				IsCaseSensitive = false,
				Workspaces = new[]
				{
					new PerforceWorkspaceCandidate
					{
						ClientName = "client-main",
						RootDirectory = WorkspaceRoot,
						Stream = "//Depot/Main",
						Projects = projects
					}
				},
				Issues = Array.Empty<PerforceWorkspaceIssue>()
			};
		}

		static PerforceProjectCandidate CreateProject(string relativePath)
		{
			return new PerforceProjectCandidate
			{
				ProjectRelativePath = relativePath,
				ProjectFile = Path.Combine(WorkspaceRoot, relativePath.Replace('/', Path.DirectorySeparatorChar)),
				DepotFile = $"//Depot/Main/{relativePath}",
				BranchDirectory = WorkspaceRoot,
				BranchDepotFile = "//Depot/Main/Engine/Build/Build.version",
				Availability = ProjectContextAvailability.Available
			};
		}

		static string WorkspaceRoot => Path.GetFullPath(Path.Combine(Path.GetTempPath(), "p4", "Main"));

		sealed class FakeSource : IPerforceProjectContextSource
		{
			readonly PerforceDiscoveryResult _result;

			public FakeSource(PerforceDiscoveryResult result)
			{
				_result = result;
			}

			public Task<PerforceDiscoveryResult> DiscoverAsync(PerforceSettings settings, CancellationToken timeoutToken, CancellationToken cancellationToken)
			{
				return Task.FromResult(_result);
			}
		}

		sealed class FailingSource : IPerforceProjectContextSource
		{
			readonly Exception _exception;

			public FailingSource(Exception exception)
			{
				_exception = exception;
			}

			public Task<PerforceDiscoveryResult> DiscoverAsync(PerforceSettings settings, CancellationToken timeoutToken, CancellationToken cancellationToken)
			{
				return Task.FromException<PerforceDiscoveryResult>(_exception);
			}
		}
	}
}
