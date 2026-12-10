// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Fact]
		public async Task ExternalDirectRunExpandsTheObservedTargetAndUsesTheApplicationDirectory()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			string executable = descriptor.ExternalInstallation!.ExecutablePath;
			string variable = "TOOLBOX_EXTERNAL_TEST_" + Guid.NewGuid().ToString("N");
			Environment.SetEnvironmentVariable(variable, Path.GetDirectoryName(executable));
			try
			{
				descriptor.ExternalInstallation.ExecutablePath = "%" + variable + "%\\Owner.exe";
				descriptor.RunCommand!.FileName = descriptor.ExternalInstallation.ExecutablePath;
				OwnerOperationRunner runner = new OwnerOperationRunner();
				await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
				await item.RefreshStatusAsync(CancellationToken.None);
				catalog.UpdateMainThread();
				item.Run();
				DetachedLaunch launch = Assert.IsType<DetachedLaunch>(Assert.Single(runner.Detached));
				Assert.Equal(executable, launch.Executable);
				Assert.Equal(Path.GetDirectoryName(executable), launch.WorkingDirectory?.FullName);
				Assert.Equal(executable, item.ToolOwned?.Observation.ExecutablePath);
				Assert.Null(item.Current);
				Assert.Null(Assert.Single(item.GetProfiles()).Id.DeploymentId);
				Assert.NotNull(Assert.Single(item.GetProfiles()).Id.ExternalIdentity);
			}
			finally
			{
				Environment.SetEnvironmentVariable(variable, null);
			}
		}

		[Fact]
		public async Task ExternalLaunchSurvivesVersionObservationAndSourceOutages()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			bool readFailed = false;
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner, version: _ => throw new IOException("version unavailable"),
				attributes: path => readFailed ? throw new IOException("observation unavailable") : File.GetAttributes(path));
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
			Assert.Null(item.ObservedVersion);
			readFailed = true;
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { ToolboxToolMarketplace.BuiltInSource });
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned?.Observation.Presence);
			Assert.False(item.ToolOwned?.SourceAvailable);
			Assert.True(item.RunProfile(profile.Id));
			Assert.Single(runner.Detached);
		}

		[Fact]
		public async Task ExternalSavedSelectionSurvivesSelfUpdateAndUnrelatedMetadataButRejectsChangedCommands()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			string executable = descriptor.ExternalInstallation!.ExecutablePath;
			descriptor.RunCommand = new ToolCommand { Children = new List<ToolCommand>
			{
				new ToolCommand { FileName = executable, Arguments = new List<string> { "first" } },
				new ToolCommand { FileName = executable, Arguments = new List<string> { "chosen" } },
			} };
			string version = "1.0";
			OwnerOperationRunner runner = new OwnerOperationRunner();
			ToolLaunchSettingsService settings = new ToolLaunchSettingsService(FileReference.Combine(_tempRoot, "ExternalLaunchSettings.json"));
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner, version: _ => version, launchSettings: settings);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ToolLaunchProfile chosen = item.GetProfiles()[1];
			item.SelectProfile(chosen.Id);
			version = "8.0";
			await item.RefreshStatusAsync(CancellationToken.None);
			descriptor.Revision = "different-descriptor";
			descriptor.Description = "Metadata only";
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			Assert.Equal("chosen", Assert.Single(item.SelectedProfile!.Command.Arguments!));
			Assert.True(item.RunProfile(chosen.Id));
			descriptor.RunCommand.Children[1].Arguments = new List<string> { "changed" };
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			Assert.Null(item.SelectedProfile);
			Assert.True(item.HasSavedProfileSelection);
			Assert.False(item.CanRun);
			Assert.False(item.RunProfile(chosen.Id));
			Assert.Single(runner.Detached);
		}

		[Fact]
		public async Task ExternalPopupRevalidatesDeclarationsAndApplicationContextAtClickTime()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			string applicationDirectory = Path.GetDirectoryName(descriptor.ExternalInstallation!.ExecutablePath)!;
			File.WriteAllText(Path.Combine(applicationDirectory, "owner-action.exe"), "declared action");
			ToolCommand command = new ToolCommand { FileName = "owner-action.exe", WorkingDirectory = "." };
			descriptor.PopupMenu = new ToolMenuItem { Label = "Owner action", Command = command };
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ToolLaunchContext snapshot = Assert.IsType<ToolLaunchContext>(item.GetLaunchContext());
			Assert.True(item.RunPopupCommand(snapshot, command, out _));
			DetachedLaunch launch = Assert.IsType<DetachedLaunch>(Assert.Single(runner.Detached));
			Assert.Equal(Path.Combine(applicationDirectory, "owner-action.exe"), launch.Executable);
			Assert.Equal(applicationDirectory, launch.WorkingDirectory?.FullName);
			descriptor.PopupMenu.Command!.Arguments = new List<string> { "changed-action" };
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			Assert.False(item.RunPopupCommand(snapshot, new ToolCommand { FileName = "owner-action.exe", WorkingDirectory = "." }, out _));
			File.Delete(Path.Combine(applicationDirectory, "owner-action.exe"));
			Assert.False(item.RunPopupCommand(item.GetLaunchContext()!, descriptor.PopupMenu.Command, out _));
			Assert.Single(runner.Detached);
		}

		[Fact]
		public async Task ExternalLaunchIsBlockedDuringKnownOwnerRemovalIncludingDetachedWaiting()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor(present: true);
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
			Task<bool> removal = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Remove, descriptor.Revision, confirmedRemoval: true, expectedSnapshotKey: item.ToolOwned!.SnapshotKey);
			await runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.False(item.RunProfile(profile.Id));
			item.Cancel();
			Assert.False(item.RunProfile(profile.Id));
			runner.Handle.Exit.SetResult(0);
			Assert.False(await removal);
			Assert.True(item.RunProfile(profile.Id));
			Assert.Single(runner.Detached);
		}

		[Fact]
		public async Task ExternalRemovalConfirmationCannotAuthorizeChangedMetadataWithTheSameRevision()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor(present: true);
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ToolOwnedToolInfo confirmed = item.ToolOwned!;
			descriptor.UninstallCommand!.Arguments = new List<string> { "changed" };
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Remove, confirmed.Revision, confirmedRemoval: true, expectedSnapshotKey: confirmed.SnapshotKey));
			Assert.Equal(0, runner.AwaitableStarts);
		}

		[Fact]
		public async Task ExternalWorkspaceProfilesUseExistingGenerationWithNoManagedDeployment()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			descriptor.RunCommand!.WorkspaceTool = true;
			descriptor.RunCommand.Arguments = new List<string> { "$(ProjectFile)" };
			ProjectContext context = MakeProjectContext("provider", "external-workspace", "External Project");
			SequenceProjectContextService contexts = new SequenceProjectContextService(MakeFreshSnapshot(context));
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner, contexts: contexts, profiles: new WorkspaceProfileGenerator());
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			await item.RefreshStatusAsync(CancellationToken.None);
			await catalog.RefreshProjectContextsAsync(CancellationToken.None);
			await WaitForProfilesAsync(catalog, item, 1);
			ToolLaunchProfile profile = Assert.Single(item.GetProfiles());
			Assert.Equal(context.Id, profile.Id.ProjectContextId);
			Assert.Null(profile.Id.DeploymentId);
			Assert.True(item.RunProfile(profile.Id));
			Assert.Equal(context.ProjectFile, Assert.Single(Assert.IsType<DetachedLaunch>(Assert.Single(runner.Detached)).Arguments));
			Assert.Null(item.Current);
		}

		sealed class CountingProfileGenerator : IWorkspaceProfileGenerator
		{
			readonly WorkspaceProfileGenerator _inner = new WorkspaceProfileGenerator();
			int _calls;

			public int Calls => Volatile.Read(ref _calls);

			public IReadOnlyList<WorkspaceToolProfile> GenerateProfiles(ToolCommand template, IReadOnlyList<ProjectContext> contexts)
			{
				Interlocked.Increment(ref _calls);
				return _inner.GenerateProfiles(template, contexts);
			}
		}

		static async Task PollMarketplacesAfterStartupAsync(ToolCatalog catalog)
		{
			// Replay timing depends on whether startup has finished, so mark it finished before polling.
			TaskCompletionSource<ToolCatalogRefreshSummary> initialRefresh = (TaskCompletionSource<ToolCatalogRefreshSummary>)typeof(ToolCatalog)
				.GetField("_initialRefreshCompletion", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(catalog)!;
			initialRefresh.TrySetResult(ToolCatalogRefreshSummary.Skipped);
			MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
			await (Task)pollMethod.Invoke(catalog, new object[] { CancellationToken.None })!;
			catalog.UpdateMainThread();
		}

		[Fact]
		public async Task ExternalToolPresentAfterStartupReceivesCachedProfilesOnce()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor(present: false);
			descriptor.RunCommand!.WorkspaceTool = true;
			descriptor.RunCommand.Arguments = new List<string> { "$(ProjectFile)" };
			ProjectContext context = MakeProjectContext("provider", "external-late", "External Project");
			SequenceProjectContextService contexts = new SequenceProjectContextService(MakeFreshSnapshot(context));
			CountingProfileGenerator profiles = new CountingProfileGenerator();
			MarketplaceTool tool = ExternalMarketplaceTool(descriptor);
			await using ToolCatalog catalog = CreateExternalCatalog(runner: new OwnerOperationRunner(), marketplaces: new[] { new ImmediateMarketplace(tool) }, contexts: contexts, profiles: profiles);
			ApplyAndFlush(catalog, tool);
			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			await item.RefreshStatusAsync(CancellationToken.None);
			await catalog.RefreshProjectContextsAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			Assert.Empty(item.GetProfiles());

			File.WriteAllText(descriptor.ExternalInstallation!.ExecutablePath, "installed by its owner after startup");
			await PollMarketplacesAfterStartupAsync(catalog);
			await WaitForProfilesAsync(catalog, item, 1);
			Assert.Equal(context.Id, Assert.Single(item.GetProfiles()).Id.ProjectContextId);

			int generated = profiles.Calls;
			await PollMarketplacesAfterStartupAsync(catalog);
			Assert.Equal(generated, profiles.Calls);
			Assert.Single(item.GetProfiles());
		}

		[Fact]
		public async Task ManagedWorkspaceToolDoesNotReplayCachedProfilesAfterStartup()
		{
			ProjectContext context = MakeProjectContext("provider", "managed-late", "Managed Project");
			SequenceProjectContextService contexts = new SequenceProjectContextService(MakeFreshSnapshot(context));
			CountingProfileGenerator profiles = new CountingProfileGenerator();
			MarketplaceTool tool = MakeTool(new EpicGames.Horde.Tools.ToolId("managed-late-workspace"), "Managed Workspace", current: MakeWorkspaceCurrent());
			await using ToolCatalog catalog = CreateExternalCatalog(marketplaces: new[] { new ImmediateMarketplace(tool) }, contexts: contexts, profiles: profiles);
			await catalog.RefreshProjectContextsAsync(CancellationToken.None);

			await PollMarketplacesAfterStartupAsync(catalog);

			IToolProfileCatalogItem item = Assert.IsAssignableFrom<IToolProfileCatalogItem>(Assert.Single(((IToolCatalog)catalog).Items));
			Assert.NotNull(item.Current);
			Assert.Empty(item.GetProfiles());
			Assert.Equal(0, profiles.Calls);
			Assert.Equal(1, contexts.RefreshCount);
		}
	}
}
