// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using EpicGames.Perforce;
using FluentAvalonia.Styling;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the form-section half of <see cref="DeployLegViewModel"/> (D-LC-9): the observable Perforce-connection and
	/// tool-identity fields the flight-plan form binds to, seeded at construction from the ambient Perforce environment
	/// and the plugin's persisted setting, with the username using the shared Perforce default, the
	/// lazy workspace enumeration the Workspace picker drives, and the manual refresh that re-queries on demand,
	/// unaffected by the lazy load's once-only guard and limited to one query at a time.
	/// </summary>
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class DeployLegFormTests
	{
		/// <summary>A Perforce environment with exactly the variables a test declares; anything else reads as unset.</summary>
		sealed class FakePerforceEnvironment : IPerforceEnvironment
		{
			readonly Dictionary<string, string> _variables;

			public FakePerforceEnvironment(Dictionary<string, string>? variables = null)
				=> _variables = new Dictionary<string, string>(variables ?? new Dictionary<string, string>(), StringComparer.OrdinalIgnoreCase);

			public string? GetValue(string name) => _variables.TryGetValue(name, out string? value) ? value : null;
			public IReadOnlyDictionary<string, string> GetAllVariables() => _variables;
		}

		sealed class FakeP4WorkspaceProvider : IP4WorkspaceProvider
		{
			readonly IReadOnlyList<P4Workspace> _workspaces;
			int _calls;

			public int Calls => Volatile.Read(ref _calls);
			public bool Unavailable { get; set; }
			public string? ResolvedPort { get; set; }
			public string? ResolvedUser { get; set; }
			public StringComparison NameComparison { get; set; } = StringComparison.Ordinal;
			public (string? Port, string? User) RequestedConnection { get; private set; }

			/// <summary>When set, a query parks until the gate completes, holding one load for the refresh guard.</summary>
			public TaskCompletionSource? Gate { get; set; }

			public FakeP4WorkspaceProvider(params P4Workspace[] workspaces) => _workspaces = workspaces;

			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceValidation(null));


			public async Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
			{
				RequestedConnection = (port, user);
				Interlocked.Increment(ref _calls);
				if (Gate != null)
				{
					await Gate.Task.WaitAsync(ct);
				}

				if (Unavailable)
				{
					throw new InvalidOperationException("Fixture unavailable.");
				}
				return new P4WorkspaceList(_workspaces, ResolvedPort ?? port, ResolvedUser ?? user, NameComparison);
			}
		}

		/// <summary>Execution-side dependencies the form half never touches — a call here is a test failure by itself.</summary>
		sealed class UnusedHordeToolService : IHordeToolService
		{
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct) => throw new NotSupportedException();

			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();

			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		sealed class UnusedProcessRunner : IProcessRunner
		{
			public void Start(ILaunchBlock launch) => throw new NotSupportedException();

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}

		static JsonConfig<UnrealOnboardSettings> Settings(Action<UnrealOnboardSettings>? configure = null)
		{
			// The store's in-memory Current is enough for seeding: nothing here loads or writes the file.
			JsonConfig<UnrealOnboardSettings> store = new JsonConfig<UnrealOnboardSettings>(
				new FileReference(Path.Combine(Path.GetTempPath(), $"uc-deploy-leg-{Guid.NewGuid():N}.json")));
			configure?.Invoke(store.Current);
			return store;
		}

		static DeployLegViewModel Build(
			IPerforceEnvironment environment,
			JsonConfig<UnrealOnboardSettings>? store = null,
			IP4WorkspaceProvider? workspaceProvider = null,
			JsonConfig<PerforceConnectionSettings>? connections = null)
		{
			IP4WorkspaceProvider provider = workspaceProvider ?? new FakeP4WorkspaceProvider();
			return new DeployLegViewModel(provider, store ?? Settings(), environment,
				NullLogger<DeployLegViewModel>.Instance, connections);
		}

		[Fact]
		public void The_perforce_connection_seeds_from_the_ambient_environment()
		{
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(new Dictionary<string, string>
			{
				["P4PORT"] = "ssl:perforce:1666",
				["P4USER"] = "buildmachine",
				["P4CLIENT"] = "ws-client",
			}));

			Assert.Equal("ssl:perforce:1666", leg.Port);
			Assert.Equal("buildmachine", leg.User);
			Assert.Equal("ws-client", leg.Client);
		}

		[Fact]
		public void The_workspace_root_is_not_seeded_from_the_environment()
		{
			// Root is the one field the user always supplies — by path or by picking a workspace.
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(new Dictionary<string, string>
			{
				["P4PORT"] = "ssl:perforce:1666",
				["P4ROOT"] = "D:/from-environment",
			}));

			Assert.Null(leg.Root);
		}

		[Fact]
		public void An_unset_username_uses_the_shared_Perforce_account_default()
		{
			DeployLegViewModel leg = Build(new FakePerforceEnvironment());

			// The displayed account matches the default used by Perforce connections.
			Assert.Null(leg.Port);
			Assert.Equal(new PerforceSettings(new FakePerforceEnvironment()).UserName, leg.User);
			Assert.Null(leg.Client);
			Assert.Null(leg.Root);
		}

		[Fact]
		public void A_partly_set_environment_seeds_only_the_variables_it_carries()
		{
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(new Dictionary<string, string>
			{
				["P4USER"] = "buildmachine",
			}));

			Assert.Equal("buildmachine", leg.User);
			Assert.Null(leg.Port);
			Assert.Null(leg.Client);
		}

		[Fact]
		public void The_tool_identity_seeds_from_the_persisted_setting()
		{
			JsonConfig<UnrealOnboardSettings> store = Settings(settings =>
			{
				settings.DeployToolId = "deploy-tool-linux";
				settings.DeployToolPinnedDeploymentId = "6512c0f8e1b2a3d4c5b6a7f8";
			});

			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), store);

			Assert.Equal("deploy-tool-linux", leg.ToolId);
			Assert.Equal("6512c0f8e1b2a3d4c5b6a7f8", leg.PinnedDeploymentId);
		}

		[Fact]
		public void An_unpinned_setting_seeds_a_null_deployment_id()
		{
			// Null pinned deployment means "latest" — never an empty string standing in for unset.
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), Settings());

			Assert.Equal(new UnrealOnboardSettings().DeployToolId, leg.ToolId);
			Assert.Null(leg.PinnedDeploymentId);
		}

		[Fact]
		public void The_connection_fields_are_observable()
		{
			DeployLegViewModel leg = Build(new FakePerforceEnvironment());
			List<string?> changed = new List<string?>();
			leg.PropertyChanged += (sender, args) => changed.Add(args.PropertyName);

			leg.Port = "ssl:perforce:1666";
			leg.User = "buildmachine";
			leg.Client = "ws-client";
			leg.Root = "D:/ws";
			leg.ToolId = "deploy-tool-linux";
			leg.PinnedDeploymentId = "dep-1";

			Assert.Contains(nameof(DeployLegViewModel.Port), changed);
			Assert.Contains(nameof(DeployLegViewModel.User), changed);
			Assert.Contains(nameof(DeployLegViewModel.Client), changed);
			Assert.Contains(nameof(DeployLegViewModel.Root), changed);
			Assert.Contains(nameof(DeployLegViewModel.ToolId), changed);
			Assert.Contains(nameof(DeployLegViewModel.PinnedDeploymentId), changed);
		}

		[Fact]
		public void A_connection_workspace_name_and_root_make_the_section_valid()
		{
			DeployLegViewModel leg = Build(new FakePerforceEnvironment());
			List<string?> changed = new List<string?>();
			leg.PropertyChanged += (sender, args) => changed.Add(args.PropertyName);

			Assert.False(leg.IsValid);

			leg.Root = Path.Combine(Path.GetTempPath(), "ws");
			Assert.False(leg.IsValid);
			leg.Client = "ws-client";
			Assert.False(leg.IsValid);
			leg.Port = "ssl:fixture:1666";

			Assert.True(leg.IsValid);
			Assert.Contains(nameof(DeployLegViewModel.IsValid), changed);
		}

		[Fact]
		public async Task This_machines_workspaces_are_enumerated_once_when_the_picker_is_first_shown()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(
				new P4Workspace("ws-a", "D:/ws-a", "//Project/Main"),
				new P4Workspace("ws-b", "D:/ws-b", null));
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);

			Assert.Equal(0, provider.Calls);

			// 0 = Path, 1 = Workspace: the query runs only when the Workspace picker is first shown.
			leg.WorkspaceTabIndex = 1;

			// Arrived rows remain visible during the short loading floor.
			Assert.True(leg.IsLoadingWorkspaces);
			Assert.True(leg.HasWorkspaces);
			Assert.False(leg.ShowWorkspaceSkeleton);
			Assert.False(leg.ShowNoWorkspaces);

			await WaitForWorkspacesAsync(leg, provider, 1);

			Assert.Equal(1, provider.Calls);
			Assert.Equal(new[] { "ws-a", "ws-b" }, Array.ConvertAll(leg.Workspaces.ToArray(), workspace => workspace.Name));
			Assert.True(leg.HasWorkspaces);
			Assert.False(leg.IsLoadingWorkspaces);

			leg.WorkspaceTabIndex = 0;
			leg.WorkspaceTabIndex = 1;

			Assert.Equal(1, provider.Calls);
		}

		[Fact]
		public async Task An_empty_workspace_list_reads_as_no_workspaces()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider();
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);

			leg.WorkspaceTabIndex = 1;
			await WaitForWorkspacesAsync(leg, provider, 1);

			Assert.True(leg.ShowNoWorkspaces);
			Assert.False(leg.HasWorkspaces);
			Assert.False(leg.IsLoadingWorkspaces);
		}

		[Fact]
		public async Task Refreshing_re_queries_after_the_lazy_load_already_ran()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(new P4Workspace("ws-a", "D:/ws-a", null));
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);

			// The once-only guard has fired: the automatic load will not run again for this session.
			leg.WorkspaceTabIndex = 1;
			await WaitForWorkspacesAsync(leg, provider, 1);
			leg.WorkspaceTabIndex = 0;
			leg.WorkspaceTabIndex = 1;

			Assert.Equal(1, provider.Calls);

			// A user-initiated refresh is not subject to that guard.
			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 2);

			Assert.Equal(2, provider.Calls);
			Assert.Equal("ws-a", Assert.Single(leg.Workspaces).Name);

			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 3);

			Assert.Equal(3, provider.Calls);
		}

		[Fact]
		public async Task Refreshing_while_a_query_is_in_flight_does_not_start_a_second_one()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(new P4Workspace("ws-a", "D:/ws-a", null))
			{
				Gate = new TaskCompletionSource(),
			};
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);

			leg.RefreshWorkspacesCommand.Execute(null);

			try
			{
				Assert.True(leg.IsLoadingWorkspaces);
				Assert.Equal(1, provider.Calls);

				// Disabled for the button, and a no-op if invoked anyway — ICommand.Execute does not consult CanExecute.
				Assert.False(leg.CanRefreshWorkspaces);
				Assert.False(leg.RefreshWorkspacesCommand.CanExecute(null));
				leg.RefreshWorkspacesCommand.Execute(null);

				Assert.Equal(1, provider.Calls);
			}
			finally
			{
				provider.Gate.SetResult();
			}
			await WaitForWorkspacesAsync(leg, provider, 1);

			// Once the query settles the command is live again, so a refresh is never latched off.
			Assert.Equal(1, provider.Calls);
			Assert.True(leg.CanRefreshWorkspaces);
			Assert.True(leg.RefreshWorkspacesCommand.CanExecute(null));
		}

		[Fact]
		public async Task A_finished_query_re_enables_the_refresh_command_for_the_view()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(new P4Workspace("ws-a", "D:/ws-a", null))
			{
				Gate = new TaskCompletionSource(),
			};
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			int canExecuteChanges = 0;
			TaskCompletionSource reenabled = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			leg.RefreshWorkspacesCommand.CanExecuteChanged += (sender, args) =>
			{
				if (Interlocked.Increment(ref canExecuteChanges) >= 2 && leg.RefreshWorkspacesCommand.CanExecute(null))
				{
					reenabled.TrySetResult();
				}
			};

			leg.RefreshWorkspacesCommand.Execute(null);
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 1);

			// The button's enabled state tracks the load without the view polling for it.
			await reenabled.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.True(leg.RefreshWorkspacesCommand.CanExecute(null));
		}

		[Fact]
		public void Picking_a_workspace_fills_both_the_root_and_the_client()
		{
			DeployLegViewModel leg = Build(new FakePerforceEnvironment());
			string root = Path.Combine(Path.GetTempPath(), "ws-a");

			leg.SelectedWorkspace = new P4Workspace("ws-a", root, "//Project/Main", "ssl:fixture:1666", "fixture-user");

			Assert.Equal(root, leg.Root);
			Assert.Equal("ws-a", leg.Client);
			Assert.True(leg.IsValid);
		}

		[Fact]
		public void The_deploy_editor_is_bindable_and_its_executor_is_keyed_deploy()
		{
			Assert.True(typeof(ObservableObject).IsAssignableFrom(typeof(DeployLegViewModel)));
			Assert.True(typeof(ILegEditor).IsAssignableFrom(typeof(DeployLegViewModel)));
			Assert.False(typeof(ILeg).IsAssignableFrom(typeof(DeployLegViewModel)));
			Assert.Equal("deploy", typeof(DeployLeg).GetCustomAttribute<LegTypeAttribute>()!.Type);
		}

		[Theory]
		[InlineData("ProjectMain")]
		[InlineData("UE5")]
		[InlineData("user_PC.Project-Main")]
		public void Formatted_workspace_names_pass_local_validation(string name)
		{
			Assert.Null(WorkspaceValidation.Validate(name, Path.Combine(Path.GetTempPath(), "workspace")));
		}

		[Theory]
		[InlineData("work", "work/nested", false)]
		[InlineData("work/nested", "work", false)]
		[InlineData("work", "work-other", true)]
		[InlineData("work/child/..", "work/", false)]
		public void Workspace_conflicts_use_normalized_paths_and_directory_boundaries(string root, string existingRoot, bool allowed)
		{
			string? message = WorkspaceValidation.ValidateExisting("new-workspace", Path.Combine(Path.GetTempPath(), root),
				new[] { new P4Workspace("existing", Path.Combine(Path.GetTempPath(), existingRoot), null) });
			Assert.Equal(allowed, message == null);
		}

		[Fact]
		public void Case_variants_cannot_bypass_overlap_checks_or_move_reused_workspaces()
		{
			string root = Path.Combine(Path.GetTempPath(), "WORK");
			P4Workspace workspace = new P4Workspace("existing", Path.Combine(Path.GetTempPath(), "work"), null);
			string? message = WorkspaceValidation.ValidateExisting("new-workspace", root, new[] { workspace });
			Assert.Equal(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), message != null);
			string? nestedMessage = WorkspaceValidation.ValidateExisting("new-workspace", Path.Combine(root, "child"), new[] { workspace });
			Assert.Equal(OperatingSystem.IsWindows() || OperatingSystem.IsMacOS(), nestedMessage != null);
			string? reuseMessage = WorkspaceValidation.ValidateExisting("existing", root, new[] { workspace });
			Assert.Equal(!OperatingSystem.IsWindows(), reuseMessage != null);
		}

		[Fact]
		public async Task Changing_connection_discards_a_pending_workspace_list()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(new P4Workspace("ws-a", "D:/ws-a", null)) { Gate = new TaskCompletionSource() };
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.RefreshWorkspacesCommand.Execute(null);
			leg.Port = "ssl:different:1666";
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 1);
			Assert.Empty(leg.Workspaces);
			Assert.Null(leg.SelectedWorkspace);
		}

		[Theory]
		[InlineData(null)]
		[InlineData("ssl:chosen:1666")]
		public async Task Refresh_honors_the_displayed_server_and_resolves_the_account(string? displayedPort)
		{
			P4Workspace workspace = new P4Workspace("ws-a", Path.Combine(Path.GetTempPath(), "ws-a"), null, displayedPort ?? "ssl:configured:1666", "configured-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace) { ResolvedPort = workspace.Port, ResolvedUser = workspace.User };
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.Port = displayedPort;
			leg.User = "previous-user";

			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 1);
			Assert.Equal(displayedPort, provider.RequestedConnection.Port);
			Assert.Null(provider.RequestedConnection.User);
			leg.SelectedWorkspace = Assert.Single(leg.Workspaces);

			Assert.Equal(workspace.Port, leg.Port);
			Assert.Equal("configured-user", leg.User);
			Assert.Equal(workspace.Name, leg.Client);
			Assert.Equal(workspace.Root, leg.Root);
			Assert.Same(workspace, leg.SelectedWorkspace);
			Assert.Same(workspace, Assert.Single(leg.Workspaces));
			Assert.True(leg.IsValid);
			Assert.Null(leg.ValidationMessage);
			FlightPlanContext context = new FlightPlanContext();
			leg.SeedContext(context);
			Assert.Equal(workspace.Port, context.Get<string>(DeployLegViewModel.PortKey));
			Assert.Equal(workspace.User, context.Get<string>(DeployLegViewModel.UserKey));
		}

		[Fact]
		public async Task An_empty_refresh_updates_the_account_without_a_workspace_selection()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider() { ResolvedPort = "ssl:chosen:1666", ResolvedUser = "new-user" };
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.Port = "ssl:chosen:1666";
			leg.User = "old-user";
			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 1);
			Assert.Equal("new-user", leg.User);
			Assert.Equal("ssl:chosen:1666", leg.Port);
			Assert.Empty(leg.Workspaces);
			Assert.True(leg.ShowNoWorkspaces);
			Assert.Null(leg.WorkspaceRefreshMessage);
			Assert.Equal("Workspaces from ssl:chosen:1666", leg.WorkspaceSource);
		}

		[Fact]
		public async Task A_failed_refresh_retains_rows_and_source_and_retry_clears_the_message()
		{
			P4Workspace workspace = new P4Workspace("ws-a", "D:/ws-a", null, "ssl:original:1666", "user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace) { ResolvedPort = workspace.Port, ResolvedUser = workspace.User };
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 1);
			leg.Port = "ssl:unavailable.invalid:1666";
			provider.Unavailable = true;
			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 2);
			Assert.Equal("ssl:unavailable.invalid:1666", provider.RequestedConnection.Port);
			Assert.Same(workspace, Assert.Single(leg.Workspaces));
			Assert.Equal("Workspaces from ssl:original:1666", leg.WorkspaceSource);
			Assert.Contains("Couldn't refresh", leg.WorkspaceRefreshMessage);
			Assert.False(leg.ShowNoWorkspaces);
			leg.SelectedWorkspace = workspace;
			Assert.Equal("ssl:original:1666", leg.Port);
			provider.Unavailable = false;
			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 3);
			Assert.Null(leg.WorkspaceRefreshMessage);
		}

		[Fact]
		public void Changing_the_tool_selection_notifies_validity()
		{
			DeployLegViewModel leg = Build(new FakePerforceEnvironment());
			leg.SelectedWorkspace = new P4Workspace("ws-a", Path.Combine(Path.GetTempPath(), "ws-a"), null, "ssl:fixture:1666", "fixture-user");
			string toolId = leg.ToolId;
			List<string?> changes = new List<string?>();
			leg.PropertyChanged += (sender, args) => changes.Add(args.PropertyName);

			leg.ToolId = " ";
			Assert.False(leg.IsValid);
			Assert.Contains(nameof(DeployLegViewModel.IsValid), changes);
			changes.Clear();
			leg.ToolId = toolId;
			Assert.True(leg.IsValid);
			Assert.Contains(nameof(DeployLegViewModel.IsValid), changes);
		}

		[Theory]
		[InlineData(OnboardInputNames.Port)]
		[InlineData(OnboardInputNames.User)]
		public async Task Applying_a_selected_workspace_with_a_different_connection_requires_correction(string field)
		{
			P4Workspace selected = new P4Workspace("selected", Path.Combine(Path.GetTempPath(), "selected"), null, "ssl:selected:1666", "selected-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(selected);
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			Dictionary<string, string?> values = new Dictionary<string, string?>
			{
				[OnboardInputNames.Port] = selected.Port,
				[OnboardInputNames.User] = selected.User,
				[OnboardInputNames.Client] = selected.Name,
				[OnboardInputNames.Root] = selected.Root,
			};
			values[field] = field == OnboardInputNames.Port ? "ssl:other:1666" : "other-user";
			leg.ApplyDraft(new OnboardInputDraft(new BoardingPass("main", "{}", "//Fixture/Main")) { SelectedWorkspace = selected, Values = values });
			await WaitForWorkspacesAsync(leg, provider, 1);

			Assert.Equal(values[OnboardInputNames.Port], leg.Port);
			Assert.Equal(values[OnboardInputNames.User], leg.User);
			Assert.Same(selected, leg.SelectedWorkspace);
			Assert.False(leg.IsValid);
			Assert.Contains("server and user", leg.ValidationMessage);
		}

		[Theory]
		[InlineData(OnboardInputNames.Port)]
		[InlineData(OnboardInputNames.User)]
		public async Task Applying_a_manual_connection_during_lookup_does_not_force_an_unrequested_reload(string field)
		{
			P4Workspace original = new P4Workspace("original", Path.Combine(Path.GetTempPath(), "original"), null, "ssl:original:1666", "original-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(original)
			{
				Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously),
			};
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = original.Port!, UserName = original.User! };
			Assert.True(leg.IsLoadingWorkspaces);
			Dictionary<string, string?> values = new Dictionary<string, string?>
			{
				[OnboardInputNames.Port] = original.Port,
				[OnboardInputNames.User] = original.User,
				[OnboardInputNames.Client] = "manual-client",
				[OnboardInputNames.Root] = Path.Combine(Path.GetTempPath(), "manual-workspace"),
			};
			values[field] = field == OnboardInputNames.Port ? "ssl:manual:1666" : "manual-user";
			try
			{
				leg.ApplyDraft(new OnboardInputDraft(new BoardingPass("main", "{}", "//Fixture/Main")) { Values = values });
			}
			finally
			{
				provider.Gate.TrySetResult();
			}
			await WaitForWorkspacesAsync(leg, provider, 1);

			Assert.Equal(1, provider.Calls);
			Assert.Equal(0, leg.WorkspaceTabIndex);
			Assert.Null(leg.SelectedWorkspace);
			Assert.Empty(leg.Workspaces);
			Assert.Equal(values[OnboardInputNames.Port], leg.Port);
			Assert.Equal(values[OnboardInputNames.User], leg.User);
			leg.WorkspaceTabIndex = 1;
			await WaitForWorkspacesAsync(leg, provider, 2);
			Assert.Equal((values[OnboardInputNames.Port], values[OnboardInputNames.User]), provider.RequestedConnection);
		}

		[Theory]
		[InlineData(false, OnboardInputNames.Port, false)]
		[InlineData(false, OnboardInputNames.User, false)]
		[InlineData(true, OnboardInputNames.Port, false)]
		[InlineData(true, OnboardInputNames.User, false)]
		[InlineData(true, OnboardInputNames.Port, true)]
		[InlineData(true, OnboardInputNames.User, true)]
		public async Task Applying_a_draft_reloads_the_changed_connection_without_replacing_explicit_input(bool pendingLookup, string changedField, bool explicitNull)
		{
			P4Workspace original = new P4Workspace("original", Path.Combine(Path.GetTempPath(), "original"), null, "ssl:original:1666", "original-user");
			P4Workspace selected = new P4Workspace("selected", Path.Combine(Path.GetTempPath(), "selected"), null,
				changedField == OnboardInputNames.Port ? "ssl:changed:1666" : original.Port,
				changedField == OnboardInputNames.User ? "changed-user" : original.User);
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(original, selected)
			{
				Gate = pendingLookup ? new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously) : null,
			};
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = original.Port!, UserName = original.User! };
			if (!pendingLookup)
			{
				await WaitForWorkspacesAsync(leg, provider, 1);
			}
			Dictionary<string, string?> values = new Dictionary<string, string?>
			{
				[OnboardInputNames.Port] = selected.Port,
				[OnboardInputNames.User] = selected.User,
				[OnboardInputNames.Client] = selected.Name,
				[OnboardInputNames.Root] = selected.Root,
			};
			if (explicitNull)
			{
				values[changedField] = null;
			}
			provider.ResolvedPort = selected.Port;
			provider.ResolvedUser = selected.User;
			try
			{
				leg.ApplyDraft(new OnboardInputDraft(new BoardingPass("main", "{}", "//Fixture/Main")) { SelectedWorkspace = selected, Values = values });
			}
			finally
			{
				provider.Gate?.TrySetResult();
			}
			await WaitForWorkspacesAsync(leg, provider, 2);

			Assert.Null(leg.SelectedConnection);
			Assert.Equal((values[OnboardInputNames.Port], values[OnboardInputNames.User]), provider.RequestedConnection);
			Assert.Equal(values[OnboardInputNames.Port], leg.Port);
			Assert.Equal(values[OnboardInputNames.User], leg.User);
			Assert.Equal(selected, leg.SelectedWorkspace);
			Assert.Equal(selected.Name, leg.Client);
			Assert.Equal(selected.Root, leg.Root);
			Assert.Equal($"Workspaces from {selected.Port}", leg.WorkspaceSource);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Applying_a_draft_during_lookup_preserves_its_unchanged_connection_and_review(bool selectWorkspace)
		{
			P4Workspace workspace = new P4Workspace("selected", Path.Combine(Path.GetTempPath(), "selected"), "//Fixture/Main", "ssl:input:1666", "input-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace)
			{
				Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously),
				ResolvedPort = "ssl:normalized:1666",
				ResolvedUser = "normalized-user",
			};
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.Port = workspace.Port;
			leg.User = workspace.User;
			leg.WorkspaceTabIndex = 1;
			Assert.True(leg.IsLoadingWorkspaces);
			P4WorkspaceValidation check = new P4WorkspaceValidation(null, workspace);
			try
			{
				leg.ApplyDraft(new OnboardInputDraft(new BoardingPass("main", "{}", "//Fixture/Main"))
				{
					SelectedWorkspace = selectWorkspace ? workspace : null,
					Values = new Dictionary<string, string?>
					{
						[OnboardInputNames.Port] = workspace.Port,
						[OnboardInputNames.User] = workspace.User,
						[OnboardInputNames.Client] = workspace.Name,
						[OnboardInputNames.Root] = workspace.Root,
					},
					WorkspaceReview = new OnboardWorkspaceReview(workspace.Port, workspace.User, workspace.Name, workspace.Root, workspace.Stream, check),
				});
			}
			finally
			{
				provider.Gate.TrySetResult();
			}
			await WaitForWorkspacesAsync(leg, provider, 2);

			Assert.Equal(workspace.Port, leg.Port);
			Assert.Equal(workspace.User, leg.User);
			Assert.Equal((workspace.Port, workspace.User), provider.RequestedConnection);
			Assert.Equal(workspace.Name, leg.Client);
			Assert.Equal(workspace.Root, leg.Root);
			Assert.Same(check, leg.WorkspaceCheck);
			Assert.Same(workspace, Assert.Single(leg.Workspaces));
			Assert.Equal(selectWorkspace ? workspace : null, leg.SelectedWorkspace);
		}

		[Fact]
		public async Task A_failed_draft_connection_reload_retains_existing_rows_and_source()
		{
			P4Workspace original = new P4Workspace("original", Path.Combine(Path.GetTempPath(), "original"), null, "ssl:original:1666", "original-user");
			P4Workspace selected = original with { Port = "ssl:unavailable:1666", User = "selected-user" };
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(original);
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = original.Port!, UserName = original.User! };
			await WaitForWorkspacesAsync(leg, provider, 1);
			provider.Unavailable = true;
			leg.ApplyDraft(new OnboardInputDraft(new BoardingPass("main", "{}", "//Fixture/Main"))
			{
				SelectedWorkspace = selected,
				Values = new Dictionary<string, string?> { [OnboardInputNames.Port] = selected.Port, [OnboardInputNames.User] = selected.User },
			});
			await WaitForWorkspacesAsync(leg, provider, 2);

			Assert.Null(leg.SelectedConnection);
			Assert.Equal(selected.Port, leg.Port);
			Assert.Equal(selected.User, leg.User);
			Assert.Equal(selected, leg.SelectedWorkspace);
			Assert.Same(original, Assert.Single(leg.Workspaces));
			Assert.Equal($"Workspaces from {original.Port}", leg.WorkspaceSource);
			Assert.Contains("Couldn't refresh", leg.WorkspaceRefreshMessage);
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task A_workspace_lookup_preserves_a_newer_check_for_unchanged_inputs(bool reviewedBeforeLookup, bool clearReview)
		{
			P4Workspace workspace = new P4Workspace("selected", Path.Combine(Path.GetTempPath(), "selected"), "//Fixture/Main", "ssl:input:1666", "input-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace)
			{
				Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously),
			};
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.SelectedWorkspace = workspace;
			leg.ApplyWorkspaceCheck(reviewedBeforeLookup ? new P4WorkspaceValidation(null, workspace) : null);
			leg.WorkspaceTabIndex = 1;
			P4WorkspaceValidation? newerCheck = clearReview ? null : new P4WorkspaceValidation(null, workspace, HasOpenedFiles: true);
			try
			{
				Assert.True(leg.IsLoadingWorkspaces);
				leg.ApplyWorkspaceCheck(newerCheck);
			}
			finally
			{
				provider.Gate.TrySetResult();
			}
			await WaitForWorkspacesAsync(leg, provider, 1);

			Assert.Same(newerCheck, leg.WorkspaceCheck);
			Assert.Equal(!clearReview, leg.IsWorkspaceReuseBlocked);
			Assert.Equal(workspace, leg.SelectedWorkspace);
			Assert.Equal(workspace.Name, leg.Client);
			Assert.Equal(workspace.Root, leg.Root);
		}

		[Theory]
		[InlineData(StringComparison.OrdinalIgnoreCase, true)]
		[InlineData(StringComparison.Ordinal, false)]
		public async Task Selected_workspace_client_casing_uses_the_refreshed_server_rule(StringComparison comparison, bool matches)
		{
			P4Workspace workspace = new P4Workspace("Workspace", Path.Combine(Path.GetTempPath(), "selected-root"), null, "ssl:fixture:1666", "fixture-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace) { NameComparison = comparison };
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.ApplyDraft(new OnboardInputDraft(new BoardingPass("main", "{}", "//Fixture/Main"))
			{
				SelectedWorkspace = workspace,
				Values = new Dictionary<string, string?> { [OnboardInputNames.Client] = "WORKSPACE" },
			});
			await WaitForWorkspacesAsync(leg, provider, 1);

			Assert.Equal(matches, leg.IsValid);
			Assert.Equal("WORKSPACE", leg.Client);
			Assert.Equal(workspace, leg.SelectedWorkspace);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task A_resolved_connection_change_clears_the_previous_workspace_review_and_saved_account(bool serverChanges)
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider();
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = "ssl:original:1666", UserName = "original-user" };
			await WaitForWorkspacesAsync(leg, provider, 1);
			leg.Client = "reviewed-client";
			leg.Root = Path.Combine(Path.GetTempPath(), "reviewed-root");
			leg.ApplyWorkspaceCheck(new P4WorkspaceValidation(null, new P4Workspace(leg.Client!, leg.Root!, null, leg.Port, leg.User)));
			provider.ResolvedPort = serverChanges ? "ssl:resolved:1666" : leg.Port;
			provider.ResolvedUser = serverChanges ? leg.User : "resolved-user";

			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 2);

			Assert.Equal(provider.ResolvedPort, leg.Port);
			Assert.Equal(provider.ResolvedUser, leg.User);
			Assert.Null(leg.SelectedConnection);
			Assert.Null(leg.WorkspaceCheck);
		}

		[Fact]
		public async Task Applying_unchanged_draft_connection_keeps_the_saved_account_and_loaded_rows()
		{
			P4Workspace workspace = new P4Workspace("original", Path.Combine(Path.GetTempPath(), "original"), null, "ssl:original:1666", "original-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace);
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			PerforceConnectionEntry connection = new PerforceConnectionEntry { ServerAndPort = workspace.Port!, UserName = workspace.User! };
			leg.SelectedConnection = connection;
			await WaitForWorkspacesAsync(leg, provider, 1);
			leg.ApplyDraft(new OnboardInputDraft(new BoardingPass("main", "{}", "//Fixture/Main")) { SelectedWorkspace = workspace });

			Assert.Same(connection, leg.SelectedConnection);
			Assert.Equal(1, provider.Calls);
			Assert.Same(workspace, Assert.Single(leg.Workspaces));
			Assert.Same(workspace, leg.SelectedWorkspace);
		}

		[Fact]
		public async Task New_plans_use_shared_suggestions_and_retry_preserves_missing_recorded_inputs()
		{
			BoardingPass pass = new BoardingPass("main", "{}", "//Fixture/Main");
			FakePerforceEnvironment environment = new FakePerforceEnvironment(new Dictionary<string, string> { ["P4PORT"] = "ssl:fixture:1666" });
			DeployLegViewModel fresh = Build(environment);
			FakeP4WorkspaceProvider workspaces = new FakeP4WorkspaceProvider();
			UnusedHordeToolService tools = new UnusedHordeToolService();
			DeployLeg executor = new DeployLeg(workspaces, tools, new UnusedProcessRunner(), new UnattendedDeployResources());
			OnboardInputPreparation inputs = new OnboardInputPreparation(() => LegRegistry.Build(new[] { executor }),
				workspaces, Settings(), environment, tools,
				NullLogger<OnboardInputPreparation>.Instance, () => new[] { new OnboardDrive("D:/", 1000) });
			OnboardInputDescription description = await inputs.DescribeAsync(new OnboardInputDraft(pass), CancellationToken.None);
			using FlightPlanViewModel plan = new FlightPlanViewModel(new NullUnrealOnboardCoordinator(), "main", pass,
				new[] { new FlightPlanLeg(pass.Legs[0], fresh) }, prefill: description.Draft);
			Assert.Contains("Fixture-Main", fresh.Client);
			DeployLegViewModel restored = Build(environment);
			OnboardInputDraft previous = new OnboardInputDraft(pass)
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Client] = "recorded-client", [OnboardInputNames.Root] = null },
				IsRetry = true,
			};
			using FlightPlanViewModel retry = new FlightPlanViewModel(new NullUnrealOnboardCoordinator(), "retry", pass,
				new[] { new FlightPlanLeg(pass.Legs[0], restored) }, prefill: previous);
			Assert.Equal("recorded-client", restored.Client);
			Assert.Null(restored.Root);
			Assert.False(retry.CanLaunch);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Typed_prefill_preserves_explicit_workspace_conflicts_and_null_through_lookup(bool clearRoot)
		{
			P4Workspace workspace = new P4Workspace("selected-client", Path.Combine(Path.GetTempPath(), "selected-root"),
				"//Fixture/Main", "ssl:selected:1666", "selected-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace) { Gate = new TaskCompletionSource() };
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			BoardingPass pass = new BoardingPass("main", "{}", "//Fixture/Main");
			string? root = clearRoot ? null : Path.Combine(Path.GetTempPath(), "explicit-root");
			OnboardInputDraft draft = new OnboardInputDraft(pass)
			{
				SelectedWorkspace = workspace,
				Values = new Dictionary<string, string?>
				{
					[OnboardInputNames.Port] = "ssl:explicit:1666",
					[OnboardInputNames.User] = "explicit-user",
					[OnboardInputNames.Client] = "explicit-client",
					[OnboardInputNames.Root] = root,
				},
			};
			using FlightPlanViewModel form = new FlightPlanViewModel(new NullUnrealOnboardCoordinator(), "main", pass,
				new[] { new FlightPlanLeg(pass.Legs[0], leg) }, prefill: draft);
			AssertPrefill();
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 1);
			AssertPrefill();
			FlightPlanContext context = new FlightPlanContext();
			leg.SeedContext(context);
			Assert.Equal("ssl:explicit:1666", context.Get<string>(DeployLeg.PortKey));
			Assert.Equal("explicit-user", context.Get<string>(DeployLeg.UserKey));
			Assert.Equal("explicit-client", context.Get<string>(DeployLeg.ClientKey));
			Assert.Equal(root, context.Get<string>(DeployLeg.RootKey));

			void AssertPrefill()
			{
				Assert.Equal("ssl:explicit:1666", leg.Port);
				Assert.Equal("explicit-user", leg.User);
				Assert.Equal("explicit-client", leg.Client);
				Assert.Equal(root, leg.Root);
				Assert.Equal(workspace, leg.SelectedWorkspace);
				Assert.False(form.CanConfirm);
				Assert.False(form.CanLaunch);
			}
		}

		[Theory]
		[InlineData(OnboardInputNames.Port)]
		[InlineData(OnboardInputNames.User)]
		public async Task Typed_prefill_keeps_explicit_null_connection_until_the_user_refreshes(string missingField)
		{
			P4Workspace workspace = new P4Workspace("selected-client", Path.Combine(Path.GetTempPath(), "selected-root"),
				"//Fixture/Main", "ssl:selected:1666", "selected-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace)
			{
				Gate = new TaskCompletionSource(),
				ResolvedPort = workspace.Port,
				ResolvedUser = workspace.User,
			};
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			BoardingPass pass = new BoardingPass("main", "{}", "//Fixture/Main");
			Dictionary<string, string?> values = new Dictionary<string, string?>
			{
				[OnboardInputNames.Port] = workspace.Port,
				[OnboardInputNames.User] = workspace.User,
				[OnboardInputNames.Client] = workspace.Name,
				[OnboardInputNames.Root] = workspace.Root,
				[missingField] = null,
			};
			OnboardInputDraft draft = new OnboardInputDraft(pass) { SelectedWorkspace = workspace, Values = values };
			using FlightPlanViewModel form = new FlightPlanViewModel(new NullUnrealOnboardCoordinator(), "main", pass,
				new[] { new FlightPlanLeg(pass.Legs[0], leg) }, prefill: draft);
			Assert.False(form.CanConfirm);
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 1);
			Assert.Equal(values[OnboardInputNames.Port], leg.Port);
			Assert.Equal(values[OnboardInputNames.User], leg.User);
			Assert.Equal(workspace.Name, leg.Client);
			Assert.Equal(workspace.Root, leg.Root);
			Assert.Equal(workspace, leg.SelectedWorkspace);
			Assert.False(form.CanConfirm);
			Assert.False(form.CanLaunch);
			FlightPlanContext context = new FlightPlanContext();
			leg.SeedContext(context);
			Assert.Null(context.Get<string>(missingField == OnboardInputNames.Port ? DeployLeg.PortKey : DeployLeg.UserKey));

			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 2);
			Assert.Equal(workspace.Port, leg.Port);
			Assert.Equal(workspace.User, leg.User);
			Assert.True(form.CanConfirm);
		}

		[AvaloniaFact]
		public async Task Saved_connection_picker_keeps_the_paired_account_on_refresh_and_preserves_manual_inputs()
		{
			JsonConfig<PerforceConnectionSettings> config = new JsonConfig<PerforceConnectionSettings>(
				new FileReference(Path.Combine(Path.GetTempPath(), $"onboard-connections-{Guid.NewGuid():N}.json")));
			PerforceConnectionEntry selected = new PerforceConnectionEntry { ServerAndPort = "ssl:chosen:1666", UserName = "chosen-user" };
			config.Current.Connections.Add(selected);
			config.Current.Connections.Add(selected);
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider();
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider, connections: config);
			leg.Client = "manual-client";
			leg.Root = Path.Combine(Path.GetTempPath(), "manual-root");
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			try
			{
				DeployLegView view = new DeployLegView { DataContext = leg };
				ComboBox picker = Assert.IsType<ComboBox>(view.FindControl<ComboBox>("PerforceConnections"));
				PerforceConnectionEntry choice = Assert.Single(leg.Connections.Where(connection => connection.ServerAndPort == selected.ServerAndPort));
				picker.SelectedItem = choice;
				await WaitForWorkspacesAsync(leg, provider, 1);
				Assert.Equal((selected.ServerAndPort, selected.UserName), provider.RequestedConnection);
				Assert.Equal(selected.UserName, leg.User);
				Assert.Equal("manual-client", leg.Client);
				Assert.Equal(Path.Combine(Path.GetTempPath(), "manual-root"), leg.Root);
				Assert.True(Assert.IsType<TextBox>(view.FindControl<TextBox>("PerforceUser")).IsReadOnly);
				leg.RefreshWorkspacesCommand.Execute(null);
				await WaitForWorkspacesAsync(leg, provider, 2);
				Assert.Equal((selected.ServerAndPort, selected.UserName), provider.RequestedConnection);
			}
			finally
			{
				app.Styles.Remove(theme);
			}
		}

		[Fact]
		public async Task Switching_saved_connections_during_lookup_loads_the_latest_pair_and_preserves_manual_inputs()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider() { Gate = new TaskCompletionSource() };
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.Client = "manual-client";
			leg.Root = Path.Combine(Path.GetTempPath(), "manual-root");
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = "ssl:first:1666", UserName = "first-user" };
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = "ssl:second:1666", UserName = "second-user" };
			Assert.Equal(1, provider.Calls);
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 2);
			Assert.Equal(("ssl:second:1666", "second-user"), provider.RequestedConnection);
			Assert.Equal("Workspaces from ssl:second:1666", leg.WorkspaceSource);
			Assert.Equal("manual-client", leg.Client);
			Assert.Equal(Path.Combine(Path.GetTempPath(), "manual-root"), leg.Root);
		}

		[Fact]
		public async Task Failed_saved_connection_lookup_retains_rows_and_can_retry_the_selected_account()
		{
			P4Workspace workspace = new P4Workspace("original-workspace", "Z:/original", null, "ssl:original:1666", "original-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace);
			DeployLegViewModel leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = workspace.Port!, UserName = workspace.User! };
			await WaitForWorkspacesAsync(leg, provider, 1);
			provider.Unavailable = true;
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = "ssl:unavailable:1666", UserName = "selected-user" };
			await WaitForWorkspacesAsync(leg, provider, 2);
			Assert.Same(workspace, Assert.Single(leg.Workspaces));
			Assert.Equal("Workspaces from ssl:original:1666", leg.WorkspaceSource);
			Assert.Contains("Couldn't refresh", leg.WorkspaceRefreshMessage);
			provider.Unavailable = false;
			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspacesAsync(leg, provider, 3);
			Assert.Equal(("ssl:unavailable:1666", "selected-user"), provider.RequestedConnection);
			Assert.Null(leg.WorkspaceRefreshMessage);
			leg.SelectedWorkspace = workspace;
			Assert.Null(leg.SelectedConnection);
			Assert.Equal(workspace.Port, leg.Port);
			Assert.Equal(workspace.User, leg.User);
		}

		static async Task WaitForWorkspacesAsync(DeployLegViewModel leg, FakeP4WorkspaceProvider provider, int expectedCalls)
		{
			for (int attempt = 0; attempt < 250; attempt++)
			{
				if (provider.Calls >= expectedCalls && !leg.IsLoadingWorkspaces)
				{
					return;
				}
				await Task.Delay(20);
			}
			Assert.Fail($"Workspace load {expectedCalls} did not settle within 5 seconds.");
		}
	}
}
