// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the form-section half of <see cref="DeployLeg"/> (D-LC-9): the observable Perforce-connection and
	/// tool-identity fields the flight-plan form binds to, seeded at construction from the ambient Perforce environment
	/// and the plugin's persisted setting — unset staying null rather than falling back to a fabricated default — the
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
		}

		sealed class FakeP4WorkspaceProvider : IP4WorkspaceProvider
		{
			readonly IReadOnlyList<P4Workspace> _workspaces;
			int _calls;

			public int Calls => Volatile.Read(ref _calls);

			/// <summary>When set, a query parks until the gate completes, holding one load for the refresh guard.</summary>
			public TaskCompletionSource? Gate { get; set; }

			public FakeP4WorkspaceProvider(params P4Workspace[] workspaces) => _workspaces = workspaces;

			public Task<string?> ValidateWorkspaceAsync(string? port, string? user, string client, string root, CancellationToken ct)
				=> Task.FromResult<string?>(null);


			public async Task<IReadOnlyList<P4Workspace>> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
			{
				Interlocked.Increment(ref _calls);
				if (Gate != null)
				{
					await Gate.Task.WaitAsync(ct);
				}

				return _workspaces;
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
			IP4WorkspaceProvider? workspaceProvider = null)
			=> new DeployLeg(
				workspaceProvider ?? new FakeP4WorkspaceProvider(),
				store ?? Settings(),
				environment,
				new UnusedHordeToolService(),
				new UnusedProcessRunner(),
				NullLogger<DeployLeg>.Instance);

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
		public void An_unset_environment_leaves_the_whole_connection_null()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment());

			// Unset stays null — no OS username, no p4 default port, no machine name for the client.
			Assert.Null(leg.Port);
			Assert.Null(leg.User);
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
		public void A_workspace_name_and_root_make_the_section_valid()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment());
			List<string?> changed = new List<string?>();
			leg.PropertyChanged += (sender, args) => changed.Add(args.PropertyName);

			Assert.False(leg.IsValid);

			leg.Root = Path.Combine(Path.GetTempPath(), "ws");
			Assert.False(leg.IsValid);
			leg.Client = "ws-client";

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

			// The skeleton is up for the whole query, including the short floor that outlasts the results arriving.
			Assert.True(leg.IsLoadingWorkspaces);
			Assert.True(leg.ShowWorkspaceSkeleton);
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
			leg.RefreshWorkspacesCommand.CanExecuteChanged += (sender, args) => Interlocked.Increment(ref canExecuteChanges);

			leg.RefreshWorkspacesCommand.Execute(null);
			provider.Gate.SetResult();
			await WaitForWorkspacesAsync(leg, provider, 1);

			// The button's enabled state tracks the load without the view polling for it.
			Assert.True(Volatile.Read(ref canExecuteChanges) >= 2);
		}

		[Fact]
		public void Picking_a_workspace_fills_both_the_root_and_the_client()
		{
			DeployLeg leg = Build(new FakePerforceEnvironment());
			string root = Path.Combine(Path.GetTempPath(), "ws-a");

			leg.SelectedWorkspace = new P4Workspace("ws-a", root, "//Fortnite/Main");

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
