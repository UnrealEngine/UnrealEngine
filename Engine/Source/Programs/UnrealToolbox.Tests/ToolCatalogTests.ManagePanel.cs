// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		ToolCatalog CreateManageCatalog(ToolActivityStore? activity = null, CatalogStateWriter? writer = null, Action? cleanup = null, IProcessRunner? runner = null, MsiWindowsPredicate? isWindows = null)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("manage-test");
			return new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "test", "test"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, requestCleanup: cleanup ?? (() => { }), stateWriter: writer, processRunner: runner,
				peProductVersionReader: _ => "1.2.3", toolProcessIdProbe: _ => null, activity: activity, isWindows: isWindows);
		}

		[Fact]
		public async Task ManagePanelConfirmedRemovalIgnoresPinAndPreferenceChangesButRejectsAChangedInstallation()
		{
			ToolId id = new ToolId("confirmed-removal");
			ToolDeploymentId deployment = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			DirectoryReference directory = CreateManagedStagingDirectory(id, deployment);
			File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), "{}");
			WriteState(new PersistedToolState(id, deployment, ManagedToolsRoot: _toolsDir.FullName, SourceDetail: "Fixture"));
			await using ToolCatalog catalog = CreateManageCatalog();
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Fixture");
			ApplyAndFlush(catalog, MakeTool(id, "Confirmed removal", new CurrentToolDeploymentInfo(deployment, "1.0", directory, new ToolConfig()), source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			ToolRemovalSnapshot snapshot = Assert.IsType<ToolRemovalSnapshot>(item.RemovalSnapshot);
			catalog.SetPinned(id, true);
			await catalog.SetAutoUpdateOverrideAsync(id, false);
			catalog.UpdateMainThread();
			Assert.Equal(snapshot, item.RemovalSnapshot);
			await Assert.ThrowsAsync<InvalidOperationException>(() => item.UninstallAsync(snapshot with { Version = "another-installation" }));
			Assert.NotNull(item.Current);
			await item.UninstallAsync(snapshot);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Null(item.Current);
			Assert.False(item.AutoUpdateOverride);
		}

		[Theory]
		[InlineData(false, true)]
		[InlineData(true, false)]
		public async Task ConfirmedLocalRemovalRejectsChangedElevationAfterManifestReload(bool before, bool after)
		{
			DirectoryReference directory = DirectoryReference.Combine(_tempRoot, "local-elevation");
			DirectoryReference.CreateDirectory(directory);
			string manifest = Path.Combine(directory.FullName, "Toolbox.json");
			await File.WriteAllTextAsync(manifest, JsonSerializer.Serialize(new { requiresElevation = before }));
			await using ToolCatalog catalog = CreateManageCatalog();
			catalog.InjectLocalTools(new[] { directory });
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			ToolRemovalSnapshot snapshot = Assert.IsType<ToolRemovalSnapshot>(item.RemovalSnapshot);
			await File.WriteAllTextAsync(manifest, JsonSerializer.Serialize(new { requiresElevation = after }));
			catalog.InjectLocalTools(new[] { directory });
			catalog.UpdateMainThread();
			Assert.Equal(snapshot.DeploymentId, item.Current?.Id);
			Assert.Equal(snapshot.Version, item.Current?.Version);
			Assert.NotEqual(snapshot, item.RemovalSnapshot);
			await Assert.ThrowsAsync<InvalidOperationException>(() => item.UninstallAsync(snapshot));
			Assert.NotNull(item.Current);
		}

		[Fact]
		public async Task ToolActivityRecordsActualInstallUpdateAndRemovalWithTelemetryDisabled()
		{
			ToolId id = new ToolId("history-lifecycle");
			await using ToolActivityStore history = new ToolActivityStore(FileReference.Combine(_tempRoot, "ToolActivity.json"), NullLogger<ToolActivityStore>.Instance);
			await using ToolCatalog catalog = CreateManageCatalog(history);
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Fixture");
			MarketplaceToolDeployment first = MakeMarketplaceDeployment(version: "1.0", extract: target => File.WriteAllText(Path.Combine(target.FullName, "Toolbox.json"), "{}"));
			ApplyAndFlush(catalog, MakeTool(id, "History lifecycle", latest: first, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal("1.0", item.Current?.Version);
			MarketplaceToolDeployment second = MakeMarketplaceDeployment("000000000000000000000003", "2.0", target => File.WriteAllText(Path.Combine(target.FullName, "Toolbox.json"), "{}"));
			ApplyAndFlush(catalog, MakeTool(id, "History lifecycle", latest: second, source: source));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			await item.UninstallAsync(Assert.IsType<ToolRemovalSnapshot>(item.RemovalSnapshot));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			await history.FlushAsync();
			ToolActivityRecord[] records = history.GetRecords(id).OrderBy(record => record.StartedAtUtc).ToArray();
			Assert.Equal(new[] { ToolActivityKind.Install, ToolActivityKind.Update, ToolActivityKind.Remove }, records.Select(record => record.Kind));
			Assert.All(records, record => Assert.Equal(ToolActivityOutcome.Succeeded, record.Outcome));
			Assert.Equal("1.0", records[1].BeforeVersion);
			Assert.Equal("2.0", records[1].AfterVersion);
			Assert.Null(records[2].AfterVersion);
		}

		[Fact]
		public async Task ToolActivityStartsAtAdmissionWhileAnEarlierDeploymentIsStillStopping()
		{
			ToolId id = new ToolId("queued-history");
			ToolDeploymentId installed = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			DirectoryReference directory = CreateManagedStagingDirectory(id, installed);
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Fixture");
			TaskCompletionSource entered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using ManualResetEventSlim release = new ManualResetEventSlim();
			await using ToolActivityStore history = new ToolActivityStore(FileReference.Combine(_tempRoot, "ToolActivity.json"), NullLogger<ToolActivityStore>.Instance);
			await using ToolCatalog catalog = CreateManageCatalog(history);
			catalog.AutoUpdate = false;
			ApplyAndFlush(catalog, MakeTool(id, "Queued history", new CurrentToolDeploymentInfo(installed, "1.0", directory, new ToolConfig()), source: source));
			MarketplaceToolDeployment first = MakeMarketplaceDeployment("000000000000000000000002", "2.0", target =>
			{
				entered.TrySetResult();
				Assert.True(release.Wait(TimeSpan.FromSeconds(10)));
				File.WriteAllText(Path.Combine(target.FullName, "Toolbox.json"), "{}");
			});
			catalog.AutoUpdate = true;
			ApplyAndFlush(catalog, MakeTool(id, "Queued history", latest: first, source: source));
			try
			{
				await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				ToolActivityRecord original = Assert.Single(history.GetRecords(id));
				MarketplaceToolDeployment next = MakeMarketplaceDeployment("000000000000000000000003", "3.0");
				ApplyAndFlush(catalog, MakeTool(id, "Queued history", latest: next, source: source));
				ToolActivityRecord queued = Assert.Single(history.GetRecords(id), record => record.OperationId != original.OperationId);
				Assert.Equal(ToolActivityOrigin.Automatic, queued.Origin);
				Assert.Null(queued.CompletedAtUtc);
				Assert.Equal("1.0", queued.BeforeVersion);
				release.Set();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				Assert.Equal(ToolActivityOutcome.Cancelled, Assert.Single(history.GetRecords(id), record => record.OperationId == original.OperationId).Outcome);
				ToolActivityRecord completed = Assert.Single(history.GetRecords(id), record => record.OperationId == queued.OperationId);
				Assert.Equal(queued.StartedAtUtc, completed.StartedAtUtc);
				Assert.Equal(ToolActivityOutcome.Succeeded, completed.Outcome);
				Assert.Equal("3.0", completed.AfterVersion);
			}
			finally
			{
				release.Set();
			}
		}

		[Fact]
		public void ManagePanelSizeEstimateRequiresTheExactDeploymentAndRejectsPartialTotals()
		{
			ToolId id = new ToolId("size-scope");
			ToolDeploymentId deployment = new ToolDeploymentId(BinaryId.Parse("000000000000000000000001"));
			DirectoryReference directory = CreateManagedStagingDirectory(id, deployment);
			File.WriteAllBytes(Path.Combine(directory.FullName, "first.bin"), new byte[1024]);
			string child = Path.Combine(directory.FullName, "child");
			Directory.CreateDirectory(child);
			File.WriteAllBytes(Path.Combine(child, "second.bin"), new byte[2048]);
			ToolInstallationSizeScope scope = new ToolInstallationSizeScope(id, deployment, _toolsDir.FullName, directory.FullName);
			Assert.Equal(3074, ToolInstallationSizeReader.ReadSize(scope, 10, CancellationToken.None).Bytes);
			Assert.Null(ToolInstallationSizeReader.ReadSize(scope, 1, CancellationToken.None).Bytes);
			Assert.Null(ToolInstallationSizeReader.ReadSize(scope with { Directory = _toolsDir.FullName }, 10, CancellationToken.None).Bytes);
		}

		[Theory]
		[InlineData(false, 0, (int)ToolActivityOutcome.Unconfirmed)]
		[InlineData(true, 0, (int)ToolActivityOutcome.Succeeded)]
		[InlineData(true, 17, (int)ToolActivityOutcome.Failed)]
		public async Task ToolActivityKeepsOwnerExitAndObservedInstallationSeparate(bool observed, int exitCode, int expectedValue)
		{
			ToolActivityOutcome expected = (ToolActivityOutcome)expectedValue;
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolActivityStore history = new ToolActivityStore(FileReference.Combine(_tempRoot, "ToolActivity.json"), NullLogger<ToolActivityStore>.Instance);
			await using ToolCatalog catalog = CreateManageCatalog(history, runner: runner, isWindows: () => true);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Task<bool> operation = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
			await runner.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			if (observed)
			{
				File.WriteAllText(descriptor.ExternalInstallation!.ExecutablePath, "Owner installation fixture");
			}
			runner.Handle.Exit.TrySetResult(exitCode);
			Assert.Equal(expected == ToolActivityOutcome.Succeeded, await operation);
			await history.FlushAsync();
			ToolActivityRecord record = Assert.Single(history.GetRecords(item.Id));
			Assert.Equal(expected, record.Outcome);
			Assert.Equal(ToolActivityKind.OwnerInstall, record.Kind);
			Assert.Equal(ToolActivityOrigin.User, record.Origin);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ToolActivityOnlyConfirmsTheOwnerSnapshotThatWasActuallySaved()
		{
			TaskCompletionSource runningSaved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource olderEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseOlder = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource newerEntered = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseNewer = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource completionObserved = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int phase = 0;
			async Task WriteAsync(FileReference file, byte[] data, CancellationToken token)
			{
				using JsonDocument snapshot = JsonDocument.Parse(data);
				JsonElement saved = Assert.Single(snapshot.RootElement.GetProperty("items").EnumerateArray());
				ExternalToolOperationStatus status = (ExternalToolOperationStatus)saved.GetProperty("toolOwned").GetProperty("operation").GetProperty("status").GetInt32();
				if (status == ExternalToolOperationStatus.Running && Interlocked.CompareExchange(ref phase, 2, 1) == 1)
				{
					olderEntered.TrySetResult();
					await releaseOlder.Task;
				}
				else if (status == ExternalToolOperationStatus.Completed && Interlocked.CompareExchange(ref phase, 3, 2) == 2)
				{
					newerEntered.TrySetResult();
					await releaseNewer.Task;
				}
				await FileTransaction.WriteAllBytesAsync(file, data, token);
				if (status == ExternalToolOperationStatus.Running)
				{
					runningSaved.TrySetResult();
				}
			}
			ToolOwnedToolDescriptor descriptor = CreateOwnerOperationDescriptor();
			OwnerOperationRunner runner = new OwnerOperationRunner();
			await using ToolActivityStore history = new ToolActivityStore(FileReference.Combine(_tempRoot, "ToolActivity.json"), NullLogger<ToolActivityStore>.Instance);
			await using ToolCatalog catalog = CreateManageCatalog(history, WriteAsync, runner: runner, isWindows: () => true);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			void ObserveCompletion()
			{
				if (item.ToolOwned?.Operation?.Status == ExternalToolOperationStatus.Completed)
				{
					completionObserved.TrySetResult();
				}
			}
			item.OnItemChanged += ObserveCompletion;
			Task<bool> owner = item.RequestOwnerOperationAsync(ExternalToolOperationKind.Install, descriptor.Revision);
			try
			{
				await runningSaved.Task.WaitAsync(TimeSpan.FromSeconds(10));
				Volatile.Write(ref phase, 1);
				Task older = item.RefreshStatusAsync(CancellationToken.None);
				await olderEntered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				File.WriteAllText(descriptor.ExternalInstallation!.ExecutablePath, "Owner installation fixture");
				runner.Handle.Exit.TrySetResult(0);
				await completionObserved.Task.WaitAsync(TimeSpan.FromSeconds(10));
				releaseOlder.TrySetResult();
				await older.WaitAsync(TimeSpan.FromSeconds(10));
				await newerEntered.Task.WaitAsync(TimeSpan.FromSeconds(10));
				ToolActivityRecord unconfirmed = Assert.Single(history.GetRecords(item.Id));
				Assert.Equal(ToolActivityOutcome.Unconfirmed, unconfirmed.Outcome);
				Assert.Null(unconfirmed.CompletedAtUtc);
				releaseNewer.TrySetResult();
				Assert.True(await owner.WaitAsync(TimeSpan.FromSeconds(10)));
				Assert.Equal(ToolActivityOutcome.Succeeded, Assert.Single(history.GetRecords(item.Id)).Outcome);
			}
			finally
			{
				releaseOlder.TrySetResult();
				releaseNewer.TrySetResult();
				runner.Handle.Exit.TrySetResult(0);
				await owner.WaitAsync(TimeSpan.FromSeconds(10));
				item.OnItemChanged -= ObserveCompletion;
			}
		}

		[Fact]
		public async Task ManagePanelSizeReaderKeepsItsSlotUntilAStalledReadActuallyReturns()
		{
			using ManualResetEventSlim entered = new ManualResetEventSlim();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			int reads = 0;
			using ToolInstallationSizeReader reader = new ToolInstallationSizeReader(NullLogger<ToolInstallationSizeReader>.Instance, (_, _) =>
			{
				Interlocked.Increment(ref reads);
				entered.Set();
				release.Wait();
				return new ToolInstallationSize(1, "Fixture bytes");
			}, TimeSpan.FromMilliseconds(100));
			ToolInstallationSizeScope scope = new ToolInstallationSizeScope(new ToolId("size-reader"), new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")), _toolsDir.FullName, _toolsDir.FullName);
			try
			{
				Task<ToolInstallationSize> first = reader.ReadAsync(scope, CancellationToken.None);
				Assert.True(entered.Wait(TimeSpan.FromSeconds(5)));
				Assert.Null((await first).Bytes);
				Assert.Null((await reader.ReadAsync(scope with { Directory = "second" }, CancellationToken.None)).Bytes);
				Assert.Equal(1, Volatile.Read(ref reads));
				reader.Dispose();
			}
			finally
			{
				release.Set();
			}
		}
	}
}
