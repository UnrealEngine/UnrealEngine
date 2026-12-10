// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.IO.Pipes;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public sealed class ToolUpdateHandoffTests : IDisposable
	{
		const string ToolName = "test-controlled-update";
		const string CurrentId = "000000000000000000000001";
		const string LatestId = "000000000000000000000002";
		const string ProductCode = "11111111-2222-4333-8444-555555555555";
		const string NewProductCode = "22222222-2222-4222-8222-222222222222";
		int _installerCalls;
		int _downloadCalls;
		readonly DirectoryReference _root = new DirectoryReference(Path.Combine(TestDirectories.GetTempPath(), "ToolUpdateHandoffTests", Guid.NewGuid().ToString("N")));

		public ToolUpdateHandoffTests()
		{
			DirectoryReference.CreateDirectory(_root);
		}

		public void Dispose()
		{
			DirectoryReference.Delete(_root, true);
		}

		sealed class ProcessWait : IToolUpdateProcessWait
		{
			internal readonly TaskCompletionSource Started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			internal readonly TaskCompletionSource Exited = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			internal readonly TaskCompletionSource Disposed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public async Task WaitAsync(CancellationToken cancellationToken)
			{
				Started.TrySetResult();
				await Exited.Task.WaitAsync(cancellationToken);
			}
			public void Dispose() => Disposed.TrySetResult();
		}

		sealed class FailingProcessWait : IToolUpdateProcessWait
		{
			internal readonly TaskCompletionSource Disposed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public Task WaitAsync(CancellationToken cancellationToken) => Task.FromException(new IOException("Injected process wait failure."));
			public void Dispose() => Disposed.TrySetResult();
		}

		sealed class QueueFailureLogger : ILogger<ToolCatalog>
		{
			internal int FailuresRemaining { get; set; }
			public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
			public bool IsEnabled(LogLevel logLevel) => true;
			public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			{
				if (FailuresRemaining > 0)
				{
					FailuresRemaining--;
					throw new IOException("Injected catalog logging failure.");
				}
			}
		}

		sealed class BlockingMarketplace : IToolMarketplace
		{
			public bool IsConfigured => true;
			public event Action? OnStateChanged { add { } remove { } }
			internal readonly TaskCompletionSource Started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			internal readonly TaskCompletionSource<IReadOnlyList<MarketplaceTool>> Tools = new TaskCompletionSource<IReadOnlyList<MarketplaceTool>>(TaskCreationOptions.RunContinuationsAsynchronously);
			public async Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
			{
				Started.TrySetResult();
				return await Tools.Task.WaitAsync(cancellationToken);
			}
		}

		ToolCatalog CreateCatalog(bool manualInstall = true, bool installed = true, ILogger<ToolCatalog>? logger = null,
			bool retiredOwnership = false, object? lifecycleIntent = null, bool portable = false, bool executableRunning = false,
			IToolMarketplace? marketplace = null)
		{
			DirectoryReference currentDir = ManagedToolStorage.GetDeploymentDirectory(Path.Combine(_root.FullName, "Tools"),
				new ToolId(ToolName), new ToolDeploymentId(BinaryId.Parse(CurrentId)));
			DirectoryReference.CreateDirectory(currentDir);
			FileReference.WriteAllText(FileReference.Combine(currentDir, "Toolbox.json"), portable
				? """{"launchers":{"app":{"command":{"fileName":"app.exe"}}}}""" : "{}");
			FileReference configFile = FileReference.Combine(_root, "Tools.json");
			FileReference.WriteAllText(configFile, JsonSerializer.Serialize(new
			{
				autoUpdate = false,
				items = new[]
				{
					new
					{
						id = ToolName, name = ToolName, description = "test",
						current = installed ? new { id = CurrentId, version = "1.0.0" } : null,
						currentMsiProductCode = portable ? null : ProductCode,
						currentMsiIsManifest = !portable,
						currentMsiManualInstall = manualInstall,
						currentMsiRequiresElevation = false,
						currentMsiRequiresToolbox = retiredOwnership,
						msiLifecycleIntent = lifecycleIntent,
						sourceKind = ToolSourceKind.Horde,
						sourceDetail = "Test",
					}
				},
			}));
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("test");
			SynchronizationContext? previousContext = SynchronizationContext.Current;
			try
			{
				// Only the catalog needs a null context so its snapshots update inline.
				SynchronizationContext.SetSynchronizationContext(null);
				return new ToolCatalog(marketplace == null ? Array.Empty<IToolMarketplace>() : new[] { marketplace }, logger ?? NullLogger<ToolCatalog>.Instance, telemetry,
					new ToolboxTelemetryEventBuilder("test", "test", "test"), NullToolLaunchSettingsService.Instance,
					null, null, configFile, DirectoryReference.Combine(_root, "Tools"),
					msiProductRegistrationQuery: code => code == ProductCode,
					isWindows: () => true,
					msiCommandRunner: (_, _, _) =>
					{
						Interlocked.Increment(ref _installerCalls);
						return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
					},
					msiPackageIdentityReader: (FileReference _, out MsiPackageIdentityInfo? identity) =>
					{
						identity = new MsiPackageIdentityInfo(NewProductCode, null, "2.0.0");
						return true;
					},
					msiProductResolver: (code, _, _, _) => new MsiProductResolution(MsiProductResolutionStatus.Installed,
						new MsiProductInstance(code, MsiInstallContext.UserUnmanaged, "test-user")),
					msiExecutablePath: () => @"C:\Windows\System32\msiexec.exe",
					toolProcessIdProbe: _ => executableRunning ? 1234 : null,
					prepareLaunchRegistration: (_, _) => { },
					completeLaunchRegistration: (_, _) => { },
					removeLaunchRegistration: _ => { });
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousContext);
			}
		}

		MarketplaceTool MakeTool(Func<DirectoryInfo, CancellationToken, Task>? extract = null, bool cached = false, string deploymentId = LatestId)
			=> new MarketplaceTool(new ToolId(ToolName), ToolName, "test", null,
				new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse(deploymentId)), "2.0.0")
				{
					IsCached = cached,
					ExtractAsync = (directory, cancellationToken) =>
					{
						Interlocked.Increment(ref _downloadCalls);
						return extract?.Invoke(directory, cancellationToken) ?? throw new InvalidOperationException("No download was authorized.");
					},
					ExtractWithMsiHashesAsync = async (directory, cancellationToken) =>
					{
						Interlocked.Increment(ref _downloadCalls);
						await (extract?.Invoke(directory, cancellationToken) ?? throw new InvalidOperationException("No download was authorized."));
						return await MsiPackageHashes.ComputeAsync(directory, cancellationToken);
					},
				}, new ToolSourceInfo(ToolSourceKind.Horde, "Test"));

		static ToolUpdateRequest UpdateRequest() => new ToolUpdateRequest("update", ToolName, LatestId, new[] { 1234 });

		static async Task AssertHandoffCanBeRetriedAsync(ToolCatalog catalog)
		{
			// Disposal precedes the worker task's final unwind. Observe readiness rather than private task fields.
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			ToolUpdateResponse status;
			while ((status = catalog.HandleToolUpdate(new ToolUpdateRequest("status", ToolName))).State == "busy")
			{
				await Task.Delay(10, timeout.Token);
			}
			Assert.True(status.UpdateAvailable, status.ToString());
			ProcessWait retry = new ProcessWait();
			Assert.True(catalog.HandleToolUpdate(UpdateRequest(), _ => retry).Ok);
			await retry.Started.Task.WaitAsync(timeout.Token);
			catalog.UpdateMainThread();
			Assert.Single(((IToolCatalog)catalog).Items).Cancel();
			await retry.Disposed.Task.WaitAsync(timeout.Token);
		}

		[Fact]
		public async Task CatalogConstructionRestoresTheCallingSynchronizationContext()
		{
			SynchronizationContext? previousContext = SynchronizationContext.Current;
			SynchronizationContext context = new SynchronizationContext();
			ToolCatalog? catalog = null;
			try
			{
				SynchronizationContext.SetSynchronizationContext(context);
				catalog = CreateCatalog();
				Assert.Same(context, SynchronizationContext.Current);
			}
			finally
			{
				SynchronizationContext.SetSynchronizationContext(previousContext);
				if (catalog != null)
				{
					await catalog.DisposeAsync();
				}
			}
		}

		[Fact]
		public async Task ColdStartStatusWaitsForAnAuthoritativeCatalogRefresh()
		{
			BlockingMarketplace marketplace = new BlockingMarketplace();
			await using ToolCatalog catalog = CreateCatalog(portable: true, marketplace: marketplace);
			catalog.Start();
			await marketplace.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			ToolUpdateResponse refreshing = catalog.HandleToolUpdate(new ToolUpdateRequest("status", ToolName));
			Assert.True(refreshing.Ok);
			Assert.Equal("refreshing", refreshing.State);
			Assert.False(refreshing.UpdateAvailable);
			Assert.Equal(ToolName, refreshing.ToolId);
			marketplace.Tools.TrySetResult(new[] { MakeTool() });
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			await catalog.RequestUpdateAsync(timeout.Token);
			ToolUpdateResponse ready = catalog.HandleToolUpdate(new ToolUpdateRequest("status", ToolName));
			Assert.Equal("ready", ready.State);
			Assert.True(ready.UpdateAvailable);
			Assert.Equal(LatestId, ready.DeploymentId);
			Assert.Equal(0, _downloadCalls);
		}

		[Fact]
		public async Task StatusUsesCatalogWithoutStartingDownload()
		{
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ToolUpdateResponse response = catalog.HandleToolUpdate(new ToolUpdateRequest("status", ToolName));
			Assert.True(response.Ok);
			Assert.True(response.UpdateAvailable, response.ToString());
			Assert.False(response.CanInstall);
			Assert.Equal("1.0.0", response.InstalledVersion);
			Assert.Equal(LatestId, response.DeploymentId);
			Assert.Equal(0, _downloadCalls);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task FirstInstallEligibilityRequiresLiveCatalogButNotAnInstalledManifest(bool cached)
		{
			await using ToolCatalog catalog = CreateCatalog(installed: false);
			catalog.SetMarketplaceTools(new[] { MakeTool(cached: cached) });
			string configPath = Path.Combine(_root.FullName, "Tools.json");
			byte[] before = File.ReadAllBytes(configPath);
			ToolUpdateResponse response = catalog.HandleToolUpdate(new ToolUpdateRequest("status", ToolName));
			Assert.True(response.Ok);
			Assert.Equal(!cached, response.CanInstall);
			Assert.Equal(cached, response.InstallBlockReason != null);
			Assert.Null(response.InstalledVersion);
			Assert.False(response.UpdateAvailable);
			Assert.Equal(LatestId, response.DeploymentId);
			Assert.Equal(before, File.ReadAllBytes(configPath));
			Assert.Null(Assert.Single(((IToolCatalog)catalog).Items).Pending);
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UninstalledRecoveryStateNeverBecomesFirstInstallEligibility(bool retiredOwnership)
		{
			await using ToolCatalog catalog = CreateCatalog(installed: false, retiredOwnership: retiredOwnership,
				lifecycleIntent: retiredOwnership ? null : new { operation = MsiLifecycleOperation.Install });
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ToolUpdateResponse response = catalog.HandleToolUpdate(new ToolUpdateRequest("status", ToolName));
			Assert.True(response.Ok);
			Assert.False(response.CanInstall);
			Assert.False(String.IsNullOrWhiteSpace(response.InstallBlockReason));
			Assert.Null(response.InstalledVersion);
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);
		}

		[Fact]
		public async Task CachedReleaseIsNotOfferedForInstallation()
		{
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool(cached: true) });
			Assert.False(catalog.HandleToolUpdate(new ToolUpdateRequest("status", ToolName)).UpdateAvailable);
			Assert.False(catalog.HandleToolUpdate(UpdateRequest()).Ok);
			Assert.Equal(0, _downloadCalls);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task StaleConfirmationAndInvalidPidsDoNotCaptureProcesses(bool portable)
		{
			await using ToolCatalog catalog = CreateCatalog(portable: portable);
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			IToolUpdateProcessWait RejectCapture(int[] _) => throw new InvalidOperationException("Must validate before capturing processes.");
			Assert.False(catalog.HandleToolUpdate(UpdateRequest() with { DeploymentId = CurrentId }, RejectCapture).Ok);
			Assert.False(catalog.HandleToolUpdate(UpdateRequest() with { WaitPids = Array.Empty<int>() }, RejectCapture).Ok);
			Assert.False(catalog.HandleToolUpdate(UpdateRequest() with { WaitPids = new[] { Environment.ProcessId } }, RejectCapture).Ok);
		}

		[Fact]
		public async Task HandoffDoesNotChangeAnAutomaticUpdatePolicy()
		{
			await using ToolCatalog catalog = CreateCatalog(manualInstall: false);
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ToolUpdateResponse response = catalog.HandleToolUpdate(UpdateRequest());
			Assert.False(response.Ok);
			Assert.Equal("unsupported", response.State);
		}

		[Fact]
		public async Task DownloadWaitsForApplicationExitAndKeepsConfirmedDeployment()
		{
			await using ToolCatalog catalog = CreateCatalog();
			ProcessWait processWait = new ProcessWait();
			TaskCompletionSource downloaded = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			catalog.SetMarketplaceTools(new[] { MakeTool((_, _) =>
			{
				downloaded.TrySetResult();
				throw new IOException("Test stops before package execution.");
			}) });
			ToolUpdateResponse response = catalog.HandleToolUpdate(UpdateRequest(), _ => processWait);
			Assert.True(response.Ok);
			Assert.Equal("queued", response.State);
			await processWait.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.False(downloaded.Task.IsCompleted);
			Assert.False(catalog.HandleToolUpdate(UpdateRequest()).Ok);
			catalog.SetMarketplaceTools(new[] { MakeTool(deploymentId: "000000000000000000000003") });
			processWait.Exited.TrySetResult();
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.True(downloaded.Task.IsCompleted);
			Assert.Equal(1, _downloadCalls);
		}

		[Fact]
		public async Task SuccessfulHandoffUsesNormalMsiValidationAndRegistration()
		{
			await using ToolCatalog catalog = CreateCatalog();
			ProcessWait processWait = new ProcessWait();
			catalog.SetMarketplaceTools(new[] { MakeTool((directory, _) =>
			{
				File.WriteAllBytes(Path.Combine(directory.FullName, "app.msi"), Array.Empty<byte>());
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), JsonSerializer.Serialize(new
				{
					manualInstall = true,
					installer = new { type = "msi", path = "app.msi", productCode = NewProductCode },
					runCommand = new { fileName = "Tool.exe" },
				}));
				return Task.CompletedTask;
			}) });
			Assert.True(catalog.HandleToolUpdate(UpdateRequest(), _ => processWait).Ok);
			await processWait.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(0, _installerCalls);
			Assert.Equal(0, _downloadCalls);
			processWait.Exited.TrySetResult();
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(_installerCalls == 1, item.Pending?.Message ?? item.LifecycleError);
			Assert.Equal(LatestId, item.Current?.Id.ToString());
			Assert.Null(item.Pending);
			Assert.True(item.Current?.Config.ManualInstall);
			Assert.Equal(1, _downloadCalls);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PortableHandoffUsesNormalActivationAndRunningProcessChecks(bool executableRunning)
		{
			await using ToolCatalog catalog = CreateCatalog(portable: true, executableRunning: executableRunning);
			ProcessWait processWait = new ProcessWait();
			catalog.SetMarketplaceTools(new[] { MakeTool((directory, _) =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"),
					"""{"launchers":{"app":{"command":{"fileName":"app.exe"}}}}""");
				File.WriteAllText(Path.Combine(directory.FullName, "app.exe"), "inert application fixture");
				return Task.CompletedTask;
			}) });
			ToolUpdateResponse response = catalog.HandleToolUpdate(UpdateRequest(), _ => processWait);
			Assert.True(response.Ok, response.ToString());
			Assert.Equal("queued", response.State);
			await processWait.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal(0, _downloadCalls);
			processWait.Exited.TrySetResult();
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(0, _installerCalls);
			if (executableRunning)
			{
				Assert.Equal(CurrentId, item.Current?.Id.ToString());
				Assert.True(item.Pending?.Failed);
				Assert.Equal(0, _downloadCalls);
			}
			else
			{
				Assert.Equal(LatestId, item.Current?.Id.ToString());
				Assert.Null(item.Pending);
				Assert.Equal(1, _downloadCalls);
				Assert.Equal(LatestId, ToolLaunchResolver.Resolve(Path.Combine(_root.FullName, "Tools.json"),
					Path.Combine(_root.FullName, "Tools"), ToolName, "app").DeploymentId);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PortableHandoffWaitsForTheCommandLauncherLease(bool releaseLease)
		{
			await using ToolCatalog catalog = CreateCatalog(portable: true);
			using IDisposable launchLease = ToolLaunchLease.AcquireRead(_root.FullName, ToolName);
			ProcessWait processWait = new ProcessWait();
			catalog.SetMarketplaceTools(new[] { MakeTool((directory, _) =>
			{
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"),
					"""{"launchers":{"app":{"command":{"fileName":"app.exe"}}}}""");
				File.WriteAllText(Path.Combine(directory.FullName, "app.exe"), "inert application fixture");
				return Task.CompletedTask;
			}) });
			Assert.True(catalog.HandleToolUpdate(UpdateRequest(), _ => processWait,
				releaseLease ? TimeSpan.FromSeconds(5) : TimeSpan.FromMilliseconds(100)).Ok);
			await processWait.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			processWait.Exited.TrySetResult();
			if (releaseLease)
			{
				await Task.Delay(100);
				Assert.False(processWait.Disposed.Task.IsCompleted);
				Assert.Equal(0, _downloadCalls);
				launchLease.Dispose();
			}
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(releaseLease ? LatestId : CurrentId, item.Current?.Id.ToString());
			Assert.Equal(releaseLease ? 1 : 0, _downloadCalls);
			if (!releaseLease)
			{
				Assert.True(item.Pending?.Failed);
				Assert.Contains("Application did not exit", item.Pending?.Message);
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ShutdownTimeoutLeavesTheInstalledApplicationUntouched(bool portable)
		{
			await using ToolCatalog catalog = CreateCatalog(portable: portable);
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ProcessWait processWait = new ProcessWait();
			Assert.True(catalog.HandleToolUpdate(UpdateRequest(), _ => processWait, TimeSpan.Zero).Ok);
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(CurrentId, item.Current?.Id.ToString());
			Assert.True(item.Pending?.Failed);
			Assert.Contains("No update was installed", item.Pending?.Message);
			Assert.Equal(0, _installerCalls);
			Assert.Equal(0, _downloadCalls);
			await AssertHandoffCanBeRetriedAsync(catalog);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task UserCancellationWhileWaitingNeverDownloads(bool portable)
		{
			await using ToolCatalog catalog = CreateCatalog(portable: portable);
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ProcessWait processWait = new ProcessWait();
			Assert.True(catalog.HandleToolUpdate(UpdateRequest(), _ => processWait).Ok);
			await processWait.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();
			Assert.Single(((IToolCatalog)catalog).Items).Cancel();
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Equal("1.0.0", catalog.HandleToolUpdate(new ToolUpdateRequest("status", ToolName)).InstalledVersion);
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);
			catalog.UpdateMainThread();
			Assert.True(Assert.Single(((IToolCatalog)catalog).Items).Pending?.Failed);
			await AssertHandoffCanBeRetriedAsync(catalog);
		}

		[Fact]
		public async Task ProcessWaitFailureLeavesTheToolRecoverableWithoutDownloading()
		{
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			FailingProcessWait processWait = new FailingProcessWait();
			Assert.True(catalog.HandleToolUpdate(UpdateRequest(), _ => processWait).Ok);
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.True(item.Pending?.Failed);
			Assert.Contains("No update was installed", item.Pending?.Message);
			Assert.Equal(CurrentId, item.Current?.Id.ToString());
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);
			await AssertHandoffCanBeRetriedAsync(catalog);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task DeploymentValidationFailureEndsTheWaitAndAllowsRecovery(bool invalidateOwnership)
		{
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ProcessWait processWait = new ProcessWait();
			Assert.True(catalog.HandleToolUpdate(UpdateRequest(), _ => processWait).Ok);
			await processWait.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));

			string toolDirectory = Path.Combine(_root.FullName, "Tools", ToolName);
			string blockedPath = Path.Combine(toolDirectory, invalidateOwnership ? ManagedToolStorage.MarkerFileName : LatestId);
			string? previousContents = invalidateOwnership ? File.ReadAllText(blockedPath) : null;
			File.WriteAllText(blockedPath, "Not a valid managed deployment or ownership marker.");
			processWait.Exited.TrySetResult();
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Equal(CurrentId, item.Current?.Id.ToString());
			Assert.True(item.Pending?.Failed);
			Assert.False(String.IsNullOrWhiteSpace(item.LifecycleError));
			Assert.Equal(item.LifecycleError, item.Pending?.Message);
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);

			if (previousContents != null)
			{
				File.WriteAllText(blockedPath, previousContents);
			}
			else
			{
				File.Delete(blockedPath);
			}
			// Normal operation validation must be reachable again after the filesystem is repaired.
			Assert.True(item.TryGetOperationDeployment(out CurrentToolDeploymentInfo? current));
			Assert.Equal(CurrentId, current?.Id.ToString());
			await AssertHandoffCanBeRetriedAsync(catalog);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task QueueingFailureReleasesProcessesAndLeavesTheToolRetryable(bool rollbackLoggingFails)
		{
			QueueFailureLogger logger = new QueueFailureLogger();
			await using ToolCatalog catalog = CreateCatalog(logger: logger);
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ProcessWait processWait = new ProcessWait();
			// State is committed before logging. Cleanup must also tolerate a second logging failure.
			logger.FailuresRemaining = rollbackLoggingFails ? 2 : 1;
			Assert.Throws<IOException>(() => catalog.HandleToolUpdate(UpdateRequest(), _ => processWait));
			Assert.True(processWait.Disposed.Task.IsCompleted);
			Assert.False(processWait.Started.Task.IsCompleted);
			catalog.UpdateMainThread();
			Assert.Null(Assert.Single(((IToolCatalog)catalog).Items).Pending);
			await AssertHandoffCanBeRetriedAsync(catalog);
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);
		}

		[Fact]
		public async Task ProcessCaptureFailureDoesNotReserveTheTool()
		{
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			IToolUpdateProcessWait FailCapture(int[] _) => throw new IOException("Injected process capture failure.");
			Assert.Throws<IOException>(() => catalog.HandleToolUpdate(UpdateRequest(), FailCapture));
			Assert.Null(Assert.Single(((IToolCatalog)catalog).Items).Pending);
			await AssertHandoffCanBeRetriedAsync(catalog);
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);
		}

		[Theory]
		[InlineData(5, "process_access_denied")]
		[InlineData(6, "process_capture_failed")]
		public async Task NativeProcessCaptureFailureReturnsAnActionableRejectionWithoutReservingTheTool(int errorCode, string expectedState)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			IToolUpdateProcessWait FailCapture(int[] _) => throw new Win32Exception(errorCode);
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			await using ToolUpdateServer server = new ToolUpdateServer(request => catalog.HandleToolUpdate(request, FailCapture),
				NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			ToolUpdateResponse response = await ToolUpdateProtocol.SendAsync(UpdateRequest(), pipeName, timeout.Token);
			Assert.False(response.Ok);
			Assert.Equal(expectedState, response.State);
			Assert.Equal(ToolName, response.ToolId);
			Assert.Equal(LatestId, response.DeploymentId);
			Assert.Contains("No update was queued", response.Message);
			Assert.Contains(errorCode == 5 ? "Close" : "logs", response.Message);
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			Assert.Null(item.Pending);
			Assert.Equal(CurrentId, item.Current?.Id.ToString());
			await AssertHandoffCanBeRetriedAsync(catalog);
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);
		}

		[Fact]
		public async Task LostAcknowledgementKeepsTheAcceptedHandoffGuarded()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ProcessWait processWait = new ProcessWait();
			TaskCompletionSource accepted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			await using ToolUpdateServer server = new ToolUpdateServer(request =>
			{
				ToolUpdateResponse response = catalog.HandleToolUpdate(request, _ => processWait);
				if (response.State == "queued")
				{
					accepted.TrySetResult();
				}
				return response;
			}, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			using (NamedPipeClientStream client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly))
			{
				await client.ConnectAsync(timeout.Token);
				await ToolUpdateProtocol.WriteAsync(client, UpdateRequest(), timeout.Token);
				await accepted.Task.WaitAsync(timeout.Token);
				// Disconnect without reading the acknowledgement. This does not revoke user consent.
			}
			await processWait.Started.Task.WaitAsync(timeout.Token);
			ToolUpdateResponse status = await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", ToolName), pipeName, timeout.Token);
			Assert.True(status.Ok);
			Assert.Equal("busy", status.State);
			Assert.False(status.CanInstall);
			Assert.Contains("Wait", status.InstallBlockReason);
			Assert.Equal(0, _downloadCalls);
			catalog.UpdateMainThread();
			Assert.Single(((IToolCatalog)catalog).Items).Cancel();
			await processWait.Disposed.Task.WaitAsync(timeout.Token);
			Assert.Equal(0, _installerCalls);
		}

		[Fact]
		public async Task ConcurrentRequestsQueueOnlyOneConfirmedDeployment()
		{
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ProcessWait processWait = new ProcessWait();
			int captures = 0;
			TaskCompletionSource start = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task<ToolUpdateResponse>[] requests = Enumerable.Range(0, 2).Select(_ => Task.Run(async () =>
			{
				await start.Task;
				return catalog.HandleToolUpdate(UpdateRequest(), _ =>
				{
					Interlocked.Increment(ref captures);
					return processWait;
				});
			})).ToArray();
			start.SetResult();
			ToolUpdateResponse[] responses = await Task.WhenAll(requests).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Single(responses.Where(response => response.Ok && response.State == "queued"));
			Assert.Single(responses.Where(response => !response.Ok));
			Assert.Equal(1, captures);
			Assert.Equal(0, _downloadCalls);
			await processWait.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			catalog.UpdateMainThread();
			Assert.Single(((IToolCatalog)catalog).Items).Cancel();
			await processWait.Disposed.Task.WaitAsync(TimeSpan.FromSeconds(10));
		}

		[Fact]
		public async Task StoppedCatalogRejectsNewHandoffsBeforeCapturingProcesses()
		{
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			await catalog.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			IToolUpdateProcessWait RejectCapture(int[] _) => throw new InvalidOperationException("Shutdown must reject new work.");
			ToolUpdateResponse response = catalog.HandleToolUpdate(UpdateRequest(), RejectCapture);
			Assert.False(response.Ok);
			Assert.Equal("shutting_down", response.State);
			Assert.Equal(0, _downloadCalls);
		}

		[Fact]
		public async Task CatalogShutdownCancelsAWaitingHandoffWithoutDownloading()
		{
			await using ToolCatalog catalog = CreateCatalog();
			catalog.SetMarketplaceTools(new[] { MakeTool() });
			ProcessWait processWait = new ProcessWait();
			Assert.True(catalog.HandleToolUpdate(UpdateRequest(), _ => processWait).Ok);
			await processWait.Started.Task.WaitAsync(TimeSpan.FromSeconds(10));
			await catalog.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10));
			Assert.True(processWait.Disposed.Task.IsCompleted);
			Assert.Equal(0, _downloadCalls);
			Assert.Equal(0, _installerCalls);
		}

		[Theory]
		[InlineData("install", ToolName)]
		[InlineData("update", "")]
		[InlineData("status", "does-not-exist")]
		public async Task UnknownCommandsAndToolsFailClosed(string operation, string toolId)
		{
			await using ToolCatalog catalog = CreateCatalog();
			Assert.False(catalog.HandleToolUpdate(new ToolUpdateRequest(operation, toolId)).Ok);
		}

		[Fact]
		public async Task PipeRoundTripUsesAnIsolatedTestEndpoint()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			ToolUpdateResponse expected = new ToolUpdateResponse(true, "ready", "test", ToolName, "1.0.0", "2.0.0", LatestId, true);
			await using ToolUpdateServer server = new ToolUpdateServer(request =>
			{
				Assert.Equal("status", request.Operation);
				Assert.Equal(ToolName, request.ToolId);
				return expected;
			}, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			Assert.Equal(expected, await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", ToolName), pipeName, timeout.Token));
		}

		[Fact]
		public async Task RequestFailureDoesNotDisableSubsequentCliRequests()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			int requests = 0;
			await using ToolUpdateServer server = new ToolUpdateServer(_ =>
			{
				if (++requests == 1)
				{
					throw new Exception("Injected request failure");
				}
				return new ToolUpdateResponse(true, "ready", "recovered", ToolName);
			}, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			ToolUpdateRequest request = new ToolUpdateRequest("status", ToolName);
			Assert.False((await ToolUpdateProtocol.SendAsync(request, pipeName, timeout.Token)).Ok);
			Assert.True((await ToolUpdateProtocol.SendAsync(request, pipeName, timeout.Token)).Ok);
		}

		[Theory]
		[InlineData("negative-length")]
		[InlineData("empty-frame")]
		[InlineData("oversized-frame")]
		[InlineData("null-json")]
		[InlineData("invalid-json")]
		[InlineData("truncated-header")]
		[InlineData("truncated-payload")]
		public async Task MalformedRequestDoesNotDisableTheNextClient(string failure)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Tool update commands currently require Windows.");
			string pipeName = "ToolUpdateTests." + Guid.NewGuid().ToString("N");
			int handled = 0;
			await using ToolUpdateServer server = new ToolUpdateServer(_ =>
			{
				Interlocked.Increment(ref handled);
				return new ToolUpdateResponse(true, "ready", "recovered", ToolName);
			}, NullLogger<ToolUpdateServer>.Instance, pipeName);
			server.Start();
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(10));
			using (NamedPipeClientStream client = new NamedPipeClientStream(".", pipeName, PipeDirection.InOut, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly))
			{
				await client.ConnectAsync(timeout.Token);
				byte[] payload = Encoding.UTF8.GetBytes(failure == "null-json" ? "null" : "{");
				int length = failure switch
				{
					"negative-length" => -1,
					"empty-frame" => 0,
					"oversized-frame" => 32769,
					"truncated-payload" => 100,
					_ => payload.Length,
				};
				byte[] header = new byte[4];
				BinaryPrimitives.WriteInt32LittleEndian(header, length);
				await client.WriteAsync(header.AsMemory(0, failure == "truncated-header" ? 2 : 4), timeout.Token);
				if (failure is "null-json" or "invalid-json")
				{
					await client.WriteAsync(payload, timeout.Token);
				}
				if (failure is not ("truncated-header" or "truncated-payload"))
				{
					// Wait for the server to reject this connection before starting the next client.
					Assert.Equal(0, await client.ReadAsync(new byte[1], timeout.Token));
				}
			}
			ToolUpdateResponse response = await ToolUpdateProtocol.SendAsync(new ToolUpdateRequest("status", ToolName), pipeName, timeout.Token);
			Assert.True(response.Ok);
			Assert.Equal("recovered", response.Message);
			Assert.Equal(1, handled);
		}

		[Theory]
		[InlineData(-1)]
		[InlineData(0)]
		[InlineData(32769)]
		public async Task ProtocolRejectsUnboundedMessagesBeforeReadingPayload(int length)
		{
			using MemoryStream stream = new MemoryStream(BitConverter.GetBytes(length));
			await Assert.ThrowsAsync<InvalidDataException>(() => ToolUpdateProtocol.ReadAsync<ToolUpdateRequest>(stream, CancellationToken.None));
		}
	}
}
