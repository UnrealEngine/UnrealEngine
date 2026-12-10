// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class PerforceConnectionTests : IDisposable
	{
		readonly string _root = Path.Combine(Path.GetTempPath(), "UnrealToolbox.Tests", nameof(PerforceConnectionTests), Guid.NewGuid().ToString("N"));
		readonly PerforceSettings _defaults = new PerforceSettings("edge:1666", "sam") { ClientName = "unrelated-default" };

		public PerforceConnectionTests() => Directory.CreateDirectory(_root);
		public void Dispose() => Directory.Delete(_root, recursive: true);

		JsonConfig<PerforceConnectionSettings> CreateConfig()
			=> new JsonConfig<PerforceConnectionSettings>(new FileReference(Path.Combine(_root, "connections.json")));

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task MultipleConnectionsKeepWorkspaceIdentityAndSuccessfulResultsWhenAnotherFails(bool failCommit)
		{
			JsonConfig<PerforceConnectionSettings> config = CreateConfig();
			config.UpdateSettings(new PerforceConnectionSettings
			{
				Connections = new List<PerforceConnectionEntry> { new PerforceConnectionEntry { ServerAndPort = "commit:1666", UserName = "sam" } }
			});
			FakeSource source = new FakeSource(settings =>
			{
				Assert.Null(settings.ClientName);
				if (failCommit && settings.ServerAndPort == "commit:1666")
				{
					throw new IOException("Connection unavailable");
				}
				return CreateDiscovery(settings.ServerAndPort);
			});
			PerforceProjectContextProvider provider = new PerforceProjectContextProvider(source, NullLogger<PerforceProjectContextProvider>.Instance, config, _defaults);

			ProjectContextDiscoveryResult result = await provider.DiscoverAsync(default);

			Assert.Equal(2, source.Calls);
			Assert.Equal(failCommit ? 1 : 2, result.Contexts.Count);
			Assert.Equal(!failCommit, result.IsComplete);
			Assert.Equal(2, result.Statuses.Count);
			Assert.Equal(failCommit ? 1 : 0, result.Statuses.Count(status => !status.Succeeded));
			Assert.Contains(result.Contexts, context => context.Id.WorkspaceId.WorkspaceKey == "edge:1666|SAME-CLIENT");
			Assert.All(result.Contexts, context => Assert.Equal("sam", context.Properties["P4USER"]));
			if (!failCommit)
			{
				Assert.Contains(result.Contexts, context => context.Id.WorkspaceId.WorkspaceKey == "commit:1666|SAME-CLIENT" && context.Properties["P4PORT"] == "commit:1666");
			}
		}

		[Fact]
		public void InheritedAndSavedAliasesOfOneConnectionAreQueriedOnce()
		{
			PerforceConnectionSettings settings = new PerforceConnectionSettings
			{
				Connections = new List<PerforceConnectionEntry>
				{
					new PerforceConnectionEntry { ServerAndPort = " EDGE:1666 ", UserName = " sam " },
					new PerforceConnectionEntry { ServerAndPort = "edge:1666", UserName = "other" }
				}
			};

			IReadOnlyList<PerforceConnectionEntry> connections = settings.GetConnections(_defaults);

			Assert.Equal(2, connections.Count);
			Assert.Single(connections.Where(connection => connection.UserName == "sam"));
			Assert.Single(connections.Where(connection => connection.UserName == "other"));
			Assert.Equal("edge:1666", _defaults.ServerAndPort);
		}

		[Fact]
		public async Task InvalidConfiguredTransportIsRejectedBeforeStartingPerforce()
		{
			JsonConfig<PerforceConnectionSettings> config = CreateConfig();
			config.UpdateSettings(new PerforceConnectionSettings
			{
				UseDefaultConnection = false,
				Connections = new List<PerforceConnectionEntry> { new PerforceConnectionEntry { ServerAndPort = "rsh:command", UserName = "sam" } }
			});
			FakeSource source = new FakeSource(settings => CreateDiscovery(settings.ServerAndPort));
			PerforceProjectContextProvider provider = new PerforceProjectContextProvider(source, NullLogger<PerforceProjectContextProvider>.Instance, config, _defaults);

			ProjectContextDiscoveryResult result = await provider.DiscoverAsync(default);

			Assert.Equal(0, source.Calls);
			Assert.False(result.IsComplete);
			Assert.False(Assert.Single(result.Statuses).Succeeded);
		}

		[AvaloniaFact]
		public async Task SaveRefreshesWithNewConnectionsAndPersistsWithoutChangingGlobalDefaults()
		{
			JsonConfig<PerforceConnectionSettings> config = CreateConfig();
			FakeProfiles profiles = new FakeProfiles(() =>
			{
				Assert.False(config.Current.UseDefaultConnection);
				Assert.Equal("commit:1666", Assert.Single(config.Current.Connections).ServerAndPort);
			});
			using PerforceSettingsViewModel viewModel = new PerforceSettingsViewModel(config, profiles, NullLogger<PerforceSettingsViewModel>.Instance, _defaults);
			viewModel.UseDefaultConnection = false;
			viewModel.AddConnection();
			viewModel.Connections[0].ServerAndPort = "commit:1666";

			await viewModel.SaveAndRefreshAsync();

			Assert.Equal(1, profiles.RefreshCount);
			Assert.Null(viewModel.Error);
			Assert.Equal("edge:1666", _defaults.ServerAndPort);
			JsonConfig<PerforceConnectionSettings> reloaded = CreateConfig();
			Assert.True(reloaded.LoadSettings());
			Assert.False(reloaded.Current.UseDefaultConnection);
			Assert.Equal("commit:1666", Assert.Single(reloaded.Current.Connections).ServerAndPort);
		}

		[AvaloniaFact]
		public async Task SaveFailureDoesNotPublishUnsavedConnectionsOrStartDiscovery()
		{
			JsonConfig<PerforceConnectionSettings> config = CreateConfig();
			config.UpdateSettings(new PerforceConnectionSettings());
			Directory.CreateDirectory(Path.Combine(_root, "connections.json.incoming"));
			FakeProfiles profiles = new FakeProfiles();
			using PerforceSettingsViewModel viewModel = new PerforceSettingsViewModel(config, profiles, NullLogger<PerforceSettingsViewModel>.Instance, _defaults);
			viewModel.UseDefaultConnection = false;
			viewModel.AddConnection();
			viewModel.Connections[0].ServerAndPort = "commit:1666";

			await viewModel.SaveAndRefreshAsync();

			Assert.True(config.Current.UseDefaultConnection);
			Assert.Empty(config.Current.Connections);
			Assert.Equal(0, profiles.RefreshCount);
			Assert.NotNull(viewModel.Error);
		}

		PerforceDiscoveryResult CreateDiscovery(string server)
		{
			return new PerforceDiscoveryResult
			{
				ServerIdentity = server,
				IsCaseSensitive = false,
				EligibleWorkspaceCount = 1,
				Issues = Array.Empty<PerforceWorkspaceIssue>(),
				Workspaces = new[]
				{
					new PerforceWorkspaceCandidate
					{
						ClientName = "same-client",
						RootDirectory = _root,
						Stream = "//Depot/Main",
						Projects = new[]
						{
							new PerforceProjectCandidate
							{
								ProjectRelativePath = "Game/Game.uproject",
								ProjectFile = Path.Combine(_root, "Game", "Game.uproject"),
								DepotFile = "//Depot/Main/Game/Game.uproject",
								BranchDirectory = _root,
								Availability = ProjectContextAvailability.Available
							}
						}
					}
				}
			};
		}

		sealed class FakeSource : IPerforceProjectContextSource
		{
			readonly Func<PerforceSettings, PerforceDiscoveryResult> _discover;
			public int Calls { get; private set; }
			public FakeSource(Func<PerforceSettings, PerforceDiscoveryResult> discover) => _discover = discover;
			public Task<PerforceDiscoveryResult> DiscoverAsync(PerforceSettings settings, CancellationToken timeoutToken, CancellationToken cancellationToken)
			{
				Calls++;
				return Task.FromResult(_discover(settings));
			}
		}

		sealed class FakeProfiles : IWorkspaceProfileLoading
		{
			readonly Action? _onRefresh;
			public FakeProfiles(Action? onRefresh = null) => _onRefresh = onRefresh;
			public int RefreshCount { get; private set; }
			public bool IsLoadingWorkspaceProfiles => false;
			public bool HasStaleWorkspaceProfiles => false;
			public DateTimeOffset? WorkspaceProfileLoadingStartedAt => null;
			public ProjectContextSnapshot WorkspaceSnapshot => ProjectContextSnapshot.Empty;
			public event Action? OnWorkspaceProfileLoadingChanged;
			public Task RefreshWorkspaceProfilesAsync(CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				RefreshCount++;
				_onRefresh?.Invoke();
				OnWorkspaceProfileLoadingChanged?.Invoke();
				return Task.CompletedTask;
			}
		}
	}
}
