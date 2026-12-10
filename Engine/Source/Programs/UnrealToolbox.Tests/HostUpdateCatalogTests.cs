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
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection("Sentry")]
	public sealed partial class HostUpdateCatalogTests : IDisposable
	{
		readonly DirectoryInfo _directory = Directory.CreateTempSubdirectory("toolbox-host-update-policy-");
		readonly SynchronizationContext? _previousContext = SynchronizationContext.Current;
		readonly ToolOwnedToolDescriptor _descriptor = ToolManifestAuthoring.CreateFixedAdapterDescriptor(
			"external-codex", "fixture-r1", "Fixture", "Update policy fixture", "windows", "codex", "Owner", "Official", "https://example.invalid/setup");
		readonly ToolOwnedToolDescriptor _chatGptDescriptor = ToolManifestAuthoring.CreateFixedAdapterDescriptor(
			"external-chatgpt", "fixture-r1", "ChatGPT", "ChatGPT update fixture", "windows", "chatgpt", "OpenAI", "Official", "https://example.invalid/setup");
		readonly ToolOwnedToolDescriptor _gatewayDescriptor = ToolManifestAuthoring.CreateFixedAdapterDescriptor(
			"external-gateway", "fixture-r1", "Gateway", "Gateway install fixture", "windows", "gateway", "Epic", "Official", "https://example.invalid/setup");

		public HostUpdateCatalogTests() => SynchronizationContext.SetSynchronizationContext(null);

		public void Dispose()
		{
			SynchronizationContext.SetSynchronizationContext(_previousContext);
			_directory.Delete(true);
		}

		sealed class CapturingHostTelemetry : IToolboxTelemetry
		{
			public string SessionId => "host-update-fixture";
			public List<ToolboxTelemetryEvent> Events { get; } = new List<ToolboxTelemetryEvent>();
			public void Record(ToolboxTelemetryEvent telemetryEvent) => Events.Add(telemetryEvent);
			public Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken) => Task.CompletedTask;
			public ValueTask DisposeAsync() => ValueTask.CompletedTask;
		}

		sealed class UpdateAdapter : IExternalHostInstallAdapterResolver
		{
			public int Executions { get; private set; }
			public bool AdvanceVersion { get; set; } = true;
			public string? FailureMessage { get; set; }
			public string Latest { get; set; } = "2.0.0";
			public string Installed { get; set; } = "1.0.0";
			public ExternalToolObservation? Observation { get; set; }
			public string? ExecutablePath { get; set; }
			public string? RuntimePath { get; set; }
			public IReadOnlyDictionary<string, string> RuntimeScriptPaths { get; set; } = new Dictionary<string, string>();
			public Exception? UpdateCheckError { get; set; }
			public Func<ExternalToolObservation, CancellationToken, Task<ExternalToolObservation>>? UpdateCheck { get; set; }
			public Action? OnRevalidate { get; set; }
			public TaskCompletionSource Prepared { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource? ReleasePreparation { get; set; }
			public TaskCompletionSource? ObservationStarted { get; set; }
			public TaskCompletionSource? ReleaseObservation { get; set; }
			public TaskCompletionSource? ExecutionStarted { get; set; }
			public TaskCompletionSource? ReleaseExecution { get; set; }
			public bool IsAvailable(string adapterId, string platform) => true;
			public bool SupportsUpdates(string adapterId, string platform) => true;
			public async Task<ExternalToolObservation> ObserveAsync(ToolOwnedToolDescriptor descriptor, CancellationToken cancellationToken)
			{
				TaskCompletionSource? release = ReleaseObservation;
				ObservationStarted?.TrySetResult();
				if (release != null)
				{
					await release.Task.WaitAsync(cancellationToken);
				}
				return Observation ?? new ExternalToolObservation(ExternalToolPresence.Present, ExecutablePath, Version: Installed,
					LastSuccessfulObservation: DateTimeOffset.UtcNow, LastConfirmedPresence: ExternalToolPresence.Present)
				{
					LatestVersion = Latest,
					LastSuccessfulUpdateCheck = DateTimeOffset.UtcNow,
					Installations = new[] { new ExternalHostInstallation("selected", ExecutablePath ?? "fixture", "Official", Version: Installed, RuntimePath: RuntimePath) { RuntimeScriptPaths = RuntimeScriptPaths } },
					SelectedInstallationId = "selected",
				};
			}
			public Task<ExternalHostInstallPlan> PrepareAsync(ToolOwnedToolDescriptor descriptor, string snapshotKey, CancellationToken cancellationToken)
				=> Task.FromResult(Plan(descriptor, snapshotKey, false));
			public Task<ExternalToolObservation> CheckForUpdatesAsync(ToolOwnedToolDescriptor descriptor, ExternalToolObservation observation, CancellationToken cancellationToken)
				=> UpdateCheck?.Invoke(observation, cancellationToken)
					?? (UpdateCheckError == null ? Task.FromResult(observation) : Task.FromException<ExternalToolObservation>(UpdateCheckError));
			public async Task<ExternalHostInstallPlan> PrepareUpdateAsync(ToolOwnedToolDescriptor descriptor, string snapshotKey, CancellationToken cancellationToken)
			{
				Prepared.TrySetResult();
				if (ReleasePreparation != null)
				{
					await ReleasePreparation.Task.WaitAsync(cancellationToken);
				}
				return Plan(descriptor, snapshotKey, true);
			}
			static ExternalHostInstallPlan Plan(ToolOwnedToolDescriptor descriptor, string snapshotKey, bool update)
				=> new ExternalHostInstallPlan(descriptor, snapshotKey, "Official", "Exact fixture package", "User", "Fixture", "New version", new object(), isUpdate: update);
			public Task<IAsyncDisposable?> AcquireMutationLeaseAsync(ExternalHostInstallPlan plan, CancellationToken cancellationToken)
				=> Task.FromResult<IAsyncDisposable?>(null);
			public Task RevalidateAsync(ExternalHostInstallPlan plan, CancellationToken cancellationToken)
			{
				OnRevalidate?.Invoke();
				return Task.CompletedTask;
			}
			public async Task<ExternalHostInstallExecutionResult> ExecuteAsync(ExternalHostInstallPlan plan, Func<CapturedLaunch, CancellationToken, Task<int>> runInstaller, Action mutationStarted, CancellationToken cancellationToken)
			{
				mutationStarted();
				Executions++;
				if (AdvanceVersion)
				{
					Installed = Latest;
				}
				ExecutionStarted?.TrySetResult();
				if (ReleaseExecution != null)
				{
					await ReleaseExecution.Task.WaitAsync(cancellationToken);
				}
				return new ExternalHostInstallExecutionResult(AdvanceVersion ? 0 : 17, Message: AdvanceVersion ? null : FailureMessage);
			}
			public bool IsResultObserved(ExternalHostInstallPlan plan, ExternalToolObservation observation) => observation.Version == Latest;
		}

		ToolCatalog Catalog(UpdateAdapter adapter, ToolUpdatesDeploySettings policy, IToolboxTelemetry? telemetry = null, ToolActivityStore? activity = null, CatalogStateWriter? writer = null, ToolProcessSnapshot? processSnapshot = null)
		{
			telemetry ??= new NullToolboxTelemetry("host-update-fixture");
			adapter.ExecutablePath ??= Path.Combine(_directory.FullName, "host.exe");
			foreach (string executable in new[] { adapter.ExecutablePath, adapter.RuntimePath }.OfType<string>())
			{
				Directory.CreateDirectory(Path.GetDirectoryName(executable)!);
				if (!File.Exists(executable))
				{
					File.WriteAllText(executable, "fixture");
				}
			}
			processSnapshot ??= new ToolProcessSnapshot(_ => Array.Empty<ToolProcessSnapshot.ProcessInfo>());
			return new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "test", "test"), NullToolLaunchSettingsService.Instance,
				null, null, new FileReference(Path.Combine(_directory.FullName, "Tools.json")), new DirectoryReference(Path.Combine(_directory.FullName, "Tools")),
				externalHostAdapters: adapter, toolUpdates: policy, activity: activity, stateWriter: writer, processSnapshot: processSnapshot);
		}

		async Task<IToolCatalogItem> ApplyAsync(ToolCatalog catalog, ToolOwnedToolDescriptor? descriptor = null)
		{
			catalog.AutoUpdate = false;
			ToolOwnedIntegration integration = new ToolOwnedIntegration(descriptor ?? _descriptor, ToolboxToolMarketplace.BuiltInSource);
			catalog.SetMarketplaceTools(new[] { new MarketplaceTool(integration.ToolId, integration.Name, integration.Description, null, null, integration.Source, ToolOwnedIntegration: integration) });
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.RefreshRuntimeStatuses();
			catalog.UpdateMainThread();
			return item;
		}

		static Task WaitForAutomaticAsync(ToolCatalog catalog)
			=> Task.WhenAll(Assert.IsType<List<Task>>(typeof(ToolCatalog).GetField("_automaticHostUpdates", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(catalog)).ToArray()).WaitAsync(TimeSpan.FromSeconds(10));

		[Theory]
		[InlineData("1.0.0")]
		[InlineData("2.0.0")]
		public async Task ConcurrentUpdatePreparationUsesTheFreshSharedRelease(string previousLatest)
		{
			UpdateAdapter adapter = new UpdateAdapter { Latest = previousLatest };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			adapter.ObservationStarted = started;
			adapter.ReleaseObservation = release;
			adapter.Latest = "3.0.0";
			Task<ExternalHostInstallPlan?> preparation = item.PrepareHostUpdateAsync(CancellationToken.None);
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task refresh = item.RefreshStatusAsync(CancellationToken.None);
				release.SetResult();
				Assert.IsType<ExternalHostInstallPlan>(await preparation);
				await refresh;
				catalog.UpdateMainThread();
				Assert.Equal("3.0.0", item.ToolOwned?.Observation.LatestVersion);
				Assert.Equal(0, adapter.Executions);
				Assert.True(Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).CanUpdate);
				Assert.NotNull(await item.PrepareHostUpdateAsync(CancellationToken.None));
			}
			finally
			{
				release.TrySetResult();
			}
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, true)]
		public async Task ConcurrentPreInstallRefreshesDoNotDiscardFreshEvidence(bool isUpdate, bool alreadyInstalled)
		{
			UpdateAdapter adapter = new UpdateAdapter();
			if (!alreadyInstalled)
			{
				adapter.Observation = new ExternalToolObservation(ExternalToolPresence.Absent, LastSuccessfulObservation: DateTimeOffset.UtcNow,
					LastConfirmedPresence: ExternalToolPresence.Absent);
			}
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(isUpdate
				? await item.PrepareHostUpdateAsync(CancellationToken.None) : await item.PrepareHostInstallAsync(CancellationToken.None));
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			adapter.ObservationStarted = started;
			adapter.ReleaseObservation = release;
			TaskCompletionSource mutation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource finish = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			adapter.ExecutionStarted = mutation;
			adapter.ReleaseExecution = finish;
			Task<bool> installation = item.RequestHostInstallAsync(plan);
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task refresh = item.RefreshStatusAsync(CancellationToken.None);
				release.SetResult();
				bool needsInstaller = isUpdate || !alreadyInstalled;
				if (needsInstaller)
				{
					await mutation.Task.WaitAsync(TimeSpan.FromSeconds(5));
					adapter.Observation = null;
					finish.SetResult();
				}
				Assert.True(await installation);
				await refresh;
				catalog.UpdateMainThread();
				Assert.Equal(needsInstaller ? 1 : 0, adapter.Executions);
				Assert.Equal(ExternalToolOperationStatus.Completed, item.ToolOwned?.Operation?.Status);
			}
			finally
			{
				release.TrySetResult();
				finish.TrySetResult();
			}
		}

		[Fact]
		public async Task GatewayUnknownEvidenceExceptionSurvivesAConcurrentPreInstallRefresh()
		{
			UpdateAdapter adapter = new UpdateAdapter { Observation = new ExternalToolObservation(Error: "Gateway status is unknown.") };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog, _gatewayDescriptor);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostInstallAsync(CancellationToken.None));
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			adapter.ObservationStarted = started;
			adapter.ReleaseObservation = release;
			Task<bool> installation = item.RequestHostInstallAsync(plan);
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task refresh = item.RefreshStatusAsync(CancellationToken.None);
				release.SetResult();
				Assert.False(await installation);
				await refresh;
				catalog.UpdateMainThread();
				Assert.Equal(1, adapter.Executions);
				Assert.Equal(ExternalToolOperationStatus.Unknown, item.ToolOwned?.Operation?.Status);
			}
			finally
			{
				release.TrySetResult();
			}
		}

		[Fact]
		public async Task GatewayAdoptsAUsableInstallationSharedWithAConcurrentRefresh()
		{
			UpdateAdapter adapter = new UpdateAdapter { Observation = new ExternalToolObservation(Error: "Gateway status is unknown.") };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog, _gatewayDescriptor);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostInstallAsync(CancellationToken.None));
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			adapter.ObservationStarted = started;
			adapter.ReleaseObservation = release;
			Task<bool> installation = item.RequestHostInstallAsync(plan);
			try
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				adapter.ObservationStarted = null;
				adapter.ReleaseObservation = null;
				adapter.Observation = null;
				Task refresh = item.RefreshStatusAsync(CancellationToken.None);
				Assert.False(refresh.IsCompleted);
				Assert.False(installation.IsCompleted);
				release.SetResult();
				await refresh.WaitAsync(TimeSpan.FromSeconds(5));
				catalog.UpdateMainThread();
				Assert.True(await installation.WaitAsync(TimeSpan.FromSeconds(5)));
				catalog.UpdateMainThread();
				Assert.Equal(ExternalToolPresence.Present, item.ToolOwned?.Observation.Presence);
				Assert.Equal(0, adapter.Executions);
				Assert.Equal(ExternalToolOperationStatus.Completed, item.ToolOwned?.Operation?.Status);
			}
			finally
			{
				release.TrySetResult();
			}
		}

		[Fact]
		public async Task ConcurrentPostInstallRefreshesShareFreshVerification()
		{
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			TaskCompletionSource executionStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseExecution = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource observationStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource releaseObservation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			adapter.ExecutionStarted = executionStarted;
			adapter.ReleaseExecution = releaseExecution;
			Task<bool> installation = item.RequestHostInstallAsync(plan);
			try
			{
				await executionStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await item.RefreshStatusAsync(CancellationToken.None);
				catalog.UpdateMainThread();
				Assert.Equal(adapter.Latest, item.ToolOwned?.Observation.Version);
				adapter.ObservationStarted = observationStarted;
				adapter.ReleaseObservation = releaseObservation;
				releaseExecution.SetResult();
				await observationStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
				Task refresh = item.RefreshStatusAsync(CancellationToken.None);
				releaseObservation.SetResult();
				Assert.True(await installation);
				await refresh;
				catalog.UpdateMainThread();
				Assert.Equal(1, adapter.Executions);
				ExternalToolOperation operation = Assert.IsType<ExternalToolOperation>(item.ToolOwned?.Operation);
				Assert.Equal(ExternalToolOperationStatus.Completed, operation.Status);
				Assert.Contains("freshly verified", operation.Message, StringComparison.OrdinalIgnoreCase);
			}
			finally
			{
				releaseExecution.TrySetResult();
				releaseObservation.TrySetResult();
			}
		}

		[Theory]
		[InlineData("preparation")]
		[InlineData("confirmation")]
		[InlineData("revalidation")]
		public async Task UnchangedMarketplaceRefreshDoesNotInvalidateHostUpdate(string phase)
		{
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			void RefreshMarketplace()
			{
				ToolOwnedIntegration refreshed = new ToolOwnedIntegration(_descriptor, ToolboxToolMarketplace.BuiltInSource);
				catalog.SetMarketplaceTools(new[] { new MarketplaceTool(refreshed.ToolId, refreshed.Name, refreshed.Description, null, null, refreshed.Source, ToolOwnedIntegration: refreshed) });
			}
			if (phase == "preparation")
			{
				adapter.ReleasePreparation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			}
			Task<ExternalHostInstallPlan?> preparation = item.PrepareHostUpdateAsync(CancellationToken.None);
			if (phase == "preparation")
			{
				await adapter.Prepared.Task.WaitAsync(TimeSpan.FromSeconds(5));
				RefreshMarketplace();
				adapter.ReleasePreparation!.SetResult();
			}
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await preparation);
			if (phase == "confirmation")
			{
				RefreshMarketplace();
			}
			else if (phase == "revalidation")
			{
				adapter.OnRevalidate = RefreshMarketplace;
			}

			Assert.True(await item.RequestHostInstallAsync(plan));
			Assert.Equal(1, adapter.Executions);
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Completed, item.ToolOwned!.Operation!.Status);
		}

		[Fact]
		public async Task ChangedHostDescriptorStillInvalidatesAConfirmedUpdateWithTheSameRevision()
		{
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			adapter.OnRevalidate = () =>
			{
				ToolOwnedIntegration original = new ToolOwnedIntegration(_descriptor, ToolboxToolMarketplace.BuiltInSource);
				ToolOwnedToolDescriptor changed = original.ReadDescriptor();
				changed.Description = "Changed after confirmation";
				ToolOwnedIntegration refreshed = new ToolOwnedIntegration(changed, original.Source);
				catalog.SetMarketplaceTools(new[] { new MarketplaceTool(refreshed.ToolId, refreshed.Name, refreshed.Description, null, null, refreshed.Source, ToolOwnedIntegration: refreshed) });
			};

			Assert.False(await item.RequestHostInstallAsync(plan));
			Assert.Equal(0, adapter.Executions);
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Failed, item.ToolOwned!.Operation!.Status);
		}

		[Theory]
		[InlineData(false, "original")]
		[InlineData(true, "original")]
		[InlineData(false, "other-source")]
		[InlineData(true, "changed-descriptor")]
		[InlineData(true, "conflicting-owner")]
		public async Task ExactTrustedHostOwnerCanRecoverARejectedOwnershipChange(bool restart, string nextOffer)
		{
			UpdateAdapter adapter = new UpdateAdapter();
			ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			try
			{
				IToolCatalogItem item = await ApplyAsync(catalog);
				Assert.True(Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).CanUpdate);
				ToolOwnedIntegration original = new ToolOwnedIntegration(_descriptor, ToolboxToolMarketplace.BuiltInSource);
				MarketplaceTool conflict = new MarketplaceTool(original.ToolId, original.Name, original.Description, null, null, original.Source);
				catalog.SetMarketplaceTools(new[] { conflict });
				await item.RefreshStatusAsync(CancellationToken.None);
				catalog.UpdateMainThread();
				Assert.False(Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).CanUpdate);
				if (restart)
				{
					await catalog.DisposeAsync();
					catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
				}
				ToolOwnedToolDescriptor descriptor = original.ReadDescriptor();
				if (nextOffer == "changed-descriptor")
				{
					descriptor.Revision = "fixture-r2";
				}
				ToolOwnedIntegration offered = new ToolOwnedIntegration(descriptor, nextOffer == "other-source"
					? new ToolSourceInfo(ToolSourceKind.External, "Other source") : original.Source);
				MarketplaceTool next = nextOffer == "conflicting-owner" ? conflict
					: new MarketplaceTool(offered.ToolId, offered.Name, offered.Description, null, null, offered.Source, ToolOwnedIntegration: offered);
				catalog.SetMarketplaceTools(new[] { next });
				catalog.UpdateMainThread();
				item = Assert.Single(((IToolCatalog)catalog).Items);
				await item.RefreshStatusAsync(CancellationToken.None);
				catalog.UpdateMainThread();
				Assert.Equal(nextOffer == "original", Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).CanUpdate);
				catalog.SetMarketplaceTools(new[] { next });
				catalog.UpdateMainThread();
				Assert.Equal(nextOffer == "original", Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).CanUpdate);
				if (nextOffer == "original")
				{
					Assert.NotNull(await item.PrepareHostUpdateAsync(CancellationToken.None));
				}
				else
				{
					await Assert.ThrowsAsync<ExternalHostInstallRefusedException>(() => item.PrepareHostUpdateAsync(CancellationToken.None));
				}
				Assert.Equal(0, adapter.Executions);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task RestoringTheHostOwnerDoesNotResumeAnInterruptedMutation()
		{
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			ToolOwnedIntegration original = new ToolOwnedIntegration(_descriptor, ToolboxToolMarketplace.BuiltInSource);
			MarketplaceTool trusted = new MarketplaceTool(original.ToolId, original.Name, original.Description, null, null, original.Source, ToolOwnedIntegration: original);
			MarketplaceTool conflict = trusted with { ToolOwnedIntegration = null };
			adapter.OnRevalidate = () =>
			{
				catalog.SetMarketplaceTools(new[] { conflict });
				catalog.SetMarketplaceTools(new[] { trusted });
			};

			Assert.False(await item.RequestHostInstallAsync(plan));
			Assert.Equal(0, adapter.Executions);
			catalog.UpdateMainThread();
			Assert.False(Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).CanUpdate);
			Assert.True(Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).CanLaunch);
			item = await ApplyAsync(catalog);
			Assert.True(Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).CanUpdate);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FailedRefreshRetainsTheSelectedPackageVersionDomainAlongsideNewCandidates(bool hasApplicationVersion)
		{
			ExternalHostInstallation installation = new ExternalHostInstallation("package", "fixture/ChatGPT.exe", "Windows registered package", "OpenAI.Codex", "26.1027.3384.0")
			{
				ApplicationVersion = hasApplicationVersion ? "26.1027.30824" : null,
			};
			UpdateAdapter adapter = new UpdateAdapter
			{
				Observation = new ExternalToolObservation(ExternalToolPresence.Present, installation.LauncherPath, installation.Version,
					LastSuccessfulObservation: DateTimeOffset.UtcNow, LastConfirmedPresence: ExternalToolPresence.Present)
				{
					ApplicationVersion = installation.ApplicationVersion,
					Installations = new[] { installation },
					SelectedInstallationId = installation.Id,
				},
			};
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalHostInstallation broken = new ExternalHostInstallation("broken", "fixture/missing.exe", "Windows registered package", IsUsable: false);
			adapter.Observation = new ExternalToolObservation(Error: "The installation check failed.") { Installations = new[] { broken } };
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.UpdateMainThread();
			ExternalToolObservation stale = Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).Observation;

			Assert.True(stale.IsStale);
			Assert.True(stale.UsesPackageVersion);
			Assert.Equal(installation.ApplicationVersion, stale.DisplayVersion);
			Assert.Equal(installation.Version, stale.Version);
			Assert.Equal(installation.Id, stale.SelectedInstallationId);
			Assert.Contains(installation, stale.Installations);
			Assert.Contains(broken, stale.Installations);
			Assert.False(stale.HasUpdate);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FailedReleaseCheckRetainsTheInstalledHostEvidence(bool timedOut)
		{
			UpdateAdapter adapter = new UpdateAdapter { UpdateCheckError = timedOut ? new OperationCanceledException() : new IOException("Fixture release failure") };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalToolObservation observation = Assert.IsType<ToolOwnedToolInfo>(item.ToolOwned).Observation;

			Assert.Equal(ExternalToolPresence.Present, observation.Presence);
			Assert.Equal("1.0.0", observation.Version);
			Assert.NotNull(observation.LastSuccessfulObservation);
			Assert.NotNull(observation.UpdateError);
			Assert.False(observation.IsStale);
			Assert.False(observation.HasUpdate);
		}

		[Theory]
		[InlineData(true, true, true, null, true)]
		[InlineData(true, true, false, true, true)]
		[InlineData(true, true, true, false, false)]
		[InlineData(true, true, false, null, false)]
		[InlineData(false, true, true, true, false)]
		[InlineData(true, false, true, true, false)]
		[InlineData(true, null, true, true, false)]
		public async Task AutomaticHostUpdatesRequireSourceApprovalAndTheSavedChoice(bool deploymentEnabled, bool? approved, bool global, bool? preference, bool expected)
		{
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings { AutoUpdateEnabled = deploymentEnabled };
			if (approved.HasValue)
			{
				policy.AutoUpdateAllowed[_descriptor.Id] = approved.Value;
			}
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, policy);
			IToolCatalogItem item = await ApplyAsync(catalog);
			Assert.True(item.SupportsAutoUpdateOverride);
			await catalog.SetAutoUpdateOverrideAsync(item.Id, preference);
			catalog.AutoUpdate = global;
			catalog.QueueAutomaticHostUpdates();
			await WaitForAutomaticAsync(catalog);
			catalog.UpdateMainThread();
			Assert.Equal(expected ? 1 : 0, adapter.Executions);
			Assert.Equal(preference, item.AutoUpdateOverride);
			Assert.Equal(expected ? ExternalToolOperationKind.Update : null, item.ToolOwned?.Operation?.Kind);
			Assert.Equal(expected, item.ToolOwned?.Operation?.IsAutomaticUpdate == true);
			Assert.Null(item.Current);
			Assert.Null(item.Pending);
		}

		[Fact]
		public async Task DeploymentDisableDuringPreparationPreventsMutationAndPreservesTheChoice()
		{
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings();
			policy.AutoUpdateAllowed[_descriptor.Id] = true;
			UpdateAdapter adapter = new UpdateAdapter { ReleasePreparation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously) };
			await using ToolCatalog catalog = Catalog(adapter, policy);
			IToolCatalogItem item = await ApplyAsync(catalog);
			await catalog.SetAutoUpdateOverrideAsync(item.Id, true);
			catalog.QueueAutomaticHostUpdates();
			await adapter.Prepared.Task.WaitAsync(TimeSpan.FromSeconds(10));
			policy.AutoUpdateEnabled = false;
			adapter.ReleasePreparation.TrySetResult();
			await WaitForAutomaticAsync(catalog);
			catalog.UpdateMainThread();
			Assert.Equal(0, adapter.Executions);
			Assert.True(item.AutoUpdateOverride);
			Assert.NotNull(item.AutoUpdatePolicyReason);
			policy.AutoUpdateEnabled = true;
			catalog.QueueAutomaticHostUpdates();
			await WaitForAutomaticAsync(catalog);
			Assert.Equal(1, adapter.Executions);
		}

		[Fact]
		public async Task ManualUpdateRemainsAvailableWhenDeploymentDisablesAutomaticUpdates()
		{
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings { AutoUpdateEnabled = false });
			IToolCatalogItem item = await ApplyAsync(catalog);
			Assert.True(item.ToolOwned?.CanUpdate);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			Assert.True(plan.IsUpdate);
			Assert.True(await item.RequestHostInstallAsync(plan));
			catalog.UpdateMainThread();
			Assert.Equal(1, adapter.Executions);
			Assert.Equal("2.0.0", item.ObservedVersion);
			Assert.Equal(ExternalToolOperationKind.Update, item.ToolOwned?.Operation?.Kind);
			Assert.False(item.ToolOwned?.Operation?.IsAutomaticUpdate);
		}

		[Fact]
		public async Task ChatGptUpdatePreparationCanRunWithoutClosingTheApplication()
		{
			string executable = Path.Combine(_directory.FullName, "ChatGPT.exe");
			bool running = false;
			ToolProcessSnapshot processes = new ToolProcessSnapshot(_ => running
				? new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", executable) } : Array.Empty<ToolProcessSnapshot.ProcessInfo>());
			UpdateAdapter adapter = new UpdateAdapter { ExecutablePath = executable };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings(), processSnapshot: processes);
			Assert.Equal(ToolRuntimeStatus.NotRunning, processes.Read(new[] { executable }, CancellationToken.None)[executable]);
			running = true;
			IToolCatalogItem item = await ApplyAsync(catalog, _chatGptDescriptor);

			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			Assert.True(adapter.Prepared.Task.IsCompleted);
			Assert.Equal(0, adapter.Executions);
			Assert.True(running);
			running = false;
			Assert.True(await item.RequestHostInstallAsync(plan));
			Assert.Equal(1, adapter.Executions);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ChatGptStartingAfterConfirmationIsRecheckedBeforeMutation(bool startsDuringRevalidation)
		{
			string executable = Path.Combine(_directory.FullName, "ChatGPT.exe");
			bool running = false;
			ToolProcessSnapshot processes = new ToolProcessSnapshot(_ => running
				? new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", executable) } : Array.Empty<ToolProcessSnapshot.ProcessInfo>());
			UpdateAdapter adapter = new UpdateAdapter { ExecutablePath = executable };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings(), processSnapshot: processes);
			IToolCatalogItem item = await ApplyAsync(catalog, _chatGptDescriptor);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			if (startsDuringRevalidation)
			{
				adapter.OnRevalidate = () => running = true;
			}
			else
			{
				running = true;
			}

			Assert.False(await item.RequestHostInstallAsync(plan));

			catalog.UpdateMainThread();
			ExternalToolOperation operation = Assert.IsType<ExternalToolOperation>(item.ToolOwned?.Operation);
			Assert.Equal(ExternalToolOperationStatus.Failed, operation.Status);
			Assert.Contains("ChatGPT is running", operation.Message, StringComparison.Ordinal);
			Assert.Null(operation.UpdateTarget);
			Assert.Equal(0, adapter.Executions);
		}

		[Fact]
		public async Task ChatGptProcessAccessFailureHasSeparateGuidanceAndDoesNotStartAnInstaller()
		{
			UpdateAdapter adapter = new UpdateAdapter { ExecutablePath = Path.Combine(_directory.FullName, "ChatGPT.exe") };
			ToolProcessSnapshot processes = new ToolProcessSnapshot(_ => new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", null) });
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings(), processSnapshot: processes);
			IToolCatalogItem item = await ApplyAsync(catalog, _chatGptDescriptor);

			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			Assert.True(adapter.Prepared.Task.IsCompleted);
			Assert.False(await item.RequestHostInstallAsync(plan));
			catalog.UpdateMainThread();
			Assert.Contains("could not verify", item.ToolOwned!.Operation!.Message, StringComparison.Ordinal);
			Assert.DoesNotContain("is running", item.ToolOwned.Operation.Message, StringComparison.Ordinal);
			Assert.Equal(0, adapter.Executions);
		}

		[Theory]
		[InlineData("ChatGPT.exe")]
		[InlineData("codex.exe")]
		public async Task ChatGptUpdateIgnoresAnUnrelatedInstallationOrCliProcess(string otherExecutable)
		{
			UpdateAdapter adapter = new UpdateAdapter { ExecutablePath = Path.Combine(_directory.FullName, "selected", "ChatGPT.exe") };
			string unrelated = Path.Combine(_directory.FullName, "other-installation", otherExecutable);
			Directory.CreateDirectory(Path.GetDirectoryName(adapter.ExecutablePath)!);
			Directory.CreateDirectory(Path.GetDirectoryName(unrelated)!);
			File.WriteAllText(adapter.ExecutablePath, "fixture");
			File.WriteAllText(unrelated, "fixture");
			ToolProcessSnapshot processes = new ToolProcessSnapshot(_ => new[]
			{
				new ToolProcessSnapshot.ProcessInfo(Path.GetFileNameWithoutExtension(otherExecutable), unrelated),
			});
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings(), processSnapshot: processes);
			IToolCatalogItem item = await ApplyAsync(catalog, _chatGptDescriptor);

			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));

			Assert.True(await item.RequestHostInstallAsync(plan));
			Assert.Equal(1, adapter.Executions);
		}

		[Fact]
		public async Task RunningCliUpdateRequiresConfirmedApplicationExit()
		{
			string executable = Path.Combine(_directory.FullName, "codex.exe");
			File.WriteAllText(executable, "fixture");
			bool running = true;
			UpdateAdapter adapter = new UpdateAdapter { ExecutablePath = executable };
			ToolProcessSnapshot processes = new ToolProcessSnapshot(_ => running ? new[] { new ToolProcessSnapshot.ProcessInfo("codex", executable) } : Array.Empty<ToolProcessSnapshot.ProcessInfo>());
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings(), processSnapshot: processes);
			IToolCatalogItem item = await ApplyAsync(catalog);

			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));

			Assert.False(await item.RequestHostInstallAsync(plan));
			Assert.Equal(0, adapter.Executions);
			running = false;
			processes.Observe(true, CancellationToken.None);
			plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			Assert.True(await item.RequestHostInstallAsync(plan));
			Assert.Equal(1, adapter.Executions);
		}

		[Fact]
		public async Task ChatGptAutomaticUpdateCanRetryAfterAProcessRefusalWithoutSuppressingTheRelease()
		{
			string executable = Path.Combine(_directory.FullName, "ChatGPT.exe");
			bool running = false;
			ToolProcessSnapshot processes = new ToolProcessSnapshot(_ => running
				? new[] { new ToolProcessSnapshot.ProcessInfo("ChatGPT", executable) } : Array.Empty<ToolProcessSnapshot.ProcessInfo>());
			UpdateAdapter adapter = new UpdateAdapter { ExecutablePath = executable, OnRevalidate = () => running = true };
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings();
			policy.AutoUpdateAllowed[_chatGptDescriptor.Id] = true;
			await using ToolCatalog catalog = Catalog(adapter, policy, processSnapshot: processes);
			IToolCatalogItem item = await ApplyAsync(catalog, _chatGptDescriptor);
			await catalog.SetAutoUpdateOverrideAsync(item.Id, true);
			catalog.QueueAutomaticHostUpdates();
			await WaitForAutomaticAsync(catalog);
			catalog.UpdateMainThread();
			Assert.Equal(0, adapter.Executions);
			Assert.Equal(ExternalToolOperationStatus.Deferred, item.ToolOwned?.Operation?.Status);
			Assert.Null(item.ToolOwned?.Operation?.UpdateTarget);
			running = false;
			adapter.OnRevalidate = null;

			catalog.QueueAutomaticHostUpdates();
			await WaitForAutomaticAsync(catalog);

			Assert.Equal(1, adapter.Executions);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task HostUpdatesRecordTheCorrectLocalHistoryWithoutAnInstallOutcomeEvent(bool automatic)
		{
			CapturingHostTelemetry telemetry = new CapturingHostTelemetry();
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings();
			policy.AutoUpdateAllowed[_descriptor.Id] = true;
			await using ToolActivityStore history = new ToolActivityStore(new FileReference(Path.Combine(_directory.FullName, "Activity.json")), NullLogger<ToolActivityStore>.Instance);
			UpdateAdapter adapter = new UpdateAdapter();
			await using ToolCatalog catalog = Catalog(adapter, policy, telemetry, history);
			IToolCatalogItem item = await ApplyAsync(catalog);
			if (automatic)
			{
				await catalog.SetAutoUpdateOverrideAsync(item.Id, true);
				catalog.QueueAutomaticHostUpdates();
				await WaitForAutomaticAsync(catalog);
			}
			else
			{
				ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
				Assert.True(await item.RequestHostInstallAsync(plan));
			}
			ToolActivityRecord record = Assert.Single(history.GetRecords(item.Id));
			Assert.Equal(ToolActivityKind.Update, record.Kind);
			Assert.Equal(automatic ? ToolActivityOrigin.Automatic : ToolActivityOrigin.User, record.Origin);
			Assert.Equal(ToolActivityOutcome.Succeeded, record.Outcome);
			Assert.Equal("1.0.0", record.BeforeVersion);
			Assert.Equal("2.0.0", record.AfterVersion);
			Assert.DoesNotContain(telemetry.Events, entry => entry.EventName == ToolboxTelemetryEventNames.AiToolActionCompleted);
		}

		[Theory]
		[InlineData(null, "The official installer exited with code 17. Installation evidence is shown separately.")]
		[InlineData("winget exited with code 0x00000011: Installer failed.", "winget exited with code 0x00000011: Installer failed.")]
		public async Task FailedUpdateShowsTheAdapterErrorBecauseAHiddenInstallerHasNoWindow(string? adapterMessage, string expected)
		{
			UpdateAdapter adapter = new UpdateAdapter { AdvanceVersion = false, FailureMessage = adapterMessage };
			await using ToolCatalog catalog = Catalog(adapter, new ToolUpdatesDeploySettings());
			IToolCatalogItem item = await ApplyAsync(catalog);
			ExternalHostInstallPlan plan = Assert.IsType<ExternalHostInstallPlan>(await item.PrepareHostUpdateAsync(CancellationToken.None));
			Assert.False(await item.RequestHostInstallAsync(plan));
			catalog.UpdateMainThread();
			Assert.Equal(ExternalToolOperationStatus.Failed, item.ToolOwned?.Operation?.Status);
			Assert.Equal(expected, item.ToolOwned?.Operation?.Message);
		}

		[Fact]
		public async Task FailedAutomaticUpdateIsNotRetriedUntilTheOfferedReleaseChanges()
		{
			UpdateAdapter adapter = new UpdateAdapter { AdvanceVersion = false };
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings();
			policy.AutoUpdateAllowed[_descriptor.Id] = true;
			await using ToolCatalog catalog = Catalog(adapter, policy);
			IToolCatalogItem item = await ApplyAsync(catalog);
			await catalog.SetAutoUpdateOverrideAsync(item.Id, true);
			catalog.QueueAutomaticHostUpdates();
			await WaitForAutomaticAsync(catalog);
			catalog.QueueAutomaticHostUpdates();
			await WaitForAutomaticAsync(catalog);
			Assert.Equal(1, adapter.Executions);
			adapter.Latest = "3.0.0";
			adapter.AdvanceVersion = true;
			await item.RefreshStatusAsync(CancellationToken.None);
			catalog.QueueAutomaticHostUpdates();
			await WaitForAutomaticAsync(catalog);
			Assert.Equal(2, adapter.Executions);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ShutdownDrainsPreparationAndNeverStartsAQueuedUpdate(bool approved)
		{
			UpdateAdapter adapter = new UpdateAdapter { ReleasePreparation = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously) };
			ToolUpdatesDeploySettings policy = new ToolUpdatesDeploySettings();
			policy.AutoUpdateAllowed[_descriptor.Id] = approved;
			await using ToolCatalog catalog = Catalog(adapter, policy);
			IToolCatalogItem item = await ApplyAsync(catalog);
			await catalog.SetAutoUpdateOverrideAsync(item.Id, true);
			catalog.QueueAutomaticHostUpdates();
			if (approved)
			{
				await adapter.Prepared.Task.WaitAsync(TimeSpan.FromSeconds(10));
			}
			await catalog.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(0, adapter.Executions);
			catalog.QueueAutomaticHostUpdates();
			await WaitForAutomaticAsync(catalog);
			Assert.Equal(0, adapter.Executions);
		}
	}
}
