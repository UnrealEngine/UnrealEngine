// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		sealed class OwnerOperationHandle : IAwaitableProcessHandle
		{
			public TaskCompletionSource<int> Exit { get; } = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool Disposed { get; private set; }
			public Task<int> WaitForExitAsync(CancellationToken ct) => Exit.Task.WaitAsync(ct);
			public ValueTask DisposeAsync()
			{
				Disposed = true;
				return ValueTask.CompletedTask;
			}
		}

		sealed class OwnerOperationRunner : IProcessRunner
		{
			public ConcurrentQueue<ILaunchBlock> Detached { get; } = new ConcurrentQueue<ILaunchBlock>();
			public TaskCompletionSource<CapturedLaunch> Started { get; } = new TaskCompletionSource<CapturedLaunch>(TaskCreationOptions.RunContinuationsAsynchronously);
			public OwnerOperationHandle Handle { get; } = new OwnerOperationHandle();
			public Exception? StartFailure { get; set; }
			public int AwaitableStarts;
			public void Start(ILaunchBlock launch) => Detached.Enqueue(launch);
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				Interlocked.Increment(ref AwaitableStarts);
				if (StartFailure != null)
				{
					throw StartFailure;
				}
				Started.TrySetResult(Assert.IsType<CapturedLaunch>(launch));
				return Handle;
			}
		}

		ToolOwnedToolDescriptor CreateOwnerOperationDescriptor(bool present = false)
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor(present: present);
			descriptor.ExternalInstallation!.SetupUrl = null;
			descriptor.InstallCommand = new ToolCommand { FileName = "owner-setup.exe", Arguments = new() { "--interactive" } };
			descriptor.UninstallCommand = new ToolCommand { FileName = "owner-remove.exe" };
			return descriptor;
		}

		[Fact]
		public async Task OwnerInstallExitZeroWithoutInstallationRemainsUnconfirmed()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			runner.Handle.Exit.SetResult(0);
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Unknown, item.ToolOwned?.Operation?.Status);
			Assert.Equal(ExternalToolPresence.Absent, item.ToolOwned?.Observation.Presence);
			CapturedLaunch launch = await runner.Started.Task;
			Assert.False(launch.CreateNoWindow);
			Assert.Null(launch.Output);
			Assert.Null(item.Current);
			Assert.Null(item.Pending);
			Assert.Null(item.ManagedToolsRoot);
		}

		[Theory]
		[InlineData(0, ExternalToolOperationStatus.Completed)]
		[InlineData(17, ExternalToolOperationStatus.Failed)]
		public async Task OwnerInstallKeepsExitOutcomeSeparateFromObservedPresence(int exitCode, ExternalToolOperationStatus status)
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Task<bool> operation = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
			await runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			File.WriteAllText(descriptor.ExternalInstallation!.ExecutablePath, "owner installed application");
			runner.Handle.Exit.SetResult(exitCode);
			Assert.Equal(exitCode == 0, await operation);
			catalog.UpdateMainThread();
			Assert.Equal(status, item.ToolOwned?.Operation?.Status);
			Assert.Equal(ExternalToolPresence.Present, item.ToolOwned?.Observation.Presence);
			Assert.Null(item.Current);
			Assert.Null(item.Latest);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task OwnerStartFailureOrDeclineDoesNotClaimInstallation(bool declined)
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner { StartFailure = declined ? new OperationCanceledException("declined") : new ProcessStartException("fixture") };
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Failed, item.ToolOwned?.Operation?.Status);
			Assert.False(item.ToolOwned?.IsProcessRunning);
			Assert.Equal(ExternalToolPresence.Absent, item.ToolOwned?.Observation.Presence);
			Assert.False(File.Exists(descriptor.ExternalInstallation!.ExecutablePath));
		}

		[Fact]
		public async Task ExistingExternalInstallationIsDiscoveredInsteadOfReinstalled()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor(present: true);
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			Assert.Equal(0, runner.AwaitableStarts);
			Assert.Empty(runner.Detached);
			Assert.Equal("external application sentinel", File.ReadAllText(descriptor.ExternalInstallation!.ExecutablePath));
		}

		[Fact]
		public async Task StoppedOwnerWaitRetainsProcessAndRejectsDuplicateEvenWithRetryConfirmation()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Task<bool> operation = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
			await runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			item.Cancel();
			catalog.UpdateMainThread();
			Guid id = item.ToolOwned!.Operation!.Id;
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision, id));
			Assert.Equal(1, runner.AwaitableStarts);
			Assert.False(runner.Handle.Disposed);
			Assert.False(runner.Handle.Exit.Task.IsCompleted);
			File.WriteAllText(descriptor.ExternalInstallation!.ExecutablePath, "owner finished later");
			runner.Handle.Exit.SetResult(0);
			Assert.True(await operation);
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Completed, item.ToolOwned?.Operation?.Status);
		}

		[Fact]
		public async Task BrowserHandoffRequiresDeliberateRetryAndObservationProvesCompletion()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor(present: false);
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.HandoffOpened, item.ToolOwned?.Operation?.Status);
			Guid previous = item.ToolOwned!.Operation!.Id;
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision, Guid.NewGuid()));
			Assert.Single(runner.Detached);
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision, previous));
			Assert.Equal(2, runner.Detached.Count);
			File.WriteAllText(descriptor.ExternalInstallation!.ExecutablePath, "installed from browser");
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Completed, item.ToolOwned?.Operation?.Status);
			Assert.Null(item.Pending);
		}

		[Fact]
		public async Task OwnerRemovalRequiresConfirmationAndNeverDeletesExternalContentItself()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor(present: true);
			OwnerOperationRunner runner = new OwnerOperationRunner();
			runner.Handle.Exit.SetResult(0);
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Uninstall();
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Remove, descriptor.Revision));
			// Confirmation without the confirmed snapshot could authorize an uninstall command the user never saw.
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Remove, descriptor.Revision, confirmedRemoval: true));
			Assert.Equal(0, runner.AwaitableStarts);
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Remove, descriptor.Revision, confirmedRemoval: true, expectedSnapshotKey: item.ToolOwned!.SnapshotKey));
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Unknown, item.ToolOwned?.Operation?.Status);
			Assert.Equal(ExternalToolPresence.Present, item.ToolOwned?.Observation.Presence);
			Assert.Equal("external application sentinel", File.ReadAllText(descriptor.ExternalInstallation!.ExecutablePath));
			File.Delete(descriptor.ExternalInstallation.ExecutablePath);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Completed, item.ToolOwned?.Operation?.Status);
			Assert.Equal(ExternalToolPresence.Absent, item.ToolOwned?.Observation.Presence);
		}

		[Fact]
		public async Task OwnerShutdownAndRestartPreserveUncertaintyWithoutReplayOrProcessTermination()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using (ToolCatalog catalog = CreateExternalCatalog(runner: runner))
			{
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Task<bool> operation = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
				await runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await catalog.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(await operation);
				Assert.True(runner.Handle.Disposed);
				Assert.False(runner.Handle.Exit.Task.IsCompleted);
			}
			await using ToolCatalog restarted = CreateExternalCatalog();
			IToolCatalogItem restored = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Equal(ExternalToolOperationStatus.Unknown, restored.ToolOwned?.Operation?.Status);
			Assert.False(restored.ToolOwned?.IsProcessRunning);
			Assert.False(await restored.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			Assert.Null(restored.Current);
			Assert.Null(restored.Latest);
			Assert.Null(restored.Pending);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task OwnerFailureDismissalPreservesHistoryAndInstallationAcrossRestart(bool installed)
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolActivityStore history = new ToolActivityStore(FileReference.Combine(_tempRoot, "OwnerActivity.json"), NullLogger<ToolActivityStore>.Instance);
			await history.Initialized;
			Guid dismissedId;
			await using (ToolCatalog catalog = CreateExternalCatalog(runner: runner, activity: history))
			{
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				Task<bool> request = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
				await runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				if (installed)
				{
					File.WriteAllText(descriptor.ExternalInstallation!.ExecutablePath, "owner installed application");
				}
				runner.Handle.Exit.SetResult(1);
				Assert.False(await request);
				catalog.UpdateMainThread();
				ToolOwnedToolInfo before = Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned);
				dismissedId = Assert.IsType<ExternalToolOperation>(before.Operation).Id;
				ToolActivityRecord failure = Assert.Single(history.GetRecords(item.Id));
				Assert.Equal(ToolActivityOutcome.Failed, failure.Outcome);
				Assert.False(await item.DismissOwnerFailureAsync(Guid.NewGuid()));
				Assert.True(await item.DismissOwnerFailureAsync(dismissedId));
				catalog.UpdateMainThread();
				Assert.Null(item.ToolOwned?.Operation);
				Assert.Equal(before.Observation, item.ToolOwned?.Observation);
				Assert.Equal(failure, Assert.Single(history.GetRecords(item.Id)));
				Assert.Equal(1, runner.AwaitableStarts);
				Assert.Null(item.Current);
				Assert.Null(item.ManagedToolsRoot);
			}
			await using ToolCatalog restarted = CreateExternalCatalog(runner: runner, activity: history);
			IToolCatalogItem restored = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Null(restored.ToolOwned?.Operation);
			Assert.Equal(installed ? ExternalToolPresence.Present : ExternalToolPresence.Absent, restored.ToolOwned?.Observation.LastConfirmedPresence);
			Assert.Equal(dismissedId, Assert.Single(history.GetRecords(restored.Id)).OperationId);
			if (installed)
			{
				File.Delete(descriptor.ExternalInstallation!.ExecutablePath);
			}
			Assert.False(await restored.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			restarted.UpdateMainThread();
			ExternalToolOperation next = Assert.IsType<ExternalToolOperation>(restored.ToolOwned?.Operation);
			Assert.NotEqual(dismissedId, next.Id);
			Assert.Equal(ExternalToolOperationStatus.Failed, next.Status);
			Assert.False(await restored.DismissOwnerFailureAsync(dismissedId));
			restarted.UpdateMainThread();
			Assert.Equal(next, restored.ToolOwned?.Operation);
		}

		[Fact]
		public async Task OwnerFailureDismissalRejectsRunningAndUncertainHandoffs()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Task<bool> request = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
			await runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			catalog.UpdateMainThread();
			Guid id = Assert.IsType<ExternalToolOperation>(item.ToolOwned?.Operation).Id;
			Assert.False(await item.DismissOwnerFailureAsync(id));
			Assert.False(runner.Handle.Exit.Task.IsCompleted);
			runner.Handle.Exit.SetResult(0);
			Assert.False(await request);
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Unknown, item.ToolOwned?.Operation?.Status);
			Assert.False(await item.DismissOwnerFailureAsync(id));
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			Assert.Equal(1, runner.AwaitableStarts);
		}

		[Fact]
		public async Task OwnerFailureDismissalKeepsTheAlertWhenSavingFails()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			runner.Handle.Exit.SetResult(1);
			bool fail = false;
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner, stateWriter: (file, data, token) =>
				fail ? Task.FromException(new IOException("Fixture write failure")) : File.WriteAllBytesAsync(file.FullName, data, token));
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			catalog.UpdateMainThread();
			ExternalToolOperation failure = Assert.IsType<ExternalToolOperation>(item.ToolOwned?.Operation);
			fail = true;
			await Assert.ThrowsAsync<IOException>(() => item.DismissOwnerFailureAsync(failure.Id));
			catalog.UpdateMainThread();
			Assert.Equal(failure, item.ToolOwned?.Operation);
			fail = false;
			Assert.True(await item.DismissOwnerFailureAsync(failure.Id));
			catalog.UpdateMainThread();
			Assert.Null(item.ToolOwned?.Operation);
		}

		[Fact]
		public async Task OwnerOperationRequiresCurrentDescriptorAndSuccessfulPresenceCheck()
		{
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolCatalog catalog = CreateExternalCatalog(runner: runner, attributes: _ => throw new UnauthorizedAccessException("fixture"));
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, "obsolete"));
			Assert.False(await item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision));
			Assert.Equal(0, runner.AwaitableStarts);
			Assert.Empty(runner.Detached);
		}
	}
}
