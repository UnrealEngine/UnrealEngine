// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		ToolOwnedToolDescriptor CreateExternalDescriptor(string revision = "integration-1", bool present = true)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool-owned descriptors declare a Windows executable path, and the fixture places it on disk.");
			string directory = Path.Combine(_tempRoot.FullName, "Owner Application");
			Directory.CreateDirectory(directory);
			string executable = Path.Combine(directory, "Owner.exe");
			if (present)
			{
				File.WriteAllText(executable, "external application sentinel");
			}
			ToolOwnedToolDescriptor descriptor = ToolOwnedDescriptorFixture.Create("external-observation", revision);
			descriptor.ExternalInstallation!.ExecutablePath = executable;
			descriptor.RunCommand = new ToolCommand { FileName = executable };
			descriptor.InstalledVersion = new ToolInstalledVersionConfig { WindowsProductVersionPath = executable };
			return descriptor;
		}

		static MarketplaceTool ExternalMarketplaceTool(ToolOwnedToolDescriptor descriptor, ToolSourceInfo? source = null)
		{
			ToolOwnedIntegration integration = new ToolOwnedIntegration(descriptor, source ?? ToolboxToolMarketplace.BuiltInSource);
			return new MarketplaceTool(integration.ToolId, integration.Name, integration.Description, null, null, integration.Source, ToolOwnedIntegration: integration);
		}

		ToolCatalog CreateExternalCatalog(Func<string, FileAttributes>? attributes = null, Func<string, string?>? version = null, TimeSpan? timeout = null, IProcessRunner? runner = null, IToolLaunchSettingsService? launchSettings = null, IEnumerable<IToolMarketplace>? marketplaces = null, IProjectContextService? contexts = null, IWorkspaceProfileGenerator? profiles = null, ToolRuntimeProbe? runtimeProbe = null, ToolActivityStore? activity = null, CatalogStateWriter? stateWriter = null, TimeProvider? observationTimeProvider = null)
		{
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("external-observation");
			return new ToolCatalog(marketplaces ?? Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), launchSettings ?? NullToolLaunchSettingsService.Instance,
				contexts, profiles, _configFile, _toolsDir, isWindows: () => true, processRunner: runner ?? new ExternalObservationNoProcessRunner(),
				externalFileAttributesReader: attributes, peProductVersionReader: path => version == null ? "1.2.3+build" : version(path), externalObservationTimeout: timeout, externalObservationTimeProvider: observationTimeProvider, runtimeProbe: runtimeProbe, activity: activity, stateWriter: stateWriter);
		}

		sealed class ExternalObservationNoProcessRunner : IProcessRunner
		{
			public void Start(ILaunchBlock launch) => throw new InvalidOperationException("Observation must not start a process.");
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new InvalidOperationException("Observation must not start a process.");
		}

		[Fact]
		public async Task RequiredFreshObservationGetsItsFullBudgetAfterAnOlderReadDrains()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			using ManualResetEventSlim releaseOlder = new ManualResetEventSlim();
			using ManualResetEventSlim releaseFresh = new ManualResetEventSlim();
			TaskCompletionSource olderStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource freshStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ExternalObservationTimeProvider clock = new ExternalObservationTimeProvider();
			int reads = 0;
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: path =>
			{
				bool older = Interlocked.Increment(ref reads) == 1;
				(older ? olderStarted : freshStarted).TrySetResult();
				if (!(older ? releaseOlder : releaseFresh).Wait(TimeSpan.FromSeconds(30)))
				{
					throw new IOException("The fixture observation was not released.");
				}
				return File.GetAttributes(path);
			}, timeout: TimeSpan.FromSeconds(10), observationTimeProvider: clock);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Task olderRead = item.RefreshStatusAsync(CancellationToken.None);
			Task<ExternalToolObservation?>? freshRead = null;
			try
			{
				await olderStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				await clock.WaitForTimerAsync().WaitAsync(TimeSpan.FromSeconds(30));
				MethodInfo refresh = typeof(ToolCatalog).GetMethod("RefreshExternalInstallationAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				freshRead = (Task<ExternalToolObservation?>)refresh.Invoke(catalog, new object[] { item, CancellationToken.None, true })!;
				await clock.WaitForTimerAsync().WaitAsync(TimeSpan.FromSeconds(30));
				clock.Advance(TimeSpan.FromSeconds(6));
				releaseOlder.Set();
				await freshStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				await clock.WaitForTimerAsync().WaitAsync(TimeSpan.FromSeconds(30));
				clock.Advance(TimeSpan.FromSeconds(6));
				releaseFresh.Set();
				ExternalToolObservation observation = Assert.IsType<ExternalToolObservation>(await freshRead.WaitAsync(TimeSpan.FromSeconds(30)));
				Assert.Equal(ExternalToolPresence.Present, observation.Presence);
				Assert.Equal(2, reads);
			}
			finally
			{
				releaseOlder.Set();
				releaseFresh.Set();
				await olderRead.WaitAsync(TimeSpan.FromSeconds(30));
				if (freshRead != null)
				{
					await freshRead.WaitAsync(TimeSpan.FromSeconds(30));
				}
			}
		}

		sealed class ExternalObservationTimeProvider : TimeProvider
		{
			readonly List<ObservationTimer> _timers = new List<ObservationTimer>();
			readonly Channel<bool> _scheduled = Channel.CreateUnbounded<bool>();
			TimeSpan _elapsed;

			public override long TimestampFrequency => TimeSpan.TicksPerSecond;

			public override long GetTimestamp()
			{
				lock (_timers)
				{
					return _elapsed.Ticks;
				}
			}

			public Task WaitForTimerAsync() => _scheduled.Reader.ReadAsync().AsTask();

			public void Advance(TimeSpan elapsed)
			{
				ObservationTimer[] expired;
				lock (_timers)
				{
					_elapsed += elapsed;
					expired = _timers.Where(timer => timer.DueTime <= _elapsed).ToArray();
				}
				foreach (ObservationTimer timer in expired)
				{
					timer.Fire();
				}
			}

			public override ITimer CreateTimer(TimerCallback callback, object? state, TimeSpan dueTime, TimeSpan period)
			{
				ObservationTimer timer = new ObservationTimer(this, callback, state);
				timer.Change(dueTime, period);
				_scheduled.Writer.TryWrite(true);
				return timer;
			}

			sealed class ObservationTimer : ITimer
			{
				readonly ExternalObservationTimeProvider _owner;
				readonly TimerCallback _callback;
				readonly object? _state;
				bool _disposed;

				public TimeSpan DueTime { get; private set; }

				public ObservationTimer(ExternalObservationTimeProvider owner, TimerCallback callback, object? state)
				{
					_owner = owner;
					_callback = callback;
					_state = state;
				}

				public bool Change(TimeSpan dueTime, TimeSpan period)
				{
					// shortcut: supports one-shot waits, extend if observation tests require periodic timers.
					Assert.Equal(Timeout.InfiniteTimeSpan, period);
					lock (_owner._timers)
					{
						if (_disposed)
						{
							return false;
						}
						_owner._timers.Remove(this);
						if (dueTime != Timeout.InfiniteTimeSpan)
						{
							DueTime = _owner._elapsed + dueTime;
							_owner._timers.Add(this);
						}
						return true;
					}
				}

				public void Fire()
				{
					lock (_owner._timers)
					{
						if (!_owner._timers.Remove(this))
						{
							return;
						}
						_disposed = true;
					}
					_callback(_state);
				}

				public void Dispose()
				{
					lock (_owner._timers)
					{
						_disposed = true;
						_owner._timers.Remove(this);
					}
				}

				public ValueTask DisposeAsync()
				{
					Dispose();
					return ValueTask.CompletedTask;
				}
			}
		}

		[Fact]
		public async Task ToolOwnedInfoCarriesTheDescriptorDistributionName()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			descriptor.ExternalInstallation!.SourceName = "Acme Store";
			await using ToolCatalog catalog = CreateExternalCatalog();
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			// The card labels the source from this value, not from the catalog source identity that listed the tool.
			Assert.Equal("Acme Store", item.ToolOwned?.SourceName);
			Assert.NotEqual("Acme Store", item.Source?.Detail);
		}

		[Theory]
		[InlineData("0.1.0")]
		[InlineData("999.0.0")]
		[InlineData("2.0.0-preview.1")]
		public async Task ExternalObservationDoesNotAdoptOrReplaceApplicationForAnyVersion(string version)
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor("opaque-revision");
			await using ToolCatalog catalog = CreateExternalCatalog(version: _ => version);
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);

			ToolOwnedToolInfo owned = Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned);
			Assert.Equal(ExternalToolPresence.Present, owned.Observation.Presence);
			Assert.Equal(version, item.ObservedVersion);
			Assert.Equal("opaque-revision", owned.Revision);
			Assert.Equal(descriptor.ExternalInstallation!.ExecutablePath, owned.Observation.ExecutablePath);
			Assert.True(item.IsNoticeEligible);
			Assert.Null(item.Current);
			Assert.Null(item.Latest);
			Assert.Null(item.Pending);
			Assert.Null(item.ManagedToolsRoot);
			Assert.False(item.SupportsManagedRootSelection);
			Assert.False(item.TryGetOperationDeployment(out _));
			Assert.Null(GetDeploymentTaskOrNull(catalog, item.Id));
		}

		[Theory]
		[InlineData("missing-version")]
		[InlineData("version-error")]
		[InlineData("malformed-version")]
		public async Task ExternalVersionFailurePreservesPresentInstallation(string mode)
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			await using ToolCatalog catalog = CreateExternalCatalog(version: _ => mode switch
			{
				"missing-version" => null,
				"version-error" => throw new IOException("version unavailable"),
				_ => "+metadata-without-version",
			});
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.Equal(ExternalToolPresence.Present, item.ToolOwned?.Observation.Presence);
			Assert.Null(item.ObservedVersion);
			Assert.True(item.IsNoticeEligible);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ExternalUnknownPreservesEvidenceAndNoticeEligibilityUntilConfirmedAbsence()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			bool inaccessible = false;
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: path => inaccessible ? throw new UnauthorizedAccessException("fixture") : File.GetAttributes(path));
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			DateTimeOffset? observedAt = item.ToolOwned?.Observation.LastSuccessfulObservation;
			inaccessible = true;
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned?.Observation.Presence);
			Assert.True(item.ToolOwned?.Observation.IsStale);
			Assert.Equal(observedAt, item.ToolOwned?.Observation.LastSuccessfulObservation);
			Assert.Equal("1.2.3", item.ObservedVersion);
			Assert.NotNull(item.ToolOwned?.Observation.Error);
			Assert.True(item.IsNoticeEligible);
			inaccessible = false;
			File.Delete(descriptor.ExternalInstallation!.ExecutablePath);
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.Equal(ExternalToolPresence.Absent, item.ToolOwned?.Observation.Presence);
			Assert.Null(item.ObservedVersion);
			Assert.False(item.IsNoticeEligible);
			Assert.Null(item.Current);
		}

		[Fact]
		public async Task ExternalUnknownWithoutPriorPresenceDoesNotEstablishNoticeEligibility()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: _ => throw new IOException("unavailable"));
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned?.Observation.Presence);
			Assert.False(item.IsNoticeEligible);
		}

		[Fact]
		public async Task MovedExecutableDoesNotInheritPresenceOrVersionFromThePreviousPath()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			string movedExecutable = Path.Combine(_tempRoot.FullName, "Moved Owner", "Owner.exe");
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: path => path == movedExecutable ? throw new UnauthorizedAccessException("fixture") : File.GetAttributes(path));
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.True(item.IsNoticeEligible);

			ToolOwnedToolDescriptor moved = CreateExternalDescriptor("integration-2");
			moved.ExternalInstallation!.ExecutablePath = movedExecutable;
			ApplyAndFlush(catalog, ExternalMarketplaceTool(moved));
			await item.RefreshStatusAsync(CancellationToken.None);

			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned?.Observation.Presence);
			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned?.Observation.LastConfirmedPresence);
			Assert.Null(item.ObservedVersion);
			Assert.False(item.IsNoticeEligible);
		}

		[Fact]
		public async Task ExternalDescriptorAndEvidenceSurviveRestartSourceRemovalAndMetadataRefresh()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			byte[] original = File.ReadAllBytes(descriptor.ExternalInstallation!.ExecutablePath);
			await using (ToolCatalog catalog = CreateExternalCatalog())
			{
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				await Assert.Single(((IToolCatalog)catalog).Items).RefreshStatusAsync(CancellationToken.None);
			}
			using (JsonDocument state = JsonDocument.Parse(File.ReadAllBytes(_configFile.FullName)))
			{
				JsonElement saved = Assert.Single(state.RootElement.GetProperty("items").EnumerateArray());
				Assert.Equal(JsonValueKind.Null, saved.GetProperty("current").ValueKind);
				Assert.Equal(JsonValueKind.Null, saved.GetProperty("latestMarketplace").ValueKind);
				Assert.False(saved.TryGetProperty("managedToolsRoot", out _));
				Assert.Equal(descriptor.Revision, saved.GetProperty("toolOwned").GetProperty("descriptor").GetProperty("revision").GetString());
				// Representative pre-feature reader. Unknown fields do not create actionable managed records.
				LegacyExternalObservationReader legacy = saved.Deserialize<LegacyExternalObservationReader>(new JsonSerializerOptions { PropertyNameCaseInsensitive = true })!;
				Assert.Null(legacy.Current);
				Assert.Null(legacy.LatestMarketplace);
			}
			await using ToolCatalog restarted = CreateExternalCatalog(version: _ => "7.6.5");
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned?.Observation.Presence);
			Assert.True(item.ToolOwned?.Observation.IsStale);
			Assert.True(item.IsNoticeEligible);
			Assert.False(item.ToolOwned?.SourceAvailable);
			restarted.SetMarketplaceTools(Array.Empty<MarketplaceTool>(), new HashSet<ToolSourceInfo> { ToolboxToolMarketplace.BuiltInSource });
			restarted.UpdateMainThread();
			Assert.Same(item, Assert.Single(((IToolCatalog)restarted).Items));
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.Equal("7.6.5", item.ObservedVersion);
			descriptor.Revision = "new-metadata";
			ApplyAndFlush(restarted, ExternalMarketplaceTool(descriptor));
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.Equal("new-metadata", item.ToolOwned?.Revision);
			Assert.Null(item.Current);
			Assert.Null(item.Latest);
			Assert.Null(GetDeploymentTaskOrNull(restarted, item.Id));
			Assert.True(restarted.CleanupOnce());
			Assert.Equal(original, File.ReadAllBytes(descriptor.ExternalInstallation.ExecutablePath));
		}

		sealed class LegacyExternalObservationReader
		{
			public ToolDeploymentInfo? Current { get; set; }
			public ToolDeploymentInfo? LatestMarketplace { get; set; }
		}

		[Fact]
		public async Task ExternalObservationRunsInProductionRefreshIncludingAbsentSourceAfterRestart()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			DeploySettings settings = new DeploySettings { ToolOwnedTools = ToolOwnedDescriptorFixture.Section(descriptor) };
			ToolboxToolMarketplace marketplace = new ToolboxToolMarketplace(settings, NullLogger<ToolboxToolMarketplace>.Instance);
			await using (ToolCatalog catalog = CreateExternalCatalog(marketplaces: new[] { marketplace }))
			{
				catalog.Start();
				await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(10));
				Assert.Equal(ExternalToolPresence.Present, Assert.Single(((IToolCatalog)catalog).Items).ToolOwned?.Observation.Presence);
				await catalog.StopAsync(CancellationToken.None);
			}
			File.Delete(descriptor.ExternalInstallation!.ExecutablePath);
			await using ToolCatalog restarted = CreateExternalCatalog();
			restarted.Start();
			await restarted.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(10));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.Equal(ExternalToolPresence.Absent, item.ToolOwned?.Observation.Presence);
			Assert.False(item.ToolOwned?.SourceAvailable);
			Assert.Null(item.Current);
			Assert.Null(item.Pending);
		}

		[Fact]
		public async Task ExternalCleanupNeverTraversesOwnerDirectoryEvenInsideDefaultRoot()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			string application = Path.Combine(_toolsDir.FullName, descriptor.Id, ".000000000000000000000001.staging-" + Guid.NewGuid().ToString("N"));
			string executable = Path.Combine(application, "Owner.exe");
			descriptor.ExternalInstallation!.ExecutablePath = executable;
			descriptor.RunCommand!.FileName = executable;
			descriptor.InstalledVersion!.WindowsProductVersionPath = executable;
			await using (ToolCatalog catalog = CreateExternalCatalog())
			{
				Directory.CreateDirectory(application);
				File.WriteAllText(executable, "owner sentinel");
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				await Assert.Single(((IToolCatalog)catalog).Items).RefreshStatusAsync(CancellationToken.None);
				Assert.True(catalog.CleanupOnce());
			}
			await using ToolCatalog restarted = CreateExternalCatalog();
			Assert.True(restarted.CleanupOnce());
			Assert.Equal("owner sentinel", File.ReadAllText(executable));
		}

		[Fact]
		public async Task ExternalObservationIsBoundedAndDoesNotHoldCatalogLockOrApplyObsoleteResults()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			using ManualResetEventSlim entered = new ManualResetEventSlim();
			using ManualResetEventSlim release = new ManualResetEventSlim();
			await using ToolCatalog catalog = CreateExternalCatalog(attributes: path =>
			{
				entered.Set();
				Assert.True(release.Wait(TimeSpan.FromSeconds(10)));
				return File.GetAttributes(path);
			}, timeout: TimeSpan.FromMilliseconds(100));
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Task refresh = item.RefreshStatusAsync(CancellationToken.None);
			Assert.True(entered.Wait(TimeSpan.FromSeconds(5)));
			((IToolCatalog)catalog).SetPinned(item.Id, true);
			await refresh.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned?.Observation.Presence);
			descriptor.Revision = "after-blocked-read";
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			release.Set();
			await item.RefreshStatusAsync(CancellationToken.None);
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.Equal("after-blocked-read", item.ToolOwned?.Revision);
			Assert.Equal(ExternalToolPresence.Present, item.ToolOwned?.Observation.Presence);
		}

		[Fact]
		public async Task ExternalCancellationDoesNotApplyObservationOrMutateInstallation()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			await using ToolCatalog catalog = CreateExternalCatalog();
			ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			using CancellationTokenSource cancellation = new CancellationTokenSource();
			cancellation.Cancel();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => item.RefreshStatusAsync(cancellation.Token));
			Assert.Equal(ExternalToolPresence.Unknown, item.ToolOwned?.Observation.Presence);
			Assert.True(File.Exists(descriptor.ExternalInstallation!.ExecutablePath));
		}

		[Fact]
		public async Task ExternalInvalidPersistedDescriptorCannotBecomeManagedOrTransferSource()
		{
			ToolOwnedToolDescriptor descriptor = CreateExternalDescriptor();
			await using (ToolCatalog catalog = CreateExternalCatalog())
			{
				ApplyAndFlush(catalog, ExternalMarketplaceTool(descriptor));
				await Assert.Single(((IToolCatalog)catalog).Items).RefreshStatusAsync(CancellationToken.None);
			}
			System.Text.Json.Nodes.JsonObject state = JsonNode.Parse(File.ReadAllText(_configFile.FullName))!.AsObject();
			state["items"]![0]!["toolOwned"]!["descriptor"]!["contractVersion"] = 999;
			File.WriteAllText(_configFile.FullName, state.ToJsonString());
			await using ToolCatalog restarted = CreateExternalCatalog();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.NotNull(item.LifecycleError);
			ApplyAndFlush(restarted, MakeTool(item.Id, "competing managed tool", latest: MakeMarketplaceDeployment(), source: new ToolSourceInfo(ToolSourceKind.External, "Other")));
			Assert.Null(item.Current);
			Assert.Null(item.Latest);
			Assert.False(item.IsInstallReady);
			ApplyAndFlush(restarted, ExternalMarketplaceTool(descriptor));
			await item.RefreshStatusAsync(CancellationToken.None);
			Assert.Null(item.LifecycleError);
			Assert.Equal(ExternalToolPresence.Present, item.ToolOwned?.Observation.Presence);
		}
	}
}
