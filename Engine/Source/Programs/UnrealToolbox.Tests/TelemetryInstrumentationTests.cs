// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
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
	public partial class TelemetryInstrumentationTests : IDisposable
	{
		readonly SynchronizationContext? _previousSyncContext;
		readonly DirectoryReference _tempRoot;
		readonly FileReference _configFile;
		readonly DirectoryReference _toolsDir;

		public TelemetryInstrumentationTests()
		{
			_previousSyncContext = SynchronizationContext.Current;
			SynchronizationContext.SetSynchronizationContext(null);
			_tempRoot = new DirectoryReference(Path.Combine(TestDirectories.GetTempPath(), "UnrealToolbox.Tests", nameof(TelemetryInstrumentationTests), Guid.NewGuid().ToString("N")));
			_configFile = FileReference.Combine(_tempRoot, "Tools.json");
			_toolsDir = DirectoryReference.Combine(_tempRoot, "Tools");
		}

		public void Dispose()
		{
			SynchronizationContext.SetSynchronizationContext(_previousSyncContext);
			if (DirectoryReference.Exists(_tempRoot))
			{
				Directory.Delete(_tempRoot.FullName, recursive: true);
			}
		}

		[Fact]
		public async Task CatalogRefreshSuccessRecordsRedactedPayload()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = CreateBuilder(telemetry);
			ToolId toolId = new ToolId("catalog-success");
			StaticMarketplace marketplace = new StaticMarketplace(new[] { MakeTool(toolId, "Catalog Success") });
			ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			try
			{
				catalog.Start();

				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(5.0));
				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(timeoutSource.Token);

				Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
				ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
				Assert.Equal("unknown", telemetryEvent.Properties["sourceKind"]);
				Assert.Equal(true, telemetryEvent.Properties["sourceConfigured"]);
				Assert.Equal(true, telemetryEvent.Properties["isAuthoritative"]);
				Assert.Equal(true, telemetryEvent.Properties["success"]);
				Assert.Equal(1, telemetryEvent.Properties["returnedToolCount"]);
				Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
				Assert.Equal(1, marketplace.GetToolsCallCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CatalogRefreshFailureRecordsFailurePayloadAndFlushes()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = CreateBuilder(telemetry);
			ThrowingMarketplace marketplace = new ThrowingMarketplace(new HttpRequestException("network down"));
			ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			try
			{
				catalog.Start();

				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(5.0));
				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(timeoutSource.Token);

				Assert.Equal(ToolboxTelemetryErrorKind.Network, summary.ErrorKind);
				ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
				Assert.Equal(true, telemetryEvent.Properties["sourceConfigured"]);
				Assert.Equal(false, telemetryEvent.Properties["success"]);
				Assert.Equal(false, telemetryEvent.Properties["isAuthoritative"]);
				Assert.Equal("network", telemetryEvent.Properties["errorKind"]);
				Assert.True(telemetry.FlushCount > 0);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CatalogRefreshTimeoutRecordsSourceFailureAndKeepsHealthyResults()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = CreateBuilder(telemetry);
			ToolId toolId = new ToolId("catalog-timeout-healthy");
			StaticMarketplace healthyMarketplace = new StaticMarketplace(new[] { MakeTool(toolId, "Catalog Timeout Healthy") });
			ThrowingMarketplace timedOutMarketplace = new ThrowingMarketplace(new TaskCanceledException("request timed out"));
			ToolCatalog catalog = new ToolCatalog(new IToolMarketplace[] { healthyMarketplace, timedOutMarketplace }, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			try
			{
				catalog.Start();

				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(5.0));
				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(timeoutSource.Token);

				Assert.Equal(ToolboxTelemetryStartupCatalogState.Failed, summary.StartupCatalogState);
				Assert.Equal(ToolboxTelemetryErrorKind.Timeout, summary.ErrorKind);
				Assert.Equal(1, summary.ToolCount);

				Assert.Contains(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted && (bool)x.Properties["success"]!);
				ToolboxTelemetryEvent failureEvent = Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted && !(bool)x.Properties["success"]!);
				Assert.Equal("timeout", failureEvent.Properties["errorKind"]);
				Assert.True(telemetry.FlushCount > 0);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task LaunchHandoffFailureRecordsToolPayloadAndFlushes()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = CreateBuilder(telemetry);
			ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);
			try
			{
				ToolId toolId = new ToolId("launch-failure");
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig
			{
				RunCommand = new ToolCommand { FileName = "definitely-missing-toolbox-test-command.exe" }
			});
			Directory.CreateDirectory(current.Dir!.FullName);

			catalog.SetMarketplaceTools(new[] { MakeTool(toolId, "Launch Failure", current: current) });
				catalog.UpdateMainThread();
				IToolCatalogItem item = ((IToolCatalog)catalog).Items.Single(x => x.Id == toolId);

				item.Run();

				ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolLaunchHandoffCompleted);
				Assert.Equal("launch-failure", telemetryEvent.Properties["toolId"]);
				Assert.Equal(false, telemetryEvent.Properties["success"]);
				Assert.Equal("processFailed", telemetryEvent.Properties["errorKind"]);
				Assert.Equal("command", telemetryEvent.Properties["launchKind"]);
				Assert.True(telemetry.FlushCount > 0);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Fact]
		public async Task CatalogRefreshRecordsUnconfiguredSourceWithoutTreatingItAsFailure()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = CreateBuilder(telemetry);
			StaticMarketplace marketplace = new StaticMarketplace(Array.Empty<MarketplaceTool>(), isConfigured: false);
			ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, builder, NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			try
			{
				catalog.Start();

				using CancellationTokenSource timeoutSource = new CancellationTokenSource(TimeSpan.FromSeconds(5.0));
				ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(timeoutSource.Token);

				Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
				ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
				Assert.Equal(false, telemetryEvent.Properties["sourceConfigured"]);
				Assert.Equal(true, telemetryEvent.Properties["isAuthoritative"]);
				Assert.Equal(true, telemetryEvent.Properties["success"]);
				Assert.Equal(0, telemetryEvent.Properties["returnedToolCount"]);
				Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
				Assert.Equal(0, marketplace.GetToolsCallCount);
			}
			finally
			{
				await catalog.DisposeAsync();
			}
		}

		[Theory]
		[InlineData(0)]
		[InlineData(2)]
		public async Task AuthoritativeUnrealGameSyncRefreshRecordsInstalledToolCount(int installedToolCount)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			List<MarketplaceTool> tools = new List<MarketplaceTool>();
			for (int index = 0; index < installedToolCount; index++)
			{
				tools.Add(MakeTool(new ToolId($"installed-ugs-tool-{index}"), $"Installed UGS Tool {index}", MakeCurrent(new ToolConfig())));
			}

			NamedMarketplace marketplace = new NamedMarketplace(new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync"), isAuthoritative: true, tools);
			await using ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			catalog.Start();
			await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, item => item.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
			Assert.Equal("unrealGameSync", telemetryEvent.Properties["sourceKind"]);
			Assert.Equal(true, telemetryEvent.Properties["isAuthoritative"]);
			Assert.Equal(installedToolCount, telemetryEvent.Properties["returnedToolCount"]);
			Assert.Equal(installedToolCount, telemetryEvent.Properties["installedToolCount"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("installedToolIds"));
		}

		[Theory]
		[InlineData(ToolSourceKind.UnrealGameSync, false)]
		[InlineData(ToolSourceKind.Horde, true)]
		public async Task InstalledToolCountIsOmittedForStaleOrNonUnrealGameSyncSnapshots(ToolSourceKind sourceKind, bool isAuthoritative)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			MarketplaceTool installedTool = MakeTool(new ToolId("installed-tool"), "Installed Tool", MakeCurrent(new ToolConfig()));
			NamedMarketplace marketplace = new NamedMarketplace(new ToolSourceInfo(sourceKind, "TestMarketplace"), isAuthoritative, new[] { installedTool });
			await using ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			catalog.Start();
			await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, item => item.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
			Assert.False(telemetryEvent.Properties.ContainsKey("installedToolCount"));
		}

		[Theory]
		[InlineData("Perforce")]
		[InlineData("Horde")]
		public async Task ZeroExitUgsBackendFailureOmitsAuthoritativeInstalledCount(string backend)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			await using UnrealGameSyncMarketplace marketplace = new UnrealGameSyncMarketplace(
				new UnrealGameSyncMarketplaceDeploySettings(),
				new BackendFailureUgsInterop(backend),
				FileReference.Combine(_tempRoot, "UnrealGameSyncMarketplace.json"),
				NullLogger<UnrealGameSyncMarketplace>.Instance);
			await using ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			catalog.Start();
			await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(5));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, item => item.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
			Assert.Equal("unrealGameSync", telemetryEvent.Properties["sourceKind"]);
			Assert.Equal(false, telemetryEvent.Properties["isAuthoritative"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("installedToolCount"));
		}

		[Theory]
		[InlineData("OtherMarketplace", "external")]
		public async Task CatalogRefreshAttributesExternalSourcesAndExposesNonauthoritativeResults(string sourceDetail, string expectedSourceKind)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			NamedMarketplace marketplace = new NamedMarketplace(new ToolSourceInfo(ToolSourceKind.External, sourceDetail), isAuthoritative: false);
			await using ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			catalog.Start();
			await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
			Assert.Equal(expectedSourceKind, telemetryEvent.Properties["sourceKind"]);
			Assert.Equal(true, telemetryEvent.Properties["sourceConfigured"]);
			Assert.Equal(true, telemetryEvent.Properties["success"]);
			Assert.Equal(false, telemetryEvent.Properties["isAuthoritative"]);
			Assert.Equal(0, telemetryEvent.Properties["returnedToolCount"]);
		}

		[Theory]
		[InlineData(HttpStatusCode.Unauthorized)]
		[InlineData(HttpStatusCode.Forbidden)]
		public async Task CatalogRefreshClassifiesHttpAuthenticationFailures(HttpStatusCode statusCode)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ThrowingMarketplace marketplace = new ThrowingMarketplace(new HttpRequestException("request failed", null, statusCode));
			await using ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			catalog.Start();
			ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(ToolboxTelemetryErrorKind.Auth, summary.ErrorKind);
			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
			Assert.Equal("auth", telemetryEvent.Properties["errorKind"]);
		}

		[Theory]
		[InlineData("permission", "permission")]
		[InlineData("manifest", "invalidManifest")]
		[InlineData("platform", "unsupportedPlatform")]
		[InlineData("io", "io")]
		[InlineData("missingFile", "missingFile")]
		[InlineData("missingDirectory", "missingFile")]
		public async Task CatalogRefreshClassifiesActionableOperationalFailures(string failureKind, string expectedErrorKind)
		{
			Exception failure = failureKind switch
			{
				"permission" => new UnauthorizedAccessException("access denied"),
				"manifest" => new InvalidDataException("invalid manifest"),
				"platform" => new PlatformNotSupportedException("unsupported platform"),
				"io" => new IOException("payload unavailable"),
				"missingFile" => new FileNotFoundException("payload missing"),
				"missingDirectory" => new DirectoryNotFoundException("payload directory missing"),
				_ => throw new ArgumentException("Unknown test failure kind", nameof(failureKind)),
			};
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ThrowingMarketplace marketplace = new ThrowingMarketplace(failure);
			await using ToolCatalog catalog = new ToolCatalog(new[] { marketplace }, NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);

			catalog.Start();
			await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(30.0));

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.CatalogRefreshCompleted);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
		}

		[Fact]
		public async Task ToolUninstallRecordsOneSuccessfulTerminalOutcome()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir);
			IToolCatalogItem item = AddInstalledTool(catalog, "uninstall-success", new ToolConfig());

			item.Uninstall();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UninstallCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal("uninstall-success", telemetryEvent.Properties["toolId"]);
			Assert.Equal(true, telemetryEvent.Properties["success"]);
			Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
			Assert.Equal("downloadOnly", telemetryEvent.Properties["installKind"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("failureStage"));
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted);
		}

		[Fact]
		public async Task ToolUninstallPreservesFailedCommandExitCode()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, processRunner: new FixedExitProcessRunner(7));
			IToolCatalogItem item = AddInstalledTool(catalog, "uninstall-failure", new ToolConfig
			{
				UninstallCommand = new ToolCommand { FileName = "uninstall.exe" },
			});

			item.Uninstall();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UninstallCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("processFailed", telemetryEvent.Properties["errorKind"]);
			Assert.Equal("command", telemetryEvent.Properties["installKind"]);
			Assert.Equal(7, telemetryEvent.Properties["exitCode"]);
			Assert.Equal("deploymentApplication", telemetryEvent.Properties["failureStage"]);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted);
		}

		[Fact]
		public async Task ToolUninstallReportsPersistenceFailureInsteadOfSuccess()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				stateWriter: (_, _, _) => Task.FromException(new UnauthorizedAccessException("state cannot be written")));
			IToolCatalogItem item = AddInstalledTool(catalog, "uninstall-persistence", new ToolConfig());

			item.Uninstall();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UninstallCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("permission", telemetryEvent.Properties["errorKind"]);
			Assert.Equal("statePersistence", telemetryEvent.Properties["failureStage"]);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted);
		}

		[Theory]
		[InlineData(false, 1618, "msiBusy")]
		[InlineData(true, 1602, "cancelled")]
		public async Task ToolUninstallPreservesMsiBusyAndCancellationResults(bool cancelled, int exitCode, string expectedErrorKind)
		{
			const string ProductCode = "01234567-89AB-CDEF-0123-456789ABCDEF";
			RecordingTelemetry telemetry = new RecordingTelemetry();
			MsiCommandRunner msiRunner = (_, _, _) => Task.FromResult(new MsiProcessResult(
				ProcessStarted: true,
				TerminalExitObserved: true,
				Cancelled: cancelled,
				ExitCode: exitCode,
				Failure: null));
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				msiCommandRunner: msiRunner,
				msiProductRegistrationQuery: _ => true,
				isWindows: () => true);
			ToolId toolId = new ToolId("uninstall-msi");
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig
			{
				InstallCommand = new ToolCommand { FileName = "install.exe" },
			});
			Directory.CreateDirectory(current.Dir!.FullName);
			catalog.SetMarketplaceTools(new[]
			{
				new MarketplaceTool(toolId, "MSI uninstall", "MSI uninstall", ProductCode, null, null, current, null),
			});
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Uninstall();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UninstallCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("msi", telemetryEvent.Properties["installKind"]);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
			Assert.Equal(exitCode, telemetryEvent.Properties["exitCode"]);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted);
		}

		[Theory]
		[InlineData(false, 1618, "msiBusy", false)]
		[InlineData(true, 1602, "cancelled", false)]
		[InlineData(false, 1618, "msiBusy", true)]
		[InlineData(true, 1602, "cancelled", true)]
		public async Task ToolUpdatePreservesFailedUninstallMsiBusyAndCancellationResults(bool cancelled, int exitCode, string expectedErrorKind, bool failTerminalSave)
		{
			const string ProductCode = "01234567-89AB-CDEF-0123-456789ABCDEF";
			RecordingTelemetry telemetry = new RecordingTelemetry();
			int stateWrites = 0;
			MsiCommandRunner msiRunner = (_, _, _) => Task.FromResult(new MsiProcessResult(
				ProcessStarted: true,
				TerminalExitObserved: true,
				Cancelled: cancelled,
				ExitCode: exitCode,
				Failure: null));
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ProductCode, null, "2.0");
				return true;
			};
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				stateWriter: (_, _, _) => Interlocked.Increment(ref stateWrites) > 1 && failTerminalSave
					? Task.FromException(new UnauthorizedAccessException("terminal state cannot be written"))
					: Task.CompletedTask,
				msiCommandRunner: msiRunner,
				msiProductRegistrationQuery: _ => true,
				isWindows: () => true,
				msiPackageIdentityReader: identityReader);
			ToolId toolId = new ToolId("update-msi-uninstall");
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig());
			Directory.CreateDirectory(current.Dir!.FullName);
			MarketplaceToolDeployment latest = MakeHashedDeployment(directory => File.WriteAllText(Path.Combine(directory.FullName, "installer.msi"), "test installer"));
			catalog.SetMarketplaceTools(new[]
			{
				new MarketplaceTool(toolId, "MSI update", "MSI update", ProductCode, latest, null, current),
			});
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UpdateCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("msi", telemetryEvent.Properties["installKind"]);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
			Assert.Equal(exitCode, telemetryEvent.Properties["exitCode"]);
			Assert.Equal("deploymentApplication", telemetryEvent.Properties["failureStage"]);
			Assert.Equal(2, stateWrites);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task SuccessfulManagedOperationOmitsFailureStage(bool isUpdate)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			FixedExitProcessRunner processRunner = new FixedExitProcessRunner(0);
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, processRunner: processRunner);
			CurrentToolDeploymentInfo? current = isUpdate ? MakeCurrent(new ToolConfig()) : null;
			if (current?.Dir != null)
			{
				DirectoryReference.CreateDirectory(current.Dir);
			}
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"install.exe"}}""");
					return Task.CompletedTask;
				},
			};
			catalog.SetMarketplaceTools(new[] { MakeTool(new ToolId("operation-success"), "Successful Operation", current, latest) });
			catalog.UpdateMainThread();

			Assert.Single(((IToolCatalog)catalog).Items).Install();
			ToolboxTelemetryEvent telemetryEvent = await (isUpdate ? telemetry.UpdateCompleted : telemetry.InstallCompleted).WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(true, telemetryEvent.Properties["success"]);
			Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
			Assert.Equal("command", telemetryEvent.Properties["installKind"]);
			Assert.Equal(0, telemetryEvent.Properties["exitCode"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("failureStage"));
			Assert.Equal(1, processRunner.StartCount);
			Assert.Single(telemetry.Events, x => x.EventName == telemetryEvent.EventName);
		}

		[Theory]
		[InlineData(0, "permission", "statePersistence")]
		[InlineData(7, "processFailed", "deploymentApplication")]
		public async Task ToolUpdatePreservesCommandResultWhenStateSaveFails(int exitCode, string expectedErrorKind, string expectedFailureStage)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			FixedExitProcessRunner processRunner = new FixedExitProcessRunner(exitCode);
			int stateWrites = 0;
			int cleanupRequests = 0;
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				requestCleanup: () => Interlocked.Increment(ref cleanupRequests),
				stateWriter: (_, _, _) =>
				{
					Interlocked.Increment(ref stateWrites);
					return Task.FromException(new UnauthorizedAccessException("state cannot be written"));
				},
				processRunner: processRunner);
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig());
			DirectoryReference.CreateDirectory(current.Dir!);
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"install.exe"},"requiresElevation":true}""");
					return Task.CompletedTask;
				},
			};
			catalog.SetMarketplaceTools(new[] { MakeTool(new ToolId("command-state-failure"), "Command State Failure", current, latest) });
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UpdateCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));
			catalog.UpdateMainThread();

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
			Assert.Equal(expectedFailureStage, telemetryEvent.Properties["failureStage"]);
			Assert.Equal("command", telemetryEvent.Properties["installKind"]);
			Assert.Equal(true, telemetryEvent.Properties["requiresElevation"]);
			Assert.Equal(exitCode, telemetryEvent.Properties["exitCode"]);
			Assert.Equal(1, processRunner.StartCount);
			Assert.Equal(1, stateWrites);
			Assert.Equal(0, cleanupRequests);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Equal("The deployment state could not be saved.", item.LifecycleError);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task SuccessfulManagedAndUnrealGameSyncUpdatesReportDeniedStateSave(bool isUnrealGameSync)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			int extractionCalls = 0;
			int cleanupRequests = 0;
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				requestCleanup: () => Interlocked.Increment(ref cleanupRequests),
				stateWriter: (_, _, _) => Task.FromException(new UnauthorizedAccessException("state cannot be written")));
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig());
			DirectoryReference.CreateDirectory(current.Dir!);
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = (_, _) =>
				{
					Interlocked.Increment(ref extractionCalls);
					return Task.CompletedTask;
				},
			};
			ToolSourceInfo? source = isUnrealGameSync ? new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync") : null;
			catalog.SetMarketplaceTools(new[] { MakeTool(new ToolId("update-state-failure"), "Update State Failure", current, latest, source) });
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UpdateCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));
			catalog.UpdateMainThread();

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("permission", telemetryEvent.Properties["errorKind"]);
			Assert.Equal("statePersistence", telemetryEvent.Properties["failureStage"]);
			Assert.Equal("downloadOnly", telemetryEvent.Properties["installKind"]);
			Assert.Equal(isUnrealGameSync ? "unrealGameSync" : "unknown", telemetryEvent.Properties["sourceKind"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("exitCode"));
			Assert.Equal(1, extractionCalls);
			Assert.Equal(0, cleanupRequests);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Equal("The deployment state could not be saved.", item.LifecycleError);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted);
		}

		[Theory]
		[InlineData(0, "io", "cleanupRequest")]
		[InlineData(7, "processFailed", "deploymentApplication")]
		public async Task ToolUpdateCleanupRequestFailureDoesNotReplaceOriginalOutcome(int exitCode, string expectedErrorKind, string expectedFailureStage)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			byte[]? savedState = null;
			int cleanupRequests = 0;
			bool stateWrittenBeforeCleanup = false;
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				requestCleanup: () =>
				{
					Interlocked.Increment(ref cleanupRequests);
					stateWrittenBeforeCleanup = savedState != null;
					throw new IOException("cleanup request could not be queued");
				},
				stateWriter: (_, data, _) =>
				{
					savedState = data;
					return Task.CompletedTask;
				},
				processRunner: new FixedExitProcessRunner(exitCode));
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig());
			DirectoryReference.CreateDirectory(current.Dir!);
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = (directory, _) =>
				{
					File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), """{"installCommand":{"fileName":"install.exe"}}""");
					return Task.CompletedTask;
				},
			};
			catalog.SetMarketplaceTools(new[] { MakeTool(new ToolId("cleanup-request-failure"), "Cleanup Request Failure", current, latest) });
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UpdateCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));
			catalog.UpdateMainThread();

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
			Assert.Equal(expectedFailureStage, telemetryEvent.Properties["failureStage"]);
			Assert.Equal("command", telemetryEvent.Properties["installKind"]);
			Assert.Equal(exitCode, telemetryEvent.Properties["exitCode"]);
			Assert.True(stateWrittenBeforeCleanup);
			Assert.Equal(1, cleanupRequests);
			Assert.Equal(current.Id, item.Current?.Id);
			Assert.Equal("The deployment state could not be saved.", item.LifecycleError);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted);
		}

		[Theory]
		[InlineData(false, "io", "io", "payloadAcquisition")]
		[InlineData(false, "missingFile", "missingFile", "payloadAcquisition")]
		[InlineData(false, "missingDirectory", "missingFile", "payloadAcquisition")]
		[InlineData(false, "invalidData", "invalidManifest", "payloadAcquisition")]
		[InlineData(false, "invalidJson", "invalidManifest", "payloadAcquisition")]
		[InlineData(false, "unexpected", "unknown", "payloadAcquisition")]
		[InlineData(false, "unverifiedWrapper", "unknown", "payloadAcquisition")]
		[InlineData(false, "cancelled", "cancelled", "payloadAcquisition")]
		[InlineData(false, "taskCancelled", "cancelled", "payloadAcquisition")]
		[InlineData(false, "timeout", "timeout", "payloadAcquisition")]
		[InlineData(true, "io", "io", "deploymentApplication")]
		[InlineData(true, "cancelled", "cancelled", "deploymentApplication")]
		public async Task DeploymentCallbackFailureSurvivesFailedTerminalSave(bool isUnrealGameSync, string failureKind, string expectedErrorKind, string expectedFailureStage)
		{
			Exception failure = failureKind switch
			{
				"io" => new IOException("payload unavailable"),
				"missingFile" => new FileNotFoundException("payload missing"),
				"missingDirectory" => new DirectoryNotFoundException("payload directory missing"),
				"invalidData" => new InvalidDataException("invalid payload"),
				"invalidJson" => new JsonException("invalid manifest"),
				"unexpected" => new InvalidOperationException("unexpected payload failure"),
				"unverifiedWrapper" => new InvalidOperationException("unexpected wrapper", new UnauthorizedAccessException("inner cause is not authoritative")),
				"cancelled" => new OperationCanceledException("operation cancelled"),
				"taskCancelled" => new TaskCanceledException("operation cancelled"),
				"timeout" => new TimeoutException("payload timed out"),
				_ => throw new ArgumentException("Unknown test failure kind", nameof(failureKind)),
			};
			RecordingTelemetry telemetry = new RecordingTelemetry();
			int stateWrites = 0;
			int cleanupRequests = 0;
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				requestCleanup: () => Interlocked.Increment(ref cleanupRequests),
				stateWriter: (_, _, _) =>
				{
					Interlocked.Increment(ref stateWrites);
					return Task.FromException(new UnauthorizedAccessException("terminal state cannot be written"));
				});
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig { InstallCommand = new ToolCommand { FileName = "old-installer.exe" } });
			DirectoryReference.CreateDirectory(current.Dir!);
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = (_, _) => Task.FromException(failure),
			};
			ToolSourceInfo? source = isUnrealGameSync ? new ToolSourceInfo(ToolSourceKind.UnrealGameSync, "UnrealGameSync") : null;
			catalog.SetMarketplaceTools(new[] { MakeTool(new ToolId("callback-failure"), "Callback Failure", current, latest, source) });
			catalog.UpdateMainThread();

			Assert.Single(((IToolCatalog)catalog).Items).Install();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UpdateCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
			Assert.Equal(expectedFailureStage, telemetryEvent.Properties["failureStage"]);
			Assert.Equal("unknown", telemetryEvent.Properties["installKind"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("exitCode"));
			Assert.Equal(1, stateWrites);
			Assert.Equal(0, cleanupRequests);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted);
		}

		[Fact]
		public async Task RunningToolFailureIsAttributedToPreparationBeforePayloadAcquisition()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			int extractionCalls = 0;
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir, isWindows: () => true, toolProcessIdProbe: _ => 123);
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig());
			DirectoryReference.CreateDirectory(current.Dir!);
			MarketplaceToolDeployment latest = new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = (_, _) =>
				{
					Interlocked.Increment(ref extractionCalls);
					return Task.CompletedTask;
				},
			};
			catalog.SetMarketplaceTools(new[] { MakeTool(new ToolId("running-tool"), "Running Tool", current, latest) });
			catalog.UpdateMainThread();

			Assert.Single(((IToolCatalog)catalog).Items).Install();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UpdateCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("processFailed", telemetryEvent.Properties["errorKind"]);
			Assert.Equal("preparation", telemetryEvent.Properties["failureStage"]);
			Assert.Equal("unknown", telemetryEvent.Properties["installKind"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("exitCode"));
			Assert.Equal(0, extractionCalls);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted);
		}

		[Theory]
		[InlineData(false, false, "io")]
		[InlineData(false, true, "permission")]
		[InlineData(true, false, "io")]
		[InlineData(true, true, "permission")]
		public async Task MsiIntentWriteFailureRetainsCauseWithoutLaunchingInstaller(bool isManifestMsi, bool permissionDenied, string expectedErrorKind)
		{
			const string ProductCode = "01234567-89AB-CDEF-0123-456789ABCDEF";
			RecordingTelemetry telemetry = new RecordingTelemetry();
			int stateWrites = 0;
			int runnerCalls = 0;
			int cleanupRequests = 0;
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ProductCode, null, "2.0");
				return true;
			};
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				requestCleanup: () => Interlocked.Increment(ref cleanupRequests),
				stateWriter: (file, data, _) =>
				{
					if (Interlocked.Increment(ref stateWrites) == 1)
					{
						return Task.FromException(permissionDenied ? new UnauthorizedAccessException("intent write denied") : new IOException("intent write failed"));
					}
					FileReference.WriteAllBytes(file, data);
					return Task.CompletedTask;
				},
				msiCommandRunner: (_, _, _) =>
				{
					Interlocked.Increment(ref runnerCalls);
					return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
				},
				msiProductRegistrationQuery: _ => false,
				isWindows: () => true,
				msiPackageIdentityReader: identityReader);
			MarketplaceToolDeployment latest = MakeHashedDeployment(directory =>
			{
				File.WriteAllBytes(Path.Combine(directory.FullName, "installer.msi"), Array.Empty<byte>());
				string manifest = isManifestMsi
					? """{"installer":{"type":"msi","path":"installer.msi","productCode":"01234567-89AB-CDEF-0123-456789ABCDEF"},"runCommand":{"fileName":"Tool.exe"}}"""
					: "{}";
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), manifest);
			});
			catalog.SetMarketplaceTools(new[] { new MarketplaceTool(new ToolId("intent-write-failure"), "Intent Write Failure", "Intent Write Failure", isManifestMsi ? null : ProductCode, latest, null) });
			catalog.UpdateMainThread();
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);

			item.Install();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.InstallCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));
			catalog.UpdateMainThread();

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
			Assert.Equal("statePersistence", telemetryEvent.Properties["failureStage"]);
			Assert.Equal("msi", telemetryEvent.Properties["installKind"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("exitCode"));
			Assert.Equal(0, runnerCalls);
			Assert.Equal(0, cleanupRequests);
			Assert.Equal(2, stateWrites);
			Assert.Null(item.Current);
			using JsonDocument document = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			JsonElement savedItem = Assert.Single(document.RootElement.GetProperty("items").EnumerateArray());
			Assert.False(savedItem.TryGetProperty("msiLifecycleIntent", out _));
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolInstallCompleted);
		}

		[Theory]
		[InlineData(true, true, 1602, "cancelled")]
		[InlineData(false, true, null, "cancelled")]
		[InlineData(false, false, null, "processFailed")]
		public async Task MsiUninstallFailureSurvivesSubsequentStateSaveFailure(bool processStarted, bool cancelled, int? exitCode, string expectedErrorKind)
		{
			const string ProductCode = "01234567-89AB-CDEF-0123-456789ABCDEF";
			RecordingTelemetry telemetry = new RecordingTelemetry();
			bool registered = true;
			int stateWrites = 0;
			int runnerCalls = 0;
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				stateWriter: (_, _, _) => Interlocked.Increment(ref stateWrites) == 1
					? Task.CompletedTask
					: Task.FromException(new UnauthorizedAccessException("terminal state cannot be written")),
				msiCommandRunner: (_, _, _) =>
				{
					Interlocked.Increment(ref runnerCalls);
					registered = !processStarted;
					return Task.FromResult(new MsiProcessResult(processStarted, processStarted, cancelled, exitCode, null));
				},
				msiProductRegistrationQuery: _ => registered,
				isWindows: () => true);
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig());
			DirectoryReference.CreateDirectory(current.Dir!);
			catalog.SetMarketplaceTools(new[] { new MarketplaceTool(new ToolId("cancelled-msi-state-failure"), "Cancelled MSI", "Cancelled MSI", ProductCode, null, null, current) });
			catalog.UpdateMainThread();

			Assert.Single(((IToolCatalog)catalog).Items).Uninstall();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UninstallCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
			Assert.Equal("deploymentApplication", telemetryEvent.Properties["failureStage"]);
			Assert.Equal("msi", telemetryEvent.Properties["installKind"]);
			if (exitCode.HasValue)
			{
				Assert.Equal(exitCode.Value, telemetryEvent.Properties["exitCode"]);
			}
			else
			{
				Assert.False(telemetryEvent.Properties.ContainsKey("exitCode"));
			}
			Assert.Equal(1, runnerCalls);
			Assert.Equal(2, stateWrites);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted);
		}

		[Fact]
		public async Task MsiUpdateIntentFailureDoesNotReuseSuccessfulPrerequisiteUninstallExitCode()
		{
			const string ProductCode = "01234567-89AB-CDEF-0123-456789ABCDEF";
			RecordingTelemetry telemetry = new RecordingTelemetry();
			bool registered = true;
			int runnerCalls = 0;
			int stateWrites = 0;
			int cleanupRequests = 0;
			MsiPackageIdentityReader identityReader = (FileReference _, out MsiPackageIdentityInfo? identity) =>
			{
				identity = new MsiPackageIdentityInfo(ProductCode, null, "2.0");
				return true;
			};
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				requestCleanup: () => Interlocked.Increment(ref cleanupRequests),
				stateWriter: (_, _, _) => Interlocked.Increment(ref stateWrites) == 2
					? Task.FromException(new IOException("new install intent cannot be written"))
					: Task.CompletedTask,
				msiCommandRunner: (_, _, _) =>
				{
					Interlocked.Increment(ref runnerCalls);
					registered = false;
					return Task.FromResult(new MsiProcessResult(true, true, false, 0, null));
				},
				msiProductRegistrationQuery: _ => registered,
				isWindows: () => true,
				msiPackageIdentityReader: identityReader);
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig());
			DirectoryReference.CreateDirectory(current.Dir!);
			MarketplaceToolDeployment latest = MakeHashedDeployment(directory => File.WriteAllBytes(Path.Combine(directory.FullName, "installer.msi"), Array.Empty<byte>()));
			catalog.SetMarketplaceTools(new[] { new MarketplaceTool(new ToolId("new-msi-intent-failure"), "New MSI Intent Failure", "New MSI Intent Failure", ProductCode, latest, null, current) });
			catalog.UpdateMainThread();

			Assert.Single(((IToolCatalog)catalog).Items).Install();
			ToolboxTelemetryEvent telemetryEvent = await telemetry.UpdateCompleted.WaitAsync(TimeSpan.FromSeconds(30.0));

			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("io", telemetryEvent.Properties["errorKind"]);
			Assert.Equal("statePersistence", telemetryEvent.Properties["failureStage"]);
			Assert.Equal("msi", telemetryEvent.Properties["installKind"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("exitCode"));
			Assert.Equal(1, runnerCalls);
			Assert.Equal(3, stateWrites);
			Assert.Equal(0, cleanupRequests);
			Assert.Single(telemetry.Events, x => x.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted);
		}

		[Theory]
		[InlineData(true, false, "none", 1)]
		[InlineData(false, false, "unknown", 2)]
		[InlineData(false, true, "timeout", 2)]
		public async Task WorkspaceDiscoveryTelemetryDistinguishesFreshResultsFromCachedFallback(bool complete, bool timedOut, string errorKind, int returnedCount)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ProjectContext cached = MakeTelemetryContext("cached-private-workspace");
			ProjectContext discovered = MakeTelemetryContext("discovered-private-workspace");
			FileReference cacheFile = FileReference.Combine(_tempRoot, "ProjectContexts.json");
			new ProjectContextCache(cacheFile).Save(new ProjectContextSnapshot { Contexts = new[] { cached } }, DateTimeOffset.UtcNow);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ContextProvider provider = new ContextProvider(async token =>
			{
				await release.Task.WaitAsync(token);
				return new ProjectContextDiscoveryResult(new[] { discovered }, complete) { TimedOut = timedOut };
			});
			await using ProjectContextService service = new ProjectContextService(new[] { provider }, NullLogger<ProjectContextService>.Instance, TimeSpan.FromSeconds(5), cacheFile, null, telemetry, CreateBuilder(telemetry));
			await service.GetSnapshotAsync();

			Task<ProjectContextSnapshot> first = service.RefreshAsync();
			Task<ProjectContextSnapshot> second = service.RefreshAsync();
			release.SetResult();
			await Task.WhenAll(first, second).WaitAsync(TimeSpan.FromSeconds(5));

			ToolboxTelemetryEvent measurement = Assert.Single(telemetry.Events, item => item.EventName == ToolboxTelemetryEventNames.WorkspaceDiscoveryCompleted);
			Assert.Equal(complete, measurement.Properties["success"]);
			Assert.Equal(complete, measurement.Properties["isAuthoritative"]);
			Assert.Equal(errorKind, measurement.Properties["errorKind"]);
			Assert.Equal(1, measurement.Properties["providerCount"]);
			Assert.Equal(timedOut ? 1 : 0, measurement.Properties["timedOutProviderCount"]);
			Assert.Equal(1, measurement.Properties["discoveredContextCount"]);
			Assert.Equal(returnedCount, measurement.Properties["returnedContextCount"]);
			Assert.Equal(returnedCount, measurement.Properties["availableContextCount"]);
			Assert.Equal(!complete, measurement.Properties["usedCachedResult"]);
			Assert.True(Assert.IsType<long>(measurement.Properties["durationMs"]) >= 0);
			string payload = JsonSerializer.Serialize(measurement);
			Assert.DoesNotContain("private-workspace", payload);
			Assert.DoesNotContain("private-project", payload);
		}

		[Fact]
		public async Task WorkspaceDiscoveryRetryReportsOriginalTaskTimeout()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int attempts = 0;
			ContextProvider provider = new ContextProvider(async token =>
			{
				Interlocked.Increment(ref attempts);
				await release.Task;
				token.ThrowIfCancellationRequested();
				return new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), true);
			});
			await using ProjectContextService service = new ProjectContextService(new[] { provider }, NullLogger<ProjectContextService>.Instance, TimeSpan.FromSeconds(1), null, null, telemetry, CreateBuilder(telemetry));
			try
			{
				ProjectContextSnapshot first = await service.RefreshAsync().WaitAsync(TimeSpan.FromSeconds(5));
				Assert.False(first.IsComplete);

				Task<ProjectContextSnapshot> retry = service.RefreshAsync();
				Assert.Equal(1, attempts);
				release.TrySetResult();
				ProjectContextSnapshot second = await retry.WaitAsync(TimeSpan.FromSeconds(5));

				Assert.False(second.IsComplete);
				Assert.Contains("timed out", Assert.Single(second.Statuses).Message);
				Assert.Equal(1, attempts);
				ToolboxTelemetryEvent[] measurements = telemetry.Events.Where(item => item.EventName == ToolboxTelemetryEventNames.WorkspaceDiscoveryCompleted).ToArray();
				Assert.Equal(2, measurements.Length);
				Assert.Equal("timeout", measurements[1].Properties["errorKind"]);
				Assert.Equal(1, measurements[1].Properties["timedOutProviderCount"]);
			}
			finally
			{
				release.TrySetResult();
			}
		}

		[Theory]
		[InlineData(false, "timeout", 1)]
		[InlineData(true, "cancelled", 0)]
		public async Task WorkspaceDiscoveryTelemetrySeparatesProviderBudgetFromShutdown(bool shutdown, string errorKind, int timeoutCount)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ContextProvider provider = new ContextProvider(async token =>
			{
				started.SetResult();
				await Task.Delay(Timeout.Infinite, token);
				return new ProjectContextDiscoveryResult(Array.Empty<ProjectContext>(), true);
			});
			await using ProjectContextService service = new ProjectContextService(new[] { provider }, NullLogger<ProjectContextService>.Instance, shutdown ? TimeSpan.FromSeconds(5) : TimeSpan.FromMilliseconds(100), null, null, telemetry, CreateBuilder(telemetry));

			Task<ProjectContextSnapshot> refresh = service.RefreshAsync();
			if (shutdown)
			{
				await started.Task.WaitAsync(TimeSpan.FromSeconds(5));
				await service.StopAsync().WaitAsync(TimeSpan.FromSeconds(5));
			}
			await refresh.WaitAsync(TimeSpan.FromSeconds(5));

			ToolboxTelemetryEvent measurement = Assert.Single(telemetry.Events);
			Assert.Equal(ToolboxTelemetryEventNames.WorkspaceDiscoveryCompleted, measurement.EventName);
			Assert.Equal(false, measurement.Properties["success"]);
			Assert.Equal(errorKind, measurement.Properties["errorKind"]);
			Assert.Equal(timeoutCount, measurement.Properties["timedOutProviderCount"]);
			Assert.Equal(0, measurement.Properties["returnedContextCount"]);
		}

		[Theory]
		[InlineData("fresh", true)]
		[InlineData("stale", true)]
		[InlineData("missing", false)]
		[InlineData("invalid", false)]
		public async Task WorkspaceCacheTelemetryReportsReadOutcome(string reason, bool loaded)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry();
			FileReference cacheFile = FileReference.Combine(_tempRoot, "ProjectContexts.json");
			if (loaded)
			{
				new ProjectContextCache(cacheFile).Save(new ProjectContextSnapshot { Contexts = new[] { MakeTelemetryContext("cached-private-workspace") } }, DateTimeOffset.UtcNow.AddDays(reason == "stale" ? -2 : 0));
			}
			else if (reason == "invalid")
			{
				DirectoryReference.CreateDirectory(_tempRoot);
				FileReference.WriteAllText(cacheFile, "invalid-private-cache");
			}
			await using ProjectContextService service = new ProjectContextService(Array.Empty<IProjectContextProvider>(), NullLogger<ProjectContextService>.Instance, TimeSpan.FromSeconds(5), cacheFile, null, telemetry, CreateBuilder(telemetry));

			await service.GetSnapshotAsync();

			ToolboxTelemetryEvent measurement = Assert.Single(telemetry.Events);
			Assert.Equal(ToolboxTelemetryEventNames.WorkspaceCacheLoadCompleted, measurement.EventName);
			Assert.Equal(loaded, measurement.Properties["success"]);
			Assert.Equal(reason == "invalid" ? "failed" : reason, measurement.Properties["reason"]);
			Assert.Equal(loaded ? 1 : 0, measurement.Properties["returnedContextCount"]);
			Assert.DoesNotContain("private", JsonSerializer.Serialize(measurement));
		}

		[Theory]
		[InlineData("none", false)]
		[InlineData("cancelled", false)]
		[InlineData("unknown", false)]
		[InlineData("none", true)]
		[InlineData("cancelled", true)]
		public async Task WorkspaceProfileTelemetryPreservesGenerationOutcomeAndPrivacy(string errorKind, bool telemetryFails)
		{
			RecordingTelemetry telemetry = new RecordingTelemetry { ThrowOnRecord = telemetryFails };
			ProjectContext context = MakeTelemetryContext("generated-private-workspace");
			ContextProvider provider = new ContextProvider(_ => Task.FromResult(new ProjectContextDiscoveryResult(new[] { context }, true)));
			await using ProjectContextService service = new ProjectContextService(new[] { provider }, NullLogger<ProjectContextService>.Instance, TimeSpan.FromSeconds(5));
			IWorkspaceProfileGenerator generator = errorKind == "none" ? new WorkspaceProfileGenerator() : new FailingWorkspaceProfileGenerator(errorKind == "cancelled" ? new OperationCanceledException() : new Exception("private-failure"));
			await using ToolCatalog catalog = new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry, CreateBuilder(telemetry), NullToolLaunchSettingsService.Instance, service, generator, _configFile, _toolsDir);
			IToolCatalogItem item = AddInstalledTool(catalog, "workspace-tool", new ToolConfig
			{
				RunCommand = new ToolCommand
				{
					WorkspaceTool = true,
					Name = "$(DisplayName)",
					FileName = "LauncherTool.exe",
					Arguments = new List<string> { "$(ProjectFile)" }
				}
			});

			if (errorKind == "cancelled")
			{
				await Assert.ThrowsAsync<OperationCanceledException>(() => catalog.RefreshWorkspaceProfilesAsync(CancellationToken.None));
			}
			else
			{
				await catalog.RefreshWorkspaceProfilesAsync(CancellationToken.None);
			}
			catalog.UpdateMainThread();

			Assert.Equal(errorKind == "none" ? 1 : 0, Assert.IsAssignableFrom<IToolProfileCatalogItem>(item).GetProfiles().Count);
			if (telemetryFails)
			{
				Assert.Empty(telemetry.Events);
			}
			else
			{
				ToolboxTelemetryEvent measurement = Assert.Single(telemetry.Events, entry => entry.EventName == ToolboxTelemetryEventNames.WorkspaceProfilesGenerated && Equals(entry.Properties["stage"], "discovered"));
				Assert.Equal(errorKind == "none", measurement.Properties["success"]);
				Assert.Equal(errorKind, measurement.Properties["errorKind"]);
				Assert.Equal(true, measurement.Properties["isAuthoritative"]);
				Assert.Equal(1, measurement.Properties["returnedContextCount"]);
				Assert.Equal(errorKind == "none" ? 1 : 0, measurement.Properties["returnedProfileCount"]);
				Assert.DoesNotContain("private", JsonSerializer.Serialize(measurement));
			}
		}

		sealed class FailingWorkspaceProfileGenerator(Exception exception) : IWorkspaceProfileGenerator
		{
			public IReadOnlyList<WorkspaceToolProfile> GenerateProfiles(ToolCommand template, IReadOnlyList<ProjectContext> contexts) => throw exception;
		}

		[Fact]
		public async Task WorkspaceTelemetryFailureDoesNotBlockDiscovery()
		{
			RecordingTelemetry telemetry = new RecordingTelemetry { ThrowOnRecord = true };
			ContextProvider provider = new ContextProvider(_ => Task.FromResult(new ProjectContextDiscoveryResult(new[] { MakeTelemetryContext("private-workspace") }, true)));
			await using ProjectContextService service = new ProjectContextService(new[] { provider }, NullLogger<ProjectContextService>.Instance, TimeSpan.FromSeconds(5), null, null, telemetry, CreateBuilder(telemetry));

			ProjectContextSnapshot snapshot = await service.RefreshAsync().WaitAsync(TimeSpan.FromSeconds(5));

			Assert.True(snapshot.IsComplete);
			Assert.Single(snapshot.Contexts);
		}

		ProjectContext MakeTelemetryContext(string workspaceKey)
		{
			string root = Path.Combine(_tempRoot.FullName, workspaceKey);
			Directory.CreateDirectory(root);
			string projectFile = Path.Combine(root, "private-project.uproject");
			File.WriteAllText(projectFile, String.Empty);
			SourceWorkspaceId workspaceId = new SourceWorkspaceId { ProviderId = "private-provider", WorkspaceKey = workspaceKey };
			Dictionary<string, string> properties = new Dictionary<string, string>
			{
				["DisplayName"] = workspaceKey,
				["ProjectFile"] = projectFile,
				["BranchDir"] = root,
			};
			return new ProjectContext
			{
				Id = new ProjectContextId { WorkspaceId = workspaceId, ProjectPath = Path.GetFileName(projectFile) },
				Workspace = new SourceWorkspace { Id = workspaceId, RootDirectory = root, DisplayName = workspaceKey, Properties = properties },
				ProjectFile = projectFile,
				Availability = ProjectContextAvailability.Available,
				Properties = properties
			};
		}

		sealed class ContextProvider(Func<CancellationToken, Task<ProjectContextDiscoveryResult>> discover) : IProjectContextProvider
		{
			public string ProviderId => "private-provider";
			public Task<ProjectContextDiscoveryResult> DiscoverAsync(CancellationToken cancellationToken) => discover(cancellationToken);
		}

		IToolCatalogItem AddInstalledTool(ToolCatalog catalog, string toolName, ToolConfig config)
		{
			ToolId toolId = new ToolId(toolName);
			CurrentToolDeploymentInfo current = MakeCurrent(config);
			Directory.CreateDirectory(current.Dir!.FullName);
			catalog.SetMarketplaceTools(new[] { MakeTool(toolId, toolName, current: current) });
			catalog.UpdateMainThread();
			return ((IToolCatalog)catalog).Items.Single(item => item.Id == toolId);
		}

		static ToolboxTelemetryEventBuilder CreateBuilder(RecordingTelemetry telemetry)
		{
			return new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal", () => new DateTimeOffset(2026, 5, 28, 1, 2, 3, TimeSpan.Zero));
		}

		static MarketplaceTool MakeTool(ToolId id, string name, CurrentToolDeploymentInfo? current = null, MarketplaceToolDeployment? latest = null, ToolSourceInfo? source = null)
		{
			return new MarketplaceTool(
				id,
				name,
				$"{name} desc",
				MsiProductId: null,
				LatestDeployment: latest,
				Source: source,
				CurrentDeployment: current,
				DependencyIds: null);
		}

		// Like every production source, the extraction also reports each MSI's hash so the catalog can check it before msiexec runs.
		static MarketplaceToolDeployment MakeHashedDeployment(Action<DirectoryInfo> extract)
			=> new MarketplaceToolDeployment(new ToolDeploymentId(BinaryId.Parse("000000000000000000000002")), "2.0")
			{
				ExtractAsync = (_, _) => throw new InvalidOperationException("Toolbox must use the hashed extraction when the source provides it."),
				ExtractWithMsiHashesAsync = (directory, cancellationToken) =>
				{
					extract(directory);
					return MsiPackageHashes.ComputeAsync(directory, cancellationToken);
				},
			};

		CurrentToolDeploymentInfo MakeCurrent(ToolConfig config)
		{
			return new CurrentToolDeploymentInfo(
				new ToolDeploymentId(BinaryId.Parse("000000000000000000000001")),
				"1.0",
				DirectoryReference.Combine(_tempRoot, "Launch"),
				config);
		}

		[Fact]
		public void LaunchFixtureDirectoryIsScopedToTemporaryRootAndDisposeIsIdempotent()
		{
			CurrentToolDeploymentInfo current = MakeCurrent(new ToolConfig());

			Assert.True(current.Dir!.IsUnderDirectory(_tempRoot));
			Directory.CreateDirectory(current.Dir.FullName);
			Dispose();
			Assert.False(DirectoryReference.Exists(current.Dir));
			Dispose();
		}

		sealed class RecordingTelemetry : IToolboxTelemetry
		{
			readonly object _lockObject = new object();
			readonly TaskCompletionSource<ToolboxTelemetryEvent> _uninstallCompleted = new TaskCompletionSource<ToolboxTelemetryEvent>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<ToolboxTelemetryEvent> _updateCompleted = new TaskCompletionSource<ToolboxTelemetryEvent>(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<ToolboxTelemetryEvent> _installCompleted = new TaskCompletionSource<ToolboxTelemetryEvent>(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool ThrowOnRecord { get; init; }
			public string SessionId { get; } = "session-1";
			public List<ToolboxTelemetryEvent> Events { get; } = new List<ToolboxTelemetryEvent>();
			public int FlushCount { get; private set; }
			public Task<ToolboxTelemetryEvent> UninstallCompleted => _uninstallCompleted.Task;
			public Task<ToolboxTelemetryEvent> UpdateCompleted => _updateCompleted.Task;
			public Task<ToolboxTelemetryEvent> InstallCompleted => _installCompleted.Task;

			public void Record(ToolboxTelemetryEvent telemetryEvent)
			{
				if (ThrowOnRecord)
				{
					throw new IOException("Telemetry unavailable");
				}
				lock (_lockObject)
				{
					Events.Add(telemetryEvent);
					if (telemetryEvent.EventName == ToolboxTelemetryEventNames.ToolInstallCompleted)
					{
						_installCompleted.TrySetResult(telemetryEvent);
					}
					if (telemetryEvent.EventName == ToolboxTelemetryEventNames.ToolUninstallCompleted)
					{
						_uninstallCompleted.TrySetResult(telemetryEvent);
					}
					if (telemetryEvent.EventName == ToolboxTelemetryEventNames.ToolUpdateCompleted)
					{
						_updateCompleted.TrySetResult(telemetryEvent);
					}
				}
			}

			public Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken)
			{
				lock (_lockObject)
				{
					FlushCount++;
				}
				return Task.CompletedTask;
			}

			public ValueTask DisposeAsync()
			{
				return ValueTask.CompletedTask;
			}
		}

		sealed class StaticMarketplace : IToolMarketplace
		{
			readonly IReadOnlyList<MarketplaceTool> _tools;
			int _getToolsCallCount;

			public StaticMarketplace(IReadOnlyList<MarketplaceTool> tools, bool isConfigured = true)
			{
				_tools = tools;
				IsConfigured = isConfigured;
			}

#pragma warning disable CS0067 // Required by IToolMarketplace; tests drive GetToolsAsync through ToolCatalog.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public bool IsConfigured { get; }
			public int GetToolsCallCount => Volatile.Read(ref _getToolsCallCount);

			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
			{
				Interlocked.Increment(ref _getToolsCallCount);
				return Task.FromResult(_tools);
			}
		}

		sealed class ThrowingMarketplace : IToolMarketplace
		{
			readonly Exception _exception;

			public ThrowingMarketplace(Exception exception)
			{
				_exception = exception;
			}

#pragma warning disable CS0067 // Required by IToolMarketplace; tests drive GetToolsAsync through ToolCatalog.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public bool IsConfigured => true;

			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
			{
				throw _exception;
			}
		}

		sealed class BackendFailureUgsInterop(string backend) : UnrealGameSyncInterop(NullLogger<UnrealGameSyncInterop>.Instance)
		{
			internal override Task<(int ExitCode, string Output, string ErrorOutput)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
			{
				cancellationToken.ThrowIfCancellationRequested();
				return Task.FromResult((0, $"Error while polling {backend} for available tools: unavailable\nAvailable Tools:\n", String.Empty));
			}
		}

		sealed class NamedMarketplace : IToolMarketplace, IToolMarketplaceSource, IToolMarketplaceRefreshState
		{
			readonly IReadOnlyList<MarketplaceTool> _tools;

			public NamedMarketplace(ToolSourceInfo source, bool isAuthoritative, IReadOnlyList<MarketplaceTool>? tools = null)
			{
				Source = source;
				LastRefreshWasAuthoritative = isAuthoritative;
				_tools = tools ?? Array.Empty<MarketplaceTool>();
			}

#pragma warning disable CS0067 // Required by IToolMarketplace. Tests directly drive GetToolsAsync.
			public event Action? OnStateChanged;
#pragma warning restore CS0067

			public bool IsConfigured => true;
			public bool LastRefreshWasAuthoritative { get; }
			public ToolSourceInfo Source { get; }

			public Task<IReadOnlyList<MarketplaceTool>> GetToolsAsync(CancellationToken cancellationToken)
			{
				return Task.FromResult(_tools);
			}
		}

		sealed class FixedExitProcessRunner : IProcessRunner
		{
			readonly int _exitCode;

			public int StartCount { get; private set; }

			public FixedExitProcessRunner(int exitCode)
			{
				_exitCode = exitCode;
			}

			public void Start(ILaunchBlock launch)
			{
				throw new NotSupportedException();
			}

			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				StartCount++;
				return new FixedExitProcessHandle(_exitCode);
			}
		}

		sealed class FixedExitProcessHandle : IAwaitableProcessHandle
		{
			readonly int _exitCode;

			public FixedExitProcessHandle(int exitCode)
			{
				_exitCode = exitCode;
			}

			public Task<int> WaitForExitAsync(CancellationToken cancellationToken)
			{
				return Task.FromResult(_exitCode);
			}

			public ValueTask DisposeAsync()
			{
				return ValueTask.CompletedTask;
			}
		}
	}
}
