// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		ToolCatalog CreatePostInstallationCatalog(IProcessRunner? runner = null, CatalogStateWriter? writer = null,
			Action<string, IReadOnlyDictionary<string, ToolLauncher>?>? prepare = null,
			Action<string, IReadOnlyDictionary<string, ToolLauncher>?>? complete = null, Action<string>? remove = null,
			Action? requestCleanup = null, IToolboxTelemetry? telemetry = null)
		{
			telemetry ??= new NullToolboxTelemetry("post-install-test");
			return new ToolCatalog(Array.Empty<IToolMarketplace>(), NullLogger<ToolCatalog>.Instance, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"), NullToolLaunchSettingsService.Instance,
				null, null, _configFile, _toolsDir, requestCleanup: requestCleanup ?? (() => { }), stateWriter: writer,
				processRunner: runner ?? new RecordingProcessRunner(), prepareLaunchRegistration: prepare ?? ((_, _) => { }),
				completeLaunchRegistration: complete ?? ((_, _) => { }), removeLaunchRegistration: remove ?? (_ => { }));
		}

		static void WritePostInstallationPackage(DirectoryInfo directory, bool postInstall = true, bool legacy = false)
		{
			ToolCommand command = new ToolCommand { FileName = "app.exe" };
			ToolConfig config = new ToolConfig
			{
				RunCommand = command,
				Launchers = legacy ? null : new Dictionary<string, ToolLauncher> { ["app"] = new ToolLauncher { Command = command } },
				PostInstallCommand = !legacy && postInstall ? new ToolCommand { FileName = "finalize.exe" } : null,
				UninstallCommand = legacy ? new ToolCommand { FileName = "old-uninstall.exe" } : null,
			};
			File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
			File.WriteAllText(Path.Combine(directory.FullName, "app.exe"), "inert test fixture");
		}

		sealed class PostInstallationProcessRunner : IProcessRunner
		{
			public int Starts { get; private set; }
			public List<IAwaitableLaunchBlock> Launches { get; } = new List<IAwaitableLaunchBlock>();
			public Func<IAwaitableProcessHandle> OnStart { get; set; } = () => new CompletedProcessHandle();
			public void Start(ILaunchBlock launch) => throw new NotSupportedException();
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				Starts++;
				Launches.Add(launch);
				return OnStart();
			}
		}

		JsonElement ReadPostInstallationState()
		{
			using JsonDocument document = JsonDocument.Parse(File.ReadAllText(_configFile.FullName));
			return document.RootElement.GetProperty("items")[0].Clone();
		}

		[Fact]
		public async Task PostInstallationFailureRetainsDurableCurrentAndRetriesWithoutExtractionAfterRestart()
		{
			ToolId id = new ToolId("post-install-retry");
			int extractions = 0;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory =>
			{
				extractions++;
				WritePostInstallationPackage(directory);
			});
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner();
			TaskCompletionSource waitStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<int> exit = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			runner.OnStart = () =>
			{
				JsonElement persisted = ReadPostInstallationState();
				Assert.Equal(deployment.Id.ToString(), persisted.GetProperty("current").GetProperty("id").GetString());
				Assert.True(persisted.GetProperty("postInstallPending").GetBoolean());
				Assert.Equal(deployment.Id.ToString(), ToolLaunchResolver.Resolve(_configFile.FullName, _toolsDir.FullName, id.ToString(), "app").DeploymentId);
				Assert.Null(ToolLaunchLease.TryAcquireMutation(_configFile.Directory.FullName, id.ToString()));
				return new ControlledProcessHandle(waitStarted, exit);
			};
			await using (ToolCatalog catalog = CreatePostInstallationCatalog(runner))
			{
				catalog.AutoUpdate = false;
				ApplyAndFlush(catalog, MakeTool(id, "Post install retry", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
				IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
				await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
				await waitStarted.Task.WaitAsync(TimeSpan.FromSeconds(30));
				exit.TrySetResult(7);
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.Equal(deployment.Id, item.Current?.Id);
				Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				Assert.True(item.TryGetOperationDeployment(out _));
				Assert.True(catalog.CleanupOnce());
				Assert.True(Directory.Exists(item.Current!.Dir!.FullName));
				using ToolsWindowItemViewModel failed = new ToolsWindowItemViewModel(item, catalog);
				Assert.Equal("Retry", failed.StatusText);
				await failed.StatusBadgeCommandAsync();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.Equal(deployment.Id, item.Current?.Id);
				Assert.True(item.Pending?.Failed);
				Assert.Equal(2, runner.Starts);
			}
			runner.OnStart = () => new CompletedProcessHandle();
			await using ToolCatalog restarted = CreatePostInstallationCatalog(runner);
			restarted.UpdateMainThread();
			IToolCatalogItem restored = Assert.Single(((IToolCatalog)restarted).Items);
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(restored.Pending).Failed);
			Assert.True(restored.IsInstallReady);
			Assert.True(restored.TryGetOperationDeployment(out _));
			restarted.AutoUpdate = true;
			MarketplaceToolDeployment newer = MakeMarketplaceDeployment("0000000000000000000000f9", "9", _ => throw new InvalidOperationException("Pending setup must not be replaced."));
			ApplyAndFlush(restarted, MakeTool(id, "Post install retry", latest: newer, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			Assert.Null(GetDeploymentTaskOrNull(restarted, id));
			using ToolsWindowItemViewModel retry = new ToolsWindowItemViewModel(restored, restarted);
			Assert.Equal("Retry", retry.StatusText);
			await retry.StatusBadgeCommandAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(restarted, id));
			restarted.UpdateMainThread();
			Assert.Null(restored.Pending);
			Assert.Equal(deployment.Id, restored.Current?.Id);
			Assert.Equal(1, extractions);
			Assert.Equal(3, runner.Starts);
			Assert.False(ReadPostInstallationState().TryGetProperty("postInstallPending", out _));
		}

		[Fact]
		public async Task PostInstallationRetrySavingLeavesVisibleFinalizationRetry()
		{
			ToolId id = new ToolId("post-install-save-retry");
			bool failWrite = false;
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner
			{
				OnStart = () => { failWrite = true; return new CompletedProcessHandle(); },
			};
			CatalogStateWriter writer = (file, bytes, token) => failWrite
				? Task.FromException(new IOException("Controlled state write failure"))
				: File.WriteAllBytesAsync(file.FullName, bytes, token);
			await using ToolCatalog catalog = CreatePostInstallationCatalog(runner, writer);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory =>
			{
				WritePostInstallationPackage(directory);
				string manifestFile = Path.Combine(directory.FullName, "Toolbox.json");
				ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(File.ReadAllText(manifestFile), ToolManifestJson.SerializerOptions)!;
				config.InstallCommand = new ToolCommand { FileName = "install.exe" };
				File.WriteAllText(manifestFile, JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
			});
			ApplyAndFlush(catalog, MakeTool(id, "Save then finalize", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.True(item.CanRetrySaving);
			Assert.Equal(1, runner.Starts);
			failWrite = false;
			runner.OnStart = () => new CompletedProcessHandle();
			await item.RetrySavingAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.False(item.CanRetrySaving);
			using ToolsWindowItemViewModel retry = new ToolsWindowItemViewModel(item, catalog);
			Assert.Equal("Retry", retry.StatusText);
			await retry.StatusBadgeCommandAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(deployment.Id, item.Current?.Id);
			Assert.Null(item.Pending);
			Assert.Equal(2, runner.Starts);
			Assert.False(ReadPostInstallationState().TryGetProperty("postInstallPending", out _));
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(false, true)]
		[InlineData(true, false)]
		[InlineData(true, true)]
		public async Task PostInstallationCleanupFailureRetainsCommittedSelectionAndSetupOutcome(bool retrySetup, bool setupSucceeds)
		{
			ToolId id = new ToolId("post-install-cleanup-failure");
			bool failCleanup = false;
			int cleanupRequests = 0;
			bool failSetup = retrySetup || !setupSucceeds;
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner
			{
				OnStart = () => failSetup ? throw new IOException("Controlled setup failure") : new CompletedProcessHandle(),
			};
			CapturingTelemetry telemetry = new CapturingTelemetry("post-install-cleanup");
			await using ToolCatalog catalog = CreatePostInstallationCatalog(runner, requestCleanup: () =>
			{
				cleanupRequests++;
				if (failCleanup)
				{
					throw new IOException("Controlled cleanup request failure");
				}
			}, telemetry: telemetry);
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			MarketplaceToolDeployment first = MakeMarketplaceDeployment("0000000000000000000000c1", "1", directory => WritePostInstallationPackage(directory, legacy: true));
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("0000000000000000000000c2", "2", directory => WritePostInstallationPackage(directory));
			ApplyAndFlush(catalog, MakeTool(id, "Cleanup after setup", latest: first, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			ApplyAndFlush(catalog, MakeTool(id, "Cleanup after setup", latest: next, source: source));
			failCleanup = !retrySetup;
			int requestsBefore = cleanupRequests;
			int completionsBefore = GetCompletionEvents(telemetry).Count;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			if (retrySetup)
			{
				Assert.True(ReadPostInstallationState().GetProperty("postInstallPending").GetBoolean());
				failSetup = !setupSucceeds;
				failCleanup = true;
				requestsBefore = cleanupRequests;
				completionsBefore = GetCompletionEvents(telemetry).Count;
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
			}
			Assert.Equal(requestsBefore + 1, cleanupRequests);
			Assert.Equal(completionsBefore + 1, GetCompletionEvents(telemetry).Count);
			ToolboxTelemetryEvent completion = GetCompletionEvents(telemetry)[^1];
			Assert.Equal(false, completion.Properties["success"]);
			Assert.Equal(setupSucceeds ? "cleanupRequest" : "deploymentApplication", completion.Properties["failureStage"]);
			Assert.Equal(next.Id, item.Current?.Id);
			Assert.Equal(next.Id.ToString(), ToolLaunchResolver.Resolve(_configFile.FullName, _toolsDir.FullName, id.ToString(), "app").DeploymentId);
			Assert.True(item.CanRetrySaving);
			int startsBeforeSaving = runner.Starts;
			failCleanup = false;
			await item.RetrySavingAsync();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.False(item.CanRetrySaving);
			Assert.Equal(startsBeforeSaving, runner.Starts);
			Assert.Equal(next.Id, item.Current?.Id);
			Assert.Equal(!setupSucceeds, ReadPostInstallationState().TryGetProperty("postInstallPending", out _));
			Assert.Equal(!setupSucceeds, item.Pending?.Failed ?? false);
			Assert.True(catalog.CleanupOnce());
			Assert.True(Directory.Exists(item.Current!.Dir!.FullName));
		}

		[Theory]
		[InlineData(false, false)]
		[InlineData(true, false)]
		[InlineData(false, true)]
		public async Task PostInstallationRemovingLastLauncherCompletesRegistrationCleanup(bool emptyDeclaration, bool hasUpdateCommand)
		{
			ToolId id = new ToolId("post-install-remove-launchers");
			int completions = 0;
			IReadOnlyDictionary<string, ToolLauncher>? completedLaunchers = null;
			await using ToolCatalog catalog = CreatePostInstallationCatalog(complete: (_, launchers) =>
			{
				completions++;
				completedLaunchers = launchers;
			});
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			MarketplaceToolDeployment first = MakeMarketplaceDeployment("0000000000000000000000b1", "1", directory => WritePostInstallationPackage(directory, postInstall: false));
			ApplyAndFlush(catalog, MakeTool(id, "Remove launcher declarations", latest: first, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			Assert.Equal(1, completions);
			Assert.NotEmpty(completedLaunchers!);
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("0000000000000000000000b2", "2", directory =>
			{
				ToolConfig config = new ToolConfig
				{
					RunCommand = new ToolCommand { FileName = "app.exe" },
					Launchers = emptyDeclaration ? new Dictionary<string, ToolLauncher>() : null,
					UpdateCommand = hasUpdateCommand ? new ToolCommand { FileName = "update.exe" } : null,
				};
				File.WriteAllText(Path.Combine(directory.FullName, "Toolbox.json"), JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
				File.WriteAllText(Path.Combine(directory.FullName, "app.exe"), "inert test fixture");
			});
			ApplyAndFlush(catalog, MakeTool(id, "Remove launcher declarations", latest: next, source: source));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(next.Id, item.Current?.Id);
			Assert.Null(item.Pending);
			Assert.Equal(2, completions);
			Assert.Empty(completedLaunchers ?? new Dictionary<string, ToolLauncher>());
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PostInstallationPreactivationFailurePreservesPreviousVersionAndSkipsOldUninstall(bool failWrite)
		{
			ToolId id = new ToolId("post-install-preparation");
			bool fail = false;
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner();
			CatalogStateWriter writer = (file, bytes, token) => fail && failWrite
				? Task.FromException(new IOException("Controlled persistence failure")) : File.WriteAllBytesAsync(file.FullName, bytes, token);
			await using ToolCatalog catalog = CreatePostInstallationCatalog(runner, writer,
				prepare: (_, _) => { if (fail && !failWrite) { throw new IOException("Controlled registration failure"); } });
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			MarketplaceToolDeployment first = MakeMarketplaceDeployment("0000000000000000000000d1", "1", directory => WritePostInstallationPackage(directory, legacy: true));
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("0000000000000000000000d2", "2", directory => WritePostInstallationPackage(directory));
			ApplyAndFlush(catalog, MakeTool(id, "Preparation failure", latest: first, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			ApplyAndFlush(catalog, MakeTool(id, "Preparation failure", latest: next, source: source));
			fail = true;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(first.Id, item.Current?.Id);
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.True(item.TryGetOperationDeployment(out _));
			Assert.Equal(0, runner.Starts);
			Assert.True(catalog.CleanupOnce());
			Assert.True(Directory.Exists(item.Current!.Dir!.FullName));
			Assert.Equal(first.Id.ToString(), ReadPostInstallationState().GetProperty("current").GetProperty("id").GetString());
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PostInstallationRegistrationFailuresDoNotRunOrRepeatLifecycleCommands(bool updateInPlace)
		{
			ToolId id = new ToolId("post-install-lifecycle-registration");
			int extractions = 0;
			MarketplaceToolDeployment first = MakeMarketplaceDeployment("0000000000000000000000d3", "1", directory => WritePostInstallationPackage(directory, legacy: true));
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("0000000000000000000000d4", "2", directory =>
			{
				extractions++;
				WritePostInstallationPackage(directory, postInstall: false);
				string manifestFile = Path.Combine(directory.FullName, "Toolbox.json");
				ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(File.ReadAllText(manifestFile), ToolManifestJson.SerializerOptions)!;
				config.InstallCommand = new ToolCommand { FileName = "install.exe" };
				config.UpdateCommand = updateInPlace ? new ToolCommand { FileName = "update.exe" } : null;
				config.Launchers!["app"].CommandAlias = "app";
				File.WriteAllText(manifestFile, JsonSerializer.Serialize(config, ToolManifestJson.SerializerOptions));
			});
			bool failPreparation = true;
			bool failCompletion = true;
			bool registrationPresent = false;
			bool registrationMissingAtCompletion = false;
			string? durableCurrentAtCompletion = null;
			int completions = 0;
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner
			{
				OnStart = () =>
				{
					registrationPresent = false;
					return new CompletedProcessHandle();
				},
			};
			await using ToolCatalog catalog = CreatePostInstallationCatalog(runner,
				prepare: (_, _) =>
				{
					if (failPreparation)
					{
						throw new IOException("A launcher entry already exists and has been changed.");
					}
					registrationPresent = true;
				},
				complete: (_, _) =>
				{
					completions++;
					durableCurrentAtCompletion = ReadPostInstallationState().GetProperty("current").GetProperty("id").GetString();
					if (failCompletion)
					{
						registrationMissingAtCompletion = !registrationPresent;
						throw new IOException("Controlled registration restoration failure");
					}
					registrationPresent = true;
				});
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			ApplyAndFlush(catalog, MakeTool(id, "Lifecycle registration", latest: first, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			ApplyAndFlush(catalog, MakeTool(id, "Lifecycle registration", latest: next, source: source));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(first.Id, item.Current?.Id);
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.Equal(first.Id.ToString(), ReadPostInstallationState().GetProperty("current").GetProperty("id").GetString());
			Assert.Empty(runner.Launches);
			Assert.Equal(0, completions);
			failPreparation = false;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			string[] expectedCommands = updateInPlace ? new[] { "update.exe" } : new[] { "old-uninstall.exe", "install.exe" };
			Assert.Equal(expectedCommands, runner.Launches.ConvertAll(launch => Path.GetFileName(Assert.IsType<CapturedLaunch>(launch).Executable)));
			Assert.Equal(next.Id, item.Current?.Id);
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.True(ReadPostInstallationState().GetProperty("postInstallPending").GetBoolean());
			Assert.Equal(next.Id.ToString(), durableCurrentAtCompletion);
			Assert.True(registrationMissingAtCompletion);
			Assert.True(registrationPresent);
			Assert.Equal(1, completions);
			Assert.Equal(2, extractions);
			failCompletion = false;
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(expectedCommands, runner.Launches.ConvertAll(launch => Path.GetFileName(Assert.IsType<CapturedLaunch>(launch).Executable)));
			Assert.Equal(next.Id, item.Current?.Id);
			Assert.Null(item.Pending);
			Assert.True(registrationPresent);
			Assert.Equal(2, completions);
			Assert.Equal(2, extractions);
			Assert.False(ReadPostInstallationState().TryGetProperty("postInstallPending", out _));
		}

		[Fact]
		public async Task PostInstallationCompletionWriteFailureRetainsRunnableCurrentAndRetryMarker()
		{
			ToolId id = new ToolId("post-install-completion-write");
			bool failWrite = false;
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner();
			runner.OnStart = () => { failWrite = true; return new CompletedProcessHandle(); };
			CatalogStateWriter writer = (file, bytes, token) => failWrite
				? Task.FromException(new IOException("Controlled completion write failure")) : File.WriteAllBytesAsync(file.FullName, bytes, token);
			await using ToolCatalog catalog = CreatePostInstallationCatalog(runner, writer);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory => WritePostInstallationPackage(directory));
			ApplyAndFlush(catalog, MakeTool(id, "Completion write failure", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(deployment.Id, item.Current?.Id);
			Assert.True(item.TryGetOperationDeployment(out _));
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.True(ReadPostInstallationState().GetProperty("postInstallPending").GetBoolean());
			Assert.True(catalog.CleanupOnce());
		}

		[Fact]
		public async Task PostInstallationCancellationBeforeActionRetainsActivatedPackage()
		{
			ToolId id = new ToolId("post-install-cancel");
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner();
			ToolCatalog? running = null;
			await using ToolCatalog catalog = CreatePostInstallationCatalog(runner, prepare: (_, _) =>
				Assert.IsType<ToolCatalog.DeploymentTask>(GetDeploymentTask(running!, id)).Cancel());
			running = catalog;
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory => WritePostInstallationPackage(directory));
			ApplyAndFlush(catalog, MakeTool(id, "Cancelled finalization", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(0, runner.Starts);
			Assert.Equal(deployment.Id, item.Current?.Id);
			Assert.True(item.TryGetOperationDeployment(out _));
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			Assert.True(ReadPostInstallationState().GetProperty("postInstallPending").GetBoolean());
		}

		[Fact]
		public async Task PostInstallationManagedLaunchLeasePreventsUpdateAndCleanupUntilExit()
		{
			ToolId id = new ToolId("post-install-launch-lease");
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner();
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource<int> exit = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
			runner.OnStart = () => new ControlledProcessHandle(started, exit);
			await using ToolCatalog catalog = CreatePostInstallationCatalog(runner);
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			MarketplaceToolDeployment first = MakeMarketplaceDeployment("0000000000000000000000e1", "1", directory => WritePostInstallationPackage(directory, legacy: true));
			int extractions = 0;
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("0000000000000000000000e2", "2", directory => { extractions++; WritePostInstallationPackage(directory, postInstall: false); });
			ApplyAndFlush(catalog, MakeTool(id, "Launch lease", latest: first, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			item.Run();
			await started.Task.WaitAsync(TimeSpan.FromSeconds(30));
			try
			{
				Assert.Null(ToolLaunchLease.TryAcquireMutation(_configFile.Directory.FullName, id.ToString()));
				Assert.False(catalog.CleanupOnce());
				LeasedToolLaunch launch = Assert.IsType<LeasedToolLaunch>(Assert.Single(runner.Launches));
				Assert.Equal("app.exe", Path.GetFileName(launch.Command.Executable));
				ApplyAndFlush(catalog, MakeTool(id, "Launch lease", latest: next, source: source));
				item.Install();
				await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
				catalog.UpdateMainThread();
				Assert.Equal(first.Id, item.Current?.Id);
				Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
				Assert.Equal("This tool is in use. Close it and retry.", Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Message);
				Assert.Equal(0, extractions);
			}
			finally
			{
				exit.TrySetResult(0);
			}
			for (int attempt = 0; ; attempt++)
			{
				using IDisposable? mutation = ToolLaunchLease.TryAcquireMutation(_configFile.Directory.FullName, id.ToString());
				if (mutation != null) { break; }
				Assert.True(attempt < 100, "The GUI launch must release the lease after exit.");
				await Task.Delay(10);
			}
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(next.Id, item.Current?.Id);
			Assert.Null(item.Pending);
			Assert.Equal(1, extractions);
			Assert.Equal(1, runner.Starts);
		}

		[Fact]
		public async Task PostInstallationDoesNotExposeCandidateDuringDurableWrite()
		{
			ToolId id = new ToolId("post-install-durable-first");
			TaskCompletionSource saving = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			TaskCompletionSource release = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			bool inspectCandidate = false;
			CatalogStateWriter writer = async (file, bytes, token) =>
			{
				if (inspectCandidate)
				{
					saving.TrySetResult();
					await release.Task;
					throw new IOException("Controlled candidate write failure");
				}
				await File.WriteAllBytesAsync(file.FullName, bytes, token);
			};
			await using ToolCatalog catalog = CreatePostInstallationCatalog(writer: writer, prepare: (_, _) => inspectCandidate = true);
			catalog.AutoUpdate = false;
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory => WritePostInstallationPackage(directory));
			ApplyAndFlush(catalog, MakeTool(id, "Durable first", latest: deployment, source: new ToolSourceInfo(ToolSourceKind.Horde, "Horde")));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await saving.Task.WaitAsync(TimeSpan.FromSeconds(30));
			try
			{
				catalog.UpdateMainThread();
				Assert.Null(item.Current);
				Assert.False(catalog.CleanupOnce());
			}
			finally { release.TrySetResult(); }
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Null(item.Current);
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task PostInstallationForgetMissingPayloadClearsRetryAndOwnedRegistration(bool cleanupRequestFails)
		{
			ToolId id = new ToolId("post-install-forget");
			PostInstallationProcessRunner runner = new PostInstallationProcessRunner { OnStart = () => throw new IOException("Controlled setup failure") };
			int removals = 0;
			bool forgetting = false;
			await using ToolCatalog catalog = CreatePostInstallationCatalog(runner, remove: _ => removals++, requestCleanup: () =>
			{
				if (forgetting && cleanupRequestFails)
				{
					throw new IOException("Controlled cleanup request failure");
				}
			});
			catalog.AutoUpdate = false;
			ToolSourceInfo source = new ToolSourceInfo(ToolSourceKind.Horde, "Horde");
			MarketplaceToolDeployment deployment = MakeMarketplaceDeployment(extract: directory => WritePostInstallationPackage(directory));
			ApplyAndFlush(catalog, MakeTool(id, "Forget setup", latest: deployment, source: source));
			IToolCatalogItem item = Assert.Single(((IToolCatalog)catalog).Items);
			await item.InstallAsync(new ManagedToolInstallRequest(_toolsDir.FullName));
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			CurrentToolDeploymentInfo current = Assert.IsType<CurrentToolDeploymentInfo>(item.Current);
			Assert.True(Assert.IsType<PendingToolDeploymentInfo>(item.Pending).Failed);
			string package = Assert.IsType<DirectoryReference>(current.Dir).FullName;
			File.Delete(Path.Combine(package, "app.exe"));
			File.Delete(Path.Combine(package, "Toolbox.json"));
			Directory.Delete(package);
			Assert.True(item.CanForgetInstallation);
			forgetting = true;
			await item.ForgetInstallationAsync(current);
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			forgetting = false;
			catalog.UpdateMainThread();
			Assert.Null(item.Current);
			Assert.Null(item.Pending);
			Assert.True(catalog.CleanupOnce());
			Assert.Equal(1, removals);
			runner.OnStart = () => new CompletedProcessHandle();
			MarketplaceToolDeployment next = MakeMarketplaceDeployment("0000000000000000000000f2", "2", directory => WritePostInstallationPackage(directory, postInstall: false));
			ApplyAndFlush(catalog, MakeTool(id, "Forget setup", latest: next, source: source));
			item.Install();
			await WaitForDeploymentTaskAsync(GetDeploymentTask(catalog, id));
			catalog.UpdateMainThread();
			Assert.Equal(next.Id, item.Current?.Id);
			Assert.Null(item.Pending);
		}
	}
}
