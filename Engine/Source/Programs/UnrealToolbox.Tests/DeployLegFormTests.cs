// Copyright Epic Games, Inc. All Rights Reserved.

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
	/// Covers the form-section half of <see cref="DeployLeg"/> (D-LC-9): the observable Perforce-connection and
	/// tool-identity fields the flight-plan form binds to, seeded at construction from the ambient Perforce environment
	/// and the plugin's persisted setting, with the username using the shared Perforce default, the
	/// lazy workspace enumeration the Workspace picker drives, and the manual refresh that re-queries on demand,
	/// unaffected by the lazy load's once-only guard and limited to one query at a time.
	/// </summary>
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
				return new P4WorkspaceList(_workspaces, ResolvedPort ?? port, ResolvedUser ?? user);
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

		static DeployLeg Build(
			IPerforceEnvironment environment,
			JsonConfig<UnrealOnboardSettings>? store = null,
			IP4WorkspaceProvider? workspaceProvider = null,
			JsonConfig<PerforceConnectionSettings>? connections = null)
			=> new DeployLeg(
				workspaceProvider ?? new FakeP4WorkspaceProvider(),
				store ?? Settings(),
				environment,
				new UnusedHordeToolService(),
				new UnusedProcessRunner(),
				NullLogger<DeployLeg>.Instance, connections);

		[Fact]
		public void The_perforce_connection_seeds_from_the_ambient_environment()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment(new Dictionary<string, string>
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
			DeployLeg leg = Build(new FakePerforceEnvironment(new Dictionary<string, string>
			{
				["P4PORT"] = "ssl:perforce:1666",
				["P4ROOT"] = "D:/from-environment",
			}));

			Assert.Null(leg.Root);
		}

		[Fact]
		public void An_unset_username_uses_the_shared_Perforce_account_default()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment());

			// The displayed account matches the default used by Perforce connections.
			Assert.Null(leg.Port);
			Assert.Equal(new PerforceSettings(new FakePerforceEnvironment()).UserName, leg.User);
			Assert.Null(leg.Client);
			Assert.Null(leg.Root);
		}

		[Fact]
		public void A_partly_set_environment_seeds_only_the_variables_it_carries()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment(new Dictionary<string, string>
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

			DeployLeg leg = Build(new FakePerforceEnvironment(), store);

			Assert.Equal("deploy-tool-linux", leg.ToolId);
			Assert.Equal("6512c0f8e1b2a3d4c5b6a7f8", leg.PinnedDeploymentId);
		}

		[Fact]
		public void An_unpinned_setting_seeds_a_null_deployment_id()
		{
			// Null pinned deployment means "latest" — never an empty string standing in for unset.
			DeployLeg leg = Build(new FakePerforceEnvironment(), Settings());

			Assert.Equal(new UnrealOnboardSettings().DeployToolId, leg.ToolId);
			Assert.Null(leg.PinnedDeploymentId);
		}

		[Fact]
		public void The_connection_fields_are_observable()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment());
			List<string?> changed = new List<string?>();
			leg.PropertyChanged += (sender, args) => changed.Add(args.PropertyName);

			leg.Port = "ssl:perforce:1666";
			leg.User = "buildmachine";
			leg.Client = "ws-client";
			leg.Root = "D:/ws";
			leg.ToolId = "deploy-tool-linux";
			leg.PinnedDeploymentId = "dep-1";

			Assert.Contains(nameof(DeployLeg.Port), changed);
			Assert.Contains(nameof(DeployLeg.User), changed);
			Assert.Contains(nameof(DeployLeg.Client), changed);
			Assert.Contains(nameof(DeployLeg.Root), changed);
			Assert.Contains(nameof(DeployLeg.ToolId), changed);
			Assert.Contains(nameof(DeployLeg.PinnedDeploymentId), changed);
		}

		[Fact]
		public void A_connection_workspace_name_and_root_make_the_section_valid()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment());
			List<string?> changed = new List<string?>();
			leg.PropertyChanged += (sender, args) => changed.Add(args.PropertyName);

			Assert.False(leg.IsValid);

			leg.Root = Path.Combine(Path.GetTempPath(), "ws");
			Assert.False(leg.IsValid);
			leg.Client = "ws-client";
			Assert.False(leg.IsValid);
			leg.Port = "ssl:fixture:1666";

			Assert.True(leg.IsValid);
			Assert.Contains(nameof(DeployLeg.IsValid), changed);
		}

		[Fact]
		public async Task This_machines_workspaces_are_enumerated_once_when_the_picker_is_first_shown()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(
				new P4Workspace("ws-a", "D:/ws-a", "//Fortnite/Main"),
				new P4Workspace("ws-b", "D:/ws-b", null));
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);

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
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);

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
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);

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
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);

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
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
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
			DeployLeg leg = Build(new FakePerforceEnvironment());
			string root = Path.Combine(Path.GetTempPath(), "ws-a");

			leg.SelectedWorkspace = new P4Workspace("ws-a", root, "//Fortnite/Main", "ssl:fixture:1666", "fixture-user");

			Assert.Equal(root, leg.Root);
			Assert.Equal("ws-a", leg.Client);
			Assert.True(leg.IsValid);
		}

		[Fact]
		public void The_deploy_leg_is_a_bindable_leg_type_keyed_deploy()
		{
			Assert.True(typeof(ObservableObject).IsAssignableFrom(typeof(DeployLeg)));
			Assert.True(typeof(ILeg).IsAssignableFrom(typeof(DeployLeg)));
			Assert.Equal("deploy", typeof(DeployLeg).GetCustomAttribute<LegTypeAttribute>()!.Type);
		}

		[Theory]
		[InlineData("FortniteMain")]
		[InlineData("UE5")]
		[InlineData("sam_PC.Fortnite-Main")]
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
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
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
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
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
			Assert.Equal(workspace.Port, context.Get<string>(DeployLeg.PortKey));
			Assert.Equal(workspace.User, context.Get<string>(DeployLeg.UserKey));
		}

		[Fact]
		public async Task An_empty_refresh_updates_the_account_without_a_workspace_selection()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider() { ResolvedPort = "ssl:chosen:1666", ResolvedUser = "new-user" };
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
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
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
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
		public async Task Suggestions_use_the_pass_machine_and_roomiest_non_system_drive_without_reusing_the_ambient_client()
		{
			FakePerforceEnvironment environment = new FakePerforceEnvironment(new Dictionary<string, string>
			{
				["P4PORT"] = "ssl:fixture:1666", ["P4USER"] = "fixture-user", ["P4CLIENT"] = "unrelated-existing-workspace"
			});
			BoardingPass pass = new BoardingPass("Release BR", "{}", "//Fortnite/Release-44.00");
			string systemDrive = Path.GetPathRoot(Environment.SystemDirectory)!;
			DiskUsageRowViewModel[] drives =
			{
				new DiskUsageRowViewModel(systemDrive, 10000, 9000, null),
				new DiskUsageRowViewModel("Y:/", 1000, 200, null),
				new DiskUsageRowViewModel("Z:/", 1000, 800, null)
			};
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider();
			DeployLeg leg = Build(environment, workspaceProvider: provider);
			leg.SuggestWorkspace(pass, drives);
			await WaitForWorkspacesAsync(leg, provider, 1);
			Assert.StartsWith("fixture-user_", leg.Client);
			Assert.Contains(Environment.MachineName, leg.Client);
			Assert.Contains("Fortnite-Release-44.00", leg.Client);
			Assert.NotEqual("unrelated-existing-workspace", leg.Client);
			Assert.StartsWith(Path.Combine("Z:/", "Workspaces", "Fortnite-Release-44.00_"), leg.Root);
			Assert.Null(WorkspaceValidation.Validate(leg.Client, leg.Root));
			Assert.True(leg.IsValid);
			Assert.False(Directory.Exists(leg.Root));
			FakeP4WorkspaceProvider otherProvider = new FakeP4WorkspaceProvider();
			DeployLeg other = Build(environment, workspaceProvider: otherProvider);
			other.SuggestWorkspace(pass, drives);
			await WaitForWorkspacesAsync(other, otherProvider, 1);
			Assert.NotEqual(leg.Client, other.Client);
			Assert.NotEqual(leg.Root, other.Root);
		}

		[Fact]
		public async Task Workspace_drive_wins_over_a_roomier_unrelated_drive_and_the_picker_reuses_the_lookup()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(new P4Workspace("existing-client", "d:/p4/Existing", "//Fixture/Main"))
			{
				Gate = new TaskCompletionSource()
			};
			DeployLeg leg = Build(new FakePerforceEnvironment(new Dictionary<string, string> { ["P4PORT"] = "ssl:fixture:1666" }), workspaceProvider: provider);
			leg.SuggestWorkspace(new BoardingPass("main", "{}", "//Fixture/Main"), new[]
			{
				new DiskUsageRowViewModel("D:/", 1000, 760, null),
				new DiskUsageRowViewModel("O:/", 1000, 783, null)
			});
			Assert.Null(leg.Root);
			Assert.False(leg.IsValid);
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 1);
			Assert.StartsWith(Path.Combine("D:/", "Workspaces"), leg.Root);
			Assert.NotEqual("existing-client", leg.Client);
			leg.WorkspaceTabIndex = 1;
			Assert.Equal(1, provider.Calls);
			Assert.Single(leg.Workspaces);
		}

		[Theory]
		[InlineData("X:/chosen-root")]
		[InlineData("")]
		public async Task Workspace_drive_lookup_never_overwrites_inputs_edited_while_waiting(string chosenRoot)
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(new P4Workspace("existing-client", "D:/p4/Existing", null))
			{
				Gate = new TaskCompletionSource()
			};
			DeployLeg leg = Build(new FakePerforceEnvironment(new Dictionary<string, string> { ["P4PORT"] = "ssl:fixture:1666" }), workspaceProvider: provider);
			leg.SuggestWorkspace(new BoardingPass("main", "{}", "//Fixture/Main"),
				new[] { new DiskUsageRowViewModel("D:/", 1000, 760, null) });
			leg.Client = "chosen-client";
			leg.Root = chosenRoot;
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 1);
			Assert.Equal(chosenRoot, leg.Root);
			Assert.Equal("chosen-client", leg.Client);
		}

		[Fact]
		public async Task Unavailable_workspace_lookup_falls_back_to_free_space_and_preserves_manual_entry()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider() { Unavailable = true };
			DeployLeg leg = Build(new FakePerforceEnvironment(new Dictionary<string, string> { ["P4PORT"] = "ssl:fixture:1666" }), workspaceProvider: provider);
			leg.SuggestWorkspace(new BoardingPass("main", "{}", "//Fixture/Main"), new[]
			{
				new DiskUsageRowViewModel("D:/", 1000, 760, null),
				new DiskUsageRowViewModel("O:/", 1000, 783, null)
			});
			await WaitForWorkspacesAsync(leg, provider, 1);
			Assert.StartsWith(Path.Combine("O:/", "Workspaces"), leg.Root);
			Assert.Contains("Couldn't refresh", leg.WorkspaceRefreshMessage);
			leg.Root = "D:/chosen-root";
			Assert.Equal("D:/chosen-root", leg.Root);
		}

		[Fact]
		public void Suggestions_preserve_edits_including_deliberately_empty_fields()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment());
			leg.Client = "chosen-client";
			leg.Root = Path.Combine(Path.GetTempPath(), "chosen-root");
			BoardingPass pass = new BoardingPass("main", "{}", "//Fixture/Main");
			DiskUsageRowViewModel[] drives = { new DiskUsageRowViewModel("Z:/", 1000, 800, null) };
			leg.SuggestWorkspace(pass, drives);
			leg.User = "another-user";
			Assert.Equal("chosen-client", leg.Client);
			Assert.Equal(Path.Combine(Path.GetTempPath(), "chosen-root"), leg.Root);
			leg.Client = "";
			leg.Root = "";
			leg.SuggestWorkspace(pass, drives);
			leg.User = "third-user";
			Assert.Equal("", leg.Client);
			Assert.Equal("", leg.Root);
			Assert.False(leg.IsValid);
		}

		[Fact]
		public void Missing_drive_information_keeps_manual_entry_available_and_uses_existing_validation()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment());
			leg.SuggestWorkspace(new BoardingPass("***", "{}", ""), Array.Empty<DiskUsageRowViewModel>());
			Assert.NotNull(leg.Client);
			Assert.Null(leg.Root);
			Assert.Equal("Enter a workspace root folder.", leg.ValidationMessage);
			leg.Root = Path.Combine(Path.GetTempPath(), "manual-root");
			leg.Port = "ssl:fixture:1666";
			Assert.True(leg.IsValid);
		}

		[Fact]
		public void New_plans_suggest_inputs_while_retries_preserve_even_missing_recorded_inputs()
		{
			BoardingPass pass = new BoardingPass("main", "{}", "//Fixture/Main");
			DeployLeg fresh = Build(new FakePerforceEnvironment());
			using FlightPlanViewModel plan = new FlightPlanViewModel(new NullUnrealOnboardCoordinator(), "main", pass,
				new[] { new ResolvedLeg(pass.Legs[0], fresh) });
			Assert.Contains("Fixture-Main", fresh.Client);
			DeployLeg restored = Build(new FakePerforceEnvironment());
			FlightPlanContext previous = new FlightPlanContext();
			previous.Set(DeployLeg.ClientKey, "recorded-client");
			using FlightPlanViewModel retry = new FlightPlanViewModel(new NullUnrealOnboardCoordinator(), "retry", pass,
				new[] { new ResolvedLeg(pass.Legs[0], restored) }, retryInputs: previous);
			Assert.Equal("recorded-client", restored.Client);
			Assert.Null(restored.Root);
			Assert.False(retry.CanLaunch);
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
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider, connections: config);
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
		public async Task Switching_saved_connections_during_lookup_loads_the_latest_pair_and_updates_only_the_suggested_name()
		{
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider() { Gate = new TaskCompletionSource() };
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
			leg.SuggestWorkspace(new BoardingPass("main", "{}", "//Fixture/Main"),
				new[] { new DiskUsageRowViewModel("Z:/", 1000, 800, null) });
			string? root = leg.Root;
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = "ssl:first:1666", UserName = "first-user" };
			leg.SelectedConnection = new PerforceConnectionEntry { ServerAndPort = "ssl:second:1666", UserName = "second-user" };
			Assert.Equal(1, provider.Calls);
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 2);
			Assert.Equal(("ssl:second:1666", "second-user"), provider.RequestedConnection);
			Assert.Equal("Workspaces from ssl:second:1666", leg.WorkspaceSource);
			Assert.StartsWith("second-user_", leg.Client);
			Assert.Equal(root, leg.Root);
		}

		[Fact]
		public async Task Failed_saved_connection_lookup_retains_rows_and_can_retry_the_selected_account()
		{
			P4Workspace workspace = new P4Workspace("original-workspace", "Z:/original", null, "ssl:original:1666", "original-user");
			FakeP4WorkspaceProvider provider = new FakeP4WorkspaceProvider(workspace);
			DeployLeg leg = Build(new FakePerforceEnvironment(), workspaceProvider: provider);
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

		static async Task WaitForWorkspacesAsync(DeployLeg leg, FakeP4WorkspaceProvider provider, int expectedCalls)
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
