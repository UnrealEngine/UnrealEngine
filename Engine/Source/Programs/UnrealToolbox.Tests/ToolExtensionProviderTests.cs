// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using Avalonia.Headless.XUnit;
using Avalonia.Media;
using Avalonia.Media.Imaging;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class ToolExtensionProviderTests : IDisposable
	{
		readonly DirectoryReference _tempDir;

		public ToolExtensionProviderTests()
		{
			_tempDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"ToolExtensionProviderTests-{Guid.NewGuid():N}"));
			DirectoryReference.CreateDirectory(_tempDir);
		}

		public void Dispose()
		{
			if (DirectoryReference.Exists(_tempDir))
			{
				DirectoryReference.Delete(_tempDir, true);
			}
		}

		[Fact]
		public async Task ConfiguredProviderInstallsPackageFromToolDirectory()
		{
			FileReference packageFile = FileReference.Combine(_tempDir, "Extensions", "helper.package");
			DirectoryReference.CreateDirectory(packageFile.Directory);
			FileReference.WriteAllBytes(packageFile, Array.Empty<byte>());
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "sample-extension@1.2.3"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakePackageExtension("Extensions/helper.package", profile: "Toolbox");

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(2, processRunner.Calls.Count);
			ProcessCall call = processRunner.Calls[0];
			Assert.Equal("line-host", call.FileName);
			Assert.Equal(new[] { "--install-extension", packageFile.FullName, "--profile", "Toolbox" }, call.Arguments);
			Assert.Equal(new[] { "--list-extensions", "--show-versions", "--profile", "Toolbox" }, processRunner.Calls[1].Arguments);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal(ToolboxTelemetryErrorKind.None, result.ErrorKind);
		}

		[Fact]
		public void ExtensionInstallResultPreservesTwoValuePublicDeconstruction()
		{
			ToolExtensionInstallResult result = new ToolExtensionInstallResult(true, "Installed.") { ExitCode = 0 };
			(bool success, string message) = result;

			Assert.True(success);
			Assert.Equal("Installed.", message);
			Assert.Equal(0, result.ExitCode);
		}

		[AvaloniaFact]
		public void ExtensionActionSuccessRecordsProductionProviderExitCode()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.2.3"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionManager manager = new ToolExtensionManager(new[] { provider }, processRunner,
				new ToolExtensionHostRegistry(new[] { MakeLineHostInfo("https://example.invalid/setup") }));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal");
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(MakeEditorExtension("publisher.extension", "1.2.3"), manager, telemetry, builder);

			viewModel.InstallAsync();

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(ToolboxTelemetryEventNames.ToolExtensionActionCompleted, telemetryEvent.EventName);
			Assert.Equal("installExtension", telemetryEvent.Properties["extensionActionKind"]);
			Assert.Equal(true, telemetryEvent.Properties["success"]);
			Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
			Assert.Equal(0, telemetryEvent.Properties["exitCode"]);
			Assert.True((long)telemetryEvent.Properties["durationMs"]! >= 0);
			Assert.Equal(0, telemetry.FlushCount);
		}

		[AvaloniaFact]
		public void ExtensionActionFailureRecordsProductionProcessExitCodeAndFlushes()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "secret stdout", "https://secret.invalid/path"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionManager manager = new ToolExtensionManager(new[] { provider }, processRunner,
				new ToolExtensionHostRegistry(new[] { MakeLineHostInfo("https://example.invalid/setup") }));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal");
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(MakeEditorExtension("publisher.extension", "1.2.3"), manager, telemetry, builder);

			viewModel.UpdateAsync();

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal("updateExtension", telemetryEvent.Properties["extensionActionKind"]);
			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal("processFailed", telemetryEvent.Properties["errorKind"]);
			Assert.Equal(17, telemetryEvent.Properties["exitCode"]);
			Assert.DoesNotContain(telemetryEvent.Properties.Values, value => value?.ToString()?.Contains("secret", StringComparison.Ordinal) == true);
			Assert.Equal(1, telemetry.FlushCount);
		}

		[AvaloniaTheory]
		[InlineData(false, "uninstallExtension")]
		[InlineData(true, "installHost")]
		public void ExtensionUninstallAndHostSetupRecordTheirActionKinds(bool installHost, string expectedActionKind)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionManager manager = new ToolExtensionManager(new[] { provider }, processRunner,
				new ToolExtensionHostRegistry(new[] { MakeJsonHostInfo("https://example.invalid/setup") }));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal");
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(MakeJsonPluginExtension("sample-plugin", "1.2.3"), manager, telemetry, builder);

			if (installHost)
			{
				viewModel.OpenSetupAsync();
			}
			else
			{
				viewModel.UninstallAsync();
			}

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal(expectedActionKind, telemetryEvent.Properties["extensionActionKind"]);
			Assert.Equal(true, telemetryEvent.Properties["success"]);
			Assert.Equal("none", telemetryEvent.Properties["errorKind"]);
			Assert.Equal(0, telemetryEvent.Properties["exitCode"]);
		}

		[AvaloniaTheory]
		[InlineData(true, "timeout")]
		[InlineData(false, "cancelled")]
		public void ExtensionActionDistinguishesTimeoutFromCancellation(bool timeout, string expectedErrorKind)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner
			{
				Failure = timeout ? new TaskCanceledException("request timed out") : new OperationCanceledException("user cancelled"),
			};
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionManager manager = new ToolExtensionManager(new[] { provider }, processRunner,
				new ToolExtensionHostRegistry(new[] { MakeLineHostInfo("https://example.invalid/setup") }));
			RecordingTelemetry telemetry = new RecordingTelemetry();
			ToolboxTelemetryEventBuilder builder = new ToolboxTelemetryEventBuilder(telemetry.SessionId, "1.2.3", "internal");
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(MakeEditorExtension("publisher.extension", "1.2.3"), manager, telemetry, builder);

			viewModel.ReinstallAsync();

			ToolboxTelemetryEvent telemetryEvent = Assert.Single(telemetry.Events);
			Assert.Equal("reinstallExtension", telemetryEvent.Properties["extensionActionKind"]);
			Assert.Equal(false, telemetryEvent.Properties["success"]);
			Assert.Equal(expectedErrorKind, telemetryEvent.Properties["errorKind"]);
			Assert.False(telemetryEvent.Properties.ContainsKey("exitCode"));
			Assert.Equal(1, telemetry.FlushCount);
		}

		[Fact]
		public async Task ConfiguredProviderReportsNotInstalledWhenExtensionIsMissing()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "other.publisher@1.0.0"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3");

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.NotInstalled, state.Kind);
			Assert.Equal(new[] { "--list-extensions", "--show-versions" }, Assert.Single(processRunner.Calls).Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderReportsInstalledWhenVersionMatches()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.2.3"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3");

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.Installed, state.Kind);
		}

		[Fact]
		public async Task ConfiguredProviderReportsUpdateWhenVersionDiffers()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.2.2"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3");

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.UpdateAvailable, state.Kind);
		}

		[Fact]
		public async Task ConfiguredProviderReportsReinstallWhenSameVersionPackageHashChanged()
		{
			FileReference packageFile = FileReference.Combine(_tempDir, "Extensions", "helper.package");
			DirectoryReference.CreateDirectory(packageFile.Directory);
			FileReference.WriteAllBytes(packageFile, new byte[] { 1, 2, 3 });
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "sample-extension@1.2.3"));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ToolExtensionInfo extension = MakePackageExtension("Extensions/helper.package", version: "1.2.3");
			stateStore.SetRecord(extension, new ToolExtensionInstallRecord
			{
				Version = "1.2.3",
				SourceHash = "old-hash",
				InstalledAtUtc = DateTimeOffset.UtcNow,
			});
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner, stateStore);

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.ReinstallAvailable, state.Kind);
		}

		[Fact]
		public async Task ConfiguredProviderReportsProviderMissingWhenHostCommandDoesNotStart()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.StartFailures.Add("line-host");
			processRunner.StartFailures.Add("cmd.exe");
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3");

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.ProviderMissing, state.Kind);
		}

		[Fact]
		public async Task ConfiguredProviderIncludesStartFailureWhenNoCommandCandidateStarts()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.StartFailures.Add("blocked-host");
			ToolExtensionHostInfo hostInfo = MakeLineHostInfo("https://example.invalid/line-host");
			hostInfo.Adapter!.Commands.Clear();
			hostInfo.Adapter.Commands.Add(new ToolExtensionCommandCandidateDeploySettings
			{
				FileName = "blocked-host",
			});
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3");

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal("Install: host command was not found: missing", result.Message);
			Assert.Equal(ToolboxTelemetryErrorKind.MissingHost, result.ErrorKind);
			Assert.Null(result.ExitCode);
		}

		[Fact]
		public async Task ConfiguredProviderInstallsMarketplaceExtensionWithVersion()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.2.3"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3");

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(2, processRunner.Calls.Count);
			ProcessCall call = processRunner.Calls[0];
			Assert.Equal(new[] { "--install-extension", "publisher.extension@1.2.3" }, call.Arguments);
			Assert.Equal(new[] { "--list-extensions", "--show-versions" }, processRunner.Calls[1].Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderInstallsJsonPluginThroughCommandPipeline()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "Marketplace already registered. Skipping clone."));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.2.3"));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner, stateStore);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(4, processRunner.Calls.Count);
			Assert.Equal("sample-plugin-host", processRunner.Calls[0].FileName);
			Assert.Equal(new[] { "plugin", "marketplace", "add", "https://example.invalid/sample-marketplace.git" }, processRunner.Calls[0].Arguments);
			Assert.Equal("sample-plugin-host", processRunner.Calls[1].FileName);
			Assert.Equal(new[] { "plugin", "marketplace", "update", "sample-marketplace" }, processRunner.Calls[1].Arguments);
			Assert.Equal(new[] { "plugin", "install", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[2].Arguments);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[3].Arguments);
			Assert.Equal("1.2.3", stateStore.GetRecord(extension)?.Version);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ConfiguredProviderStopsWhenMarketplaceRefreshFails(bool update)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			if (update)
			{
				processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			}
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", "marketplace unavailable"));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner, stateStore);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionInstallResult result = update
				? await provider.UpdateAsync(extension, CancellationToken.None)
				: await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal("Refresh plugin marketplace failed with exit code 17: marketplace unavailable", result.Message);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal(update ? 3 : 2, processRunner.Calls.Count);
			Assert.Equal(new[] { "plugin", "marketplace", "update", "sample-marketplace" }, processRunner.Calls[^1].Arguments);
			Assert.Null(stateStore.GetRecord(extension));
		}

		[Fact]
		public async Task ConfiguredProviderUpdatesJsonPluginAndVerifiesFreshVersion()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.2.3"));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner, stateStore);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");
			Assert.Equal(ToolExtensionStateKind.UpdateAvailable, (await provider.GetStateAsync(extension, CancellationToken.None)).Kind);

			ToolExtensionInstallResult result = await provider.UpdateAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(6, processRunner.Calls.Count);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[1].Arguments);
			Assert.Equal(new[] { "plugin", "marketplace", "update", "sample-marketplace" }, processRunner.Calls[3].Arguments);
			Assert.Equal(new[] { "plugin", "update", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[4].Arguments);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[5].Arguments);
			Assert.Equal("1.2.3", stateStore.GetRecord(extension)?.Version);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ConfiguredProviderInstallsMissingPluginWhenUpdateIsRequested(bool hasLegacyIdentity)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "[]"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.2.3"));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			if (hasLegacyIdentity)
			{
				hostInfo.Adapter!.Query!.AlternateIdTemplates.Add("$(id)@alternate-marketplace");
			}
			else
			{
				hostInfo.Adapter!.Uninstall = null;
			}
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, stateStore, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionInstallResult result = await provider.UpdateAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal("Installed.", result.Message);
			Assert.Equal(5, processRunner.Calls.Count);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[0].Arguments);
			Assert.Equal(new[] { "plugin", "install", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[3].Arguments);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[4].Arguments);
			Assert.Equal("1.2.3", stateStore.GetRecord(extension)?.Version);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ConfiguredProviderUsesFreshInstallationStateToChooseUpdateCommand(bool cachedInstalled)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ToolExtensionProcessResult absent = new ToolExtensionProcessResult(0, true, null, "[]");
			ToolExtensionProcessResult installed = JsonPluginQueryResult("sample-plugin", "1.0.0");
			processRunner.Results.Enqueue(cachedInstalled ? installed : absent);
			processRunner.Results.Enqueue(cachedInstalled ? absent : installed);
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.2.3"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");
			ToolExtensionStateKind expectedCachedState = cachedInstalled ? ToolExtensionStateKind.UpdateAvailable : ToolExtensionStateKind.NotInstalled;
			Assert.Equal(expectedCachedState, (await provider.GetStateAsync(extension, CancellationToken.None)).Kind);
			Assert.Equal(expectedCachedState, (await provider.GetStateAsync(extension, CancellationToken.None)).Kind);
			Assert.Single(processRunner.Calls);

			ToolExtensionInstallResult result = await provider.UpdateAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(cachedInstalled ? "Installed." : "Updated.", result.Message);
			Assert.Equal(6, processRunner.Calls.Count);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[1].Arguments);
			Assert.Equal(new[] { "plugin", cachedInstalled ? "install" : "update", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[4].Arguments);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[5].Arguments);
		}

		[Theory]
		[InlineData(true, 17, "", "auth missing", "ProcessFailed", 17, "exit code 17: auth missing")]
		[InlineData(true, 0, "not JSON", "", "Unknown", 0, "not valid JSON")]
		[InlineData(false, -1, "", "", "MissingHost", null, "Host command was not found")]
		public async Task ConfiguredProviderDoesNotMutateWhenUpdateStateQueryFails(bool started, int queryExitCode, string output, string standardError, string errorKind, int? expectedExitCode, string expectedDetail)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(queryExitCode, started, started ? null : "missing", output, standardError));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ToolExtensionInstallRecord oldRecord = new ToolExtensionInstallRecord { Version = "1.0.0", SourceHash = "old-hash" };
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner, stateStore);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");
			stateStore.SetRecord(extension, oldRecord);
			Assert.Equal(ToolExtensionStateKind.UpdateAvailable, (await provider.GetStateAsync(extension, CancellationToken.None)).Kind);

			ToolExtensionInstallResult result = await provider.UpdateAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(Enum.Parse<ToolboxTelemetryErrorKind>(errorKind), result.ErrorKind);
			Assert.Equal(expectedExitCode, result.ExitCode);
			Assert.Contains("Update state query failed:", result.Message, StringComparison.Ordinal);
			Assert.Contains(expectedDetail, result.Message, StringComparison.Ordinal);
			Assert.Equal(2, processRunner.Calls.Count);
			Assert.All(processRunner.Calls, call => Assert.Equal(new[] { "plugin", "list", "--json" }, call.Arguments));
			Assert.Same(oldRecord, stateStore.GetRecord(extension));
		}

		[Fact]
		public async Task ConfiguredProviderBoundsUpdateStateQueryBeforeMutation()
		{
			BlockingProcessRunner processRunner = new BlockingProcessRunner();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { MakeJsonHostInfo("https://example.invalid/json-host") }, NullLogger<ConfiguredToolExtensionProvider>.Instance, TimeSpan.FromSeconds(30), TimeSpan.FromMilliseconds(50));

			ToolExtensionInstallResult result = await provider.UpdateAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.Timeout, result.ErrorKind);
			Assert.Null(result.ExitCode);
			Assert.Equal("Update state query failed: Host query timed out.", result.Message);
			Assert.True(processRunner.CancellationObserved);
			Assert.Equal(1, processRunner.RunCount);
		}

		[Fact]
		public async Task ConfiguredProviderCancelsUpdateStateQueryBeforeMutation()
		{
			BlockingProcessRunner processRunner = new BlockingProcessRunner();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { MakeJsonHostInfo("https://example.invalid/json-host") }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			Task<ToolExtensionInstallResult> update = provider.UpdateAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), cancellationSource.Token);
			await processRunner.StartedTask.WaitAsync(TimeSpan.FromSeconds(5));

			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => update);
			Assert.True(processRunner.CancellationObserved);
			Assert.Equal(1, processRunner.RunCount);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ConfiguredProviderRejectsUnchangedInstalledVersion(bool update)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.2.3"));
			if (update)
			{
				processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			}
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner, stateStore);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");
			ToolExtensionInstallRecord oldRecord = new ToolExtensionInstallRecord { Version = "1.0.0", SourceHash = "old-hash" };
			stateStore.SetRecord(extension, oldRecord);
			Assert.Equal(ToolExtensionStateKind.Installed, (await provider.GetStateAsync(extension, CancellationToken.None)).Kind);

			ToolExtensionInstallResult result = update
				? await provider.UpdateAsync(extension, CancellationToken.None)
				: await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.Unknown, result.ErrorKind);
			Assert.Equal(0, result.ExitCode);
			Assert.Equal("Installation verification failed: installed version 1.0.0, expected 1.2.3.", result.Message);
			Assert.Same(oldRecord, stateStore.GetRecord(extension));
			Assert.Equal(update ? 6 : 5, processRunner.Calls.Count);
		}

		[Theory]
		[InlineData(false, "1.10.0")]
		[InlineData(true, "1.10.0")]
		[InlineData(false, "1.2.3+host.1")]
		[InlineData(true, "1.2.3+host.1")]
		public async Task ConfiguredProviderAcceptsNewerMarketplaceVersionForInstallAndUpdate(bool update, string installedVersion)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			if (update)
			{
				processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			}
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", installedVersion));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", installedVersion));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.AcceptNewerVersions = true;
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, stateStore, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionInstallResult result = update
				? await provider.UpdateAsync(extension, CancellationToken.None)
				: await provider.InstallAsync(extension, CancellationToken.None);

			Assert.True(result.Success, result.Message);
			Assert.Equal(installedVersion, stateStore.GetRecord(extension)?.Version);
			Assert.Equal(ToolExtensionStateKind.Installed, (await provider.GetStateAsync(extension, CancellationToken.None)).Kind);
			Assert.Equal(new[] { "plugin", update ? "update" : "install", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[update ? 3 : 2].Arguments);
		}

		[Theory]
		[InlineData("1.10.0")]
		[InlineData("1.2.3+host.1")]
		public async Task ConfiguredProviderKeepsExactVersionForPinnedHosts(string installedVersion)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", installedVersion));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", installedVersion));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner, stateStore);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Contains($"installed version {installedVersion}, expected 1.2.3", result.Message, StringComparison.Ordinal);
			Assert.Null(stateStore.GetRecord(extension));
			Assert.Equal(ToolExtensionStateKind.UpdateAvailable, (await provider.GetStateAsync(extension, CancellationToken.None)).Kind);
		}

		[Theory]
		[InlineData("1.10.0", true)]
		[InlineData("1.2.3+host.1", true)]
		[InlineData("1.0.0", false)]
		[InlineData("1.2.3-preview.1", false)]
		[InlineData("", false)]
		[InlineData("unknown", false)]
		public async Task ConfiguredProviderProtectsLegacyUntilMinimumVersionIsVerified(string installedVersion, bool expectedSuccess)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "[{\"id\":\"sample-plugin@alternate-marketplace\",\"scope\":\"user\",\"version\":\"1.0.0\"}]"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", installedVersion));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.AcceptNewerVersions = true;
			hostInfo.Adapter.Query!.AlternateIdTemplates.Add("$(id)@alternate-marketplace");
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, stateStore, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");
			ToolExtensionInstallRecord oldRecord = new ToolExtensionInstallRecord { Version = "1.0.0" };
			stateStore.SetRecord(extension, oldRecord);

			ToolExtensionInstallResult result = await provider.UpdateAsync(extension, CancellationToken.None);

			Assert.Equal(expectedSuccess, result.Success);
			Assert.Equal(expectedSuccess ? 6 : 5, processRunner.Calls.Count);
			if (expectedSuccess)
			{
				Assert.Equal(new[] { "plugin", "uninstall", "sample-plugin@alternate-marketplace", "--scope", "user", "-y" }, processRunner.Calls[5].Arguments);
				Assert.Equal(installedVersion, stateStore.GetRecord(extension)?.Version);
			}
			else
			{
				Assert.Equal(ToolboxTelemetryErrorKind.Unknown, result.ErrorKind);
				Assert.Same(oldRecord, stateStore.GetRecord(extension));
			}
		}

		[Fact]
		public async Task ConfiguredProviderUsesConfiguredNativeBatchArgumentQuoting()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.StartFailures.Add("line-host");
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.2.3"));
			ToolExtensionHostInfo hostInfo = MakeLineHostInfo("https://example.invalid/line-host");
			hostInfo.Adapter!.Commands[1].UseNativeBatchArgumentQuoting = true;
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			ToolExtensionInstallResult result = await provider.InstallAsync(MakeEditorExtension("publisher.extension", "1.2.3"), CancellationToken.None);

			if (OperatingSystem.IsWindows())
			{
				Assert.True(result.Success);
				Assert.Equal("cmd.exe", processRunner.Calls[1].FileName);
				Assert.True(processRunner.Calls[1].UseNativeBatchArgumentQuoting);
				Assert.False(processRunner.Calls[0].UseNativeBatchArgumentQuoting);
			}
			else
			{
				Assert.False(result.Success);
				Assert.Equal(ToolboxTelemetryErrorKind.MissingHost, result.ErrorKind);
				Assert.Single(processRunner.Calls);
			}
		}

		[Theory]
		[InlineData("[]", "did not report", false)]
		[InlineData("[]", "did not report", true)]
		[InlineData("[{\"id\":\"sample-plugin@sample-marketplace\",\"scope\":\"project\",\"version\":\"1.2.3\"}]", "did not report", false)]
		[InlineData("[{\"id\":\"sample-plugin@sample-marketplace\",\"scope\":\"project\",\"version\":\"1.10.0\"}]", "did not report", true)]
		[InlineData("[{\"id\":\"sample-plugin@sample-marketplace\",\"scope\":\"user\"}]", "installed version unknown", false)]
		[InlineData("[{\"id\":\"sample-plugin@sample-marketplace\",\"scope\":\"user\"}]", "installed version unknown", true)]
		[InlineData("not JSON", "not valid JSON", false)]
		[InlineData("not JSON", "not valid JSON", true)]
		public async Task ConfiguredProviderRejectsUnverifiedInstallation(string output, string expectedDetail, bool acceptNewerVersions)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, output));
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.AcceptNewerVersions = acceptNewerVersions;
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, stateStore, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.Unknown, result.ErrorKind);
			Assert.Equal(0, result.ExitCode);
			Assert.Contains(expectedDetail, result.Message, StringComparison.Ordinal);
			Assert.Null(stateStore.GetRecord(extension));
		}

		[Fact]
		public async Task ConfiguredProviderFallsBackToInstallForHostWithoutUpdateCommand()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.2.3"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);

			ToolExtensionInstallResult result = await provider.UpdateAsync(MakeEditorExtension("publisher.extension", "1.2.3"), CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(new[] { "--install-extension", "publisher.extension@1.2.3" }, processRunner.Calls[0].Arguments);
			Assert.Equal(new[] { "--list-extensions", "--show-versions" }, processRunner.Calls[1].Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderPreservesInstallForHostWithoutQuery()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ToolExtensionHostInfo hostInfo = MakeLineHostInfo("https://example.invalid/line-host");
			hostInfo.Adapter!.Query = null;
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			ToolExtensionInstallResult result = await provider.InstallAsync(MakeEditorExtension("publisher.extension", "1.2.3"), CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(new[] { "--install-extension", "publisher.extension@1.2.3" }, Assert.Single(processRunner.Calls).Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderPreservesUpdateForHostWithoutQuery()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.Query = null;
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			ToolExtensionInstallResult result = await provider.UpdateAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal("Updated.", result.Message);
			Assert.Equal(3, processRunner.Calls.Count);
			Assert.Equal(new[] { "plugin", "update", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[2].Arguments);
		}

		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public void ExtensionUpdateFailurePreservesDetailsAndRetriesUpdate(bool refreshFailure)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			if (refreshFailure)
			{
				processRunner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", "marketplace unavailable"));
			}
			else
			{
				processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
				processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
				processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			}
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.0.0"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.2.3"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionManager manager = new ToolExtensionManager(new[] { provider }, processRunner, new ToolExtensionHostRegistry(new[] { MakeJsonHostInfo("https://example.invalid/setup") }));
			using ToolExtensionItemViewModel viewModel = new ToolExtensionItemViewModel(MakeJsonPluginExtension("sample-plugin", "1.2.3"), manager);

			viewModel.UpdateAsync();

			Assert.Equal("Update failed", viewModel.StatusText);
			Assert.Contains(refreshFailure ? "marketplace unavailable" : "installed version 1.0.0, expected 1.2.3", viewModel.DetailText, StringComparison.Ordinal);
			Assert.Equal("Retry", viewModel.ActionText);
			Assert.True(viewModel.IsActionEnabled);
			Assert.True(viewModel.MatchesInstalledFilter);

			viewModel.InstallAsync();

			Assert.Equal("Installed", viewModel.StatusText);
			Assert.False(viewModel.ShowAction);
			Assert.Equal(refreshFailure ? 1 : 2, processRunner.Calls.Count(x => x.Arguments.SequenceEqual(new[] { "plugin", "update", "sample-plugin@sample-marketplace", "--scope", "user" })));
			Assert.DoesNotContain(processRunner.Calls, x => x.Arguments.Contains("install"));
		}

		[Fact]
		public async Task ConfiguredProviderUninstallsJsonPluginThroughCommandPipeline()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner, stateStore);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", null);
			stateStore.SetRecord(extension, new ToolExtensionInstallRecord
			{
				Version = "1.0.0",
				InstalledAtUtc = DateTimeOffset.UtcNow,
			});

			ToolExtensionInstallResult result = await provider.UninstallAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.True(provider.CanUninstall(extension));
			Assert.Null(stateStore.GetRecord(extension));
			ProcessCall call = Assert.Single(processRunner.Calls);
			Assert.Equal("sample-plugin-host", call.FileName);
			Assert.Equal(new[] { "plugin", "uninstall", "sample-plugin@sample-marketplace", "--scope", "user", "-y" }, call.Arguments);
		}

		[Fact]
		public void ConfiguredProviderRequiresConfiguredUninstallCommand()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.Uninstall = null;
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			Assert.False(provider.CanUninstall(MakeJsonPluginExtension("sample-plugin", null)));
		}

		[Fact]
		public async Task ConfiguredProviderReportsJsonPluginInstalledFromJsonArray()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"""
				[
				  { "id": "sample-plugin@sample-marketplace", "scope": "project", "version": "1.2.3" },
				  { "id": "sample-plugin@sample-marketplace", "scope": "user", "version": "1.2.3" }
				]
				"""));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.Installed, state.Kind);
			Assert.Equal(new[] { "plugin", "list", "--json" }, Assert.Single(processRunner.Calls).Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderSharesJsonPluginQueryAcrossRows()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"""
				[
				  { "id": "first-plugin@sample-marketplace", "scope": "user", "version": "1.0.0" },
				  { "id": "second-plugin@sample-marketplace", "scope": "user", "version": "2.0.0" }
				]
				"""));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);

			ToolExtensionState first = await provider.GetStateAsync(MakeJsonPluginExtension("first-plugin", "1.0.0"), CancellationToken.None);
			ToolExtensionState second = await provider.GetStateAsync(MakeJsonPluginExtension("second-plugin", "2.0.0"), CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.Installed, first.Kind);
			Assert.Equal(ToolExtensionStateKind.Installed, second.Kind);
			Assert.Equal(new[] { "plugin", "list", "--json" }, Assert.Single(processRunner.Calls).Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderInvalidationForcesFreshHostQuery()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "[]"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"[{ \"id\": \"sample-plugin@sample-marketplace\", \"scope\": \"user\", \"version\": \"1.2.3\" }]"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionState initial = await provider.GetStateAsync(extension, CancellationToken.None);
			ToolExtensionState cached = await provider.GetStateAsync(extension, CancellationToken.None);
			provider.InvalidateStateCache();
			ToolExtensionState refreshed = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.NotInstalled, initial.Kind);
			Assert.Equal(ToolExtensionStateKind.NotInstalled, cached.Kind);
			Assert.Equal(ToolExtensionStateKind.Installed, refreshed.Kind);
			Assert.Equal(2, processRunner.Calls.Count);
		}

		[Fact]
		public async Task ConfiguredProviderReportsJsonPluginUpdateFromAlternateId()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"""
				[
				  { "id": "sample-plugin@alternate-marketplace", "scope": "user", "version": "1.0.0" }
				]
				"""));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.Query!.AlternateIdTemplates.Add("$(id)@alternate-marketplace");
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			ToolExtensionState state = await provider.GetStateAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.UpdateAvailable, state.Kind);
			Assert.Contains("Installed version 1.0.0", state.Message, StringComparison.Ordinal);
		}

		[Fact]
		public async Task ConfiguredProviderReportsReinstallForAlternateIdWhenVersionMatches()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"""
				[
				  { "id": "sample-plugin@alternate-marketplace", "scope": "user", "version": "1.2.3" }
				]
				"""));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.Query!.AlternateIdTemplates.Add("$(id)@alternate-marketplace");
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			ToolExtensionState state = await provider.GetStateAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.ReinstallAvailable, state.Kind);
			Assert.Contains("sample-plugin@alternate-marketplace", state.Message, StringComparison.Ordinal);
		}

		[Fact]
		public async Task ConfiguredProviderUninstallsJsonPluginUsingMatchedAlternateId()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"""
				[{ "id": "sample-plugin@alternate-marketplace", "scope": "user", "version": "1.2.3" }]
				"""));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.Query!.AlternateIdTemplates.Add("$(id)@alternate-marketplace");
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			ToolExtensionInstallResult result = await provider.UninstallAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(2, processRunner.Calls.Count);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[0].Arguments);
			Assert.Equal(new[] { "plugin", "uninstall", "sample-plugin@alternate-marketplace", "--scope", "user", "-y" }, processRunner.Calls[1].Arguments);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ConfiguredProviderMigratesMatchedAlternateIdAfterInstall(bool update)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"""
				[{ "id": "sample-plugin@alternate-marketplace", "scope": "user", "version": "1.2.3" }]
				"""));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.2.3"));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.Query!.AlternateIdTemplates.Add("$(id)@alternate-marketplace");
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");
			ToolExtensionInstallResult result = update
				? await provider.UpdateAsync(extension, CancellationToken.None)
				: await provider.InstallAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(6, processRunner.Calls.Count);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[0].Arguments);
			Assert.Equal(new[] { "plugin", "marketplace", "add", "https://example.invalid/sample-marketplace.git" }, processRunner.Calls[1].Arguments);
			Assert.Equal(new[] { "plugin", "marketplace", "update", "sample-marketplace" }, processRunner.Calls[2].Arguments);
			Assert.Equal(new[] { "plugin", "install", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[3].Arguments);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[4].Arguments);
			Assert.Equal(new[] { "plugin", "uninstall", "sample-plugin@alternate-marketplace", "--scope", "user", "-y" }, processRunner.Calls[5].Arguments);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task ConfiguredProviderPreservesLegacyInstallationWhenVerificationFails(bool update)
		{
			ToolExtensionProcessResult legacyQuery = new ToolExtensionProcessResult(0, true, null, "[{\"id\":\"sample-plugin@alternate-marketplace\",\"scope\":\"user\",\"version\":\"1.0.0\"}]");
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(legacyQuery);
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(legacyQuery);
			MemoryToolExtensionInstallStateStore stateStore = new MemoryToolExtensionInstallStateStore();
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.Query!.AlternateIdTemplates.Add("$(id)@alternate-marketplace");
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, stateStore, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionInstallResult result = update
				? await provider.UpdateAsync(extension, CancellationToken.None)
				: await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.Unknown, result.ErrorKind);
			Assert.Equal(0, result.ExitCode);
			Assert.Contains("did not report sample-plugin@sample-marketplace", result.Message, StringComparison.Ordinal);
			Assert.DoesNotContain(processRunner.Calls, x => x.Arguments.Contains("uninstall"));
			Assert.Equal(new[] { "plugin", "install", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[3].Arguments);
			Assert.Null(stateStore.GetRecord(extension));
		}

		[Fact]
		public async Task ConfiguredProviderFailsWhenVerificationQueryFails()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", "host query unavailable"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);

			ToolExtensionInstallResult result = await provider.InstallAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.ProcessFailed, result.ErrorKind);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal("Installation verification failed: Query plugins failed with exit code 17: host query unavailable", result.Message);
		}

		[Fact]
		public async Task ConfiguredProviderClassifiesMissingHostDuringInstallationVerification()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(-1, false, "verification host unavailable"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);

			ToolExtensionInstallResult result = await provider.InstallAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.MissingHost, result.ErrorKind);
			Assert.Null(result.ExitCode);
			Assert.Equal("Installation verification failed: Host command was not found: verification host unavailable", result.Message);
		}

		[Theory]
		[InlineData("arguments", "Unknown command token", null)]
		[InlineData("parser", "Unsupported query parser", 0)]
		public async Task ConfiguredProviderClassifiesInvalidVerificationQueryConfiguration(string invalidConfiguration, string expectedDetail, int? expectedExitCode)
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			if (invalidConfiguration == "arguments")
			{
				hostInfo.Adapter!.Query!.Arguments = new List<string> { "$(unknown)" };
			}
			else
			{
				hostInfo.Adapter!.Query!.Parser = "unsupported";
			}
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

			ToolExtensionInstallResult result = await provider.InstallAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.InvalidConfiguration, result.ErrorKind);
			Assert.Equal(expectedExitCode, result.ExitCode);
			Assert.Contains(expectedDetail, result.Message, StringComparison.Ordinal);
		}

		[Fact]
		public async Task ConfiguredProviderBoundsInstallationVerification()
		{
			VerificationBlockingProcessRunner processRunner = new VerificationBlockingProcessRunner();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { MakeJsonHostInfo("https://example.invalid/json-host") }, NullLogger<ConfiguredToolExtensionProvider>.Instance, TimeSpan.FromSeconds(30), TimeSpan.FromMilliseconds(50));

			ToolExtensionInstallResult result = await provider.InstallAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));

			Assert.False(result.Success);
			Assert.Equal(ToolboxTelemetryErrorKind.Timeout, result.ErrorKind);
			Assert.Null(result.ExitCode);
			Assert.Equal("Installation verification failed: Host query timed out.", result.Message);
			Assert.True(processRunner.CancellationObserved);
		}

		[Fact]
		public async Task ConfiguredProviderCancelsInstallationVerification()
		{
			VerificationBlockingProcessRunner processRunner = new VerificationBlockingProcessRunner();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { MakeJsonHostInfo("https://example.invalid/json-host") }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			Task<ToolExtensionInstallResult> installation = provider.InstallAsync(MakeJsonPluginExtension("sample-plugin", "1.2.3"), cancellationSource.Token);
			await processRunner.QueryStartedTask.WaitAsync(TimeSpan.FromSeconds(5));

			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => installation);
			Assert.True(processRunner.CancellationObserved);
		}

		[Theory]
		[InlineData("Deploy.json", "1.2.3")]
		[InlineData("Deploy.PreRelease.json", "1.2.3")]
		[InlineData("Deploy.json", "1.10.0")]
		[InlineData("Deploy.PreRelease.json", "1.10.0")]
		public async Task InternalClaudeProfileRefreshesUpdatesAndVerifiesInstallation(string fileName, string installedVersion)
		{
			DirectoryInfo? root = new DirectoryInfo(AppContext.BaseDirectory);
			while (root != null && !Directory.Exists(Path.Combine(root.FullName, "Engine", "Source", "Programs", "UnrealToolbox")))
			{
				root = root.Parent;
			}
			Assert.SkipUnless(root != null, "Engine source tree is unavailable.");
			string profilePath = Path.Combine(root.FullName, "Engine", "Restricted", "NotForLicensees", "Source", "Programs", "UnrealToolbox", fileName);
			Assert.SkipUnless(File.Exists(profilePath), $"Restricted profile {fileName} is unavailable.");
			DeploySettings settings = System.Text.Json.JsonSerializer.Deserialize<DeploySettings>(File.ReadAllText(profilePath), new System.Text.Json.JsonSerializerOptions { PropertyNameCaseInsensitive = true })!;
			ToolExtensionHostRegistry registry = ToolExtensionHostRegistry.Create(settings.ToolExtensions);
			ToolExtensionHostAdapterDeploySettings claudeAdapter = registry.Hosts.Single(host => host.Host == "claudeCode").Adapter!;
			Assert.True(claudeAdapter.AcceptNewerVersions);
			Assert.True(claudeAdapter.Commands.Single(command => command.FileName == "cmd.exe").UseNativeBatchArgumentQuoting);
			ToolExtensionHostAdapterDeploySettings codeAdapter = registry.Hosts.Single(host => host.Host == "vscode").Adapter!;
			Assert.False(codeAdapter.AcceptNewerVersions);
			Assert.True(codeAdapter.Commands.Single(command => command.FileName == "cmd.exe").UseNativeBatchArgumentQuoting);
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "[{\"id\":\"sample-plugin@sample-marketplace\",\"scope\":\"user\",\"version\":\"1.0.0\"}]"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", installedVersion));
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, registry.Hosts, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3") with
			{
				Host = "claudeCode",
				Kind = "claudePlugin",
				Parameters = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
				{
					["marketplaceName"] = "sample-marketplace",
					["marketplaceUrl"] = "https://example.invalid/marketplace.git",
				},
			};

			ToolExtensionInstallResult result = await provider.UpdateAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(5, processRunner.Calls.Count);
			Assert.Equal("claude", processRunner.Calls[1].FileName);
			Assert.Equal(new[] { "plugin", "marketplace", "add", "https://example.invalid/marketplace.git" }, processRunner.Calls[1].Arguments);
			Assert.Equal(new[] { "plugin", "marketplace", "update", "sample-marketplace" }, processRunner.Calls[2].Arguments);
			Assert.Equal(new[] { "plugin", "update", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[3].Arguments);
			Assert.Equal(new[] { "plugin", "list", "--json" }, processRunner.Calls[4].Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderKeepsProfileQueriesSeparate()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.0.0"));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.0.0"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);

			ToolExtensionState artist = await provider.GetStateAsync(MakeExtension("editorExtension", "publisher.extension", "1.0.0", null, "Artist"), CancellationToken.None);
			ToolExtensionState programmer = await provider.GetStateAsync(MakeExtension("editorExtension", "publisher.extension", "1.0.0", null, "Programmer"), CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.Installed, artist.Kind);
			Assert.Equal(ToolExtensionStateKind.Installed, programmer.Kind);
			Assert.Equal(2, processRunner.Calls.Count);
			Assert.Equal(new[] { "--list-extensions", "--show-versions", "--profile", "Artist" }, processRunner.Calls[0].Arguments);
			Assert.Equal(new[] { "--list-extensions", "--show-versions", "--profile", "Programmer" }, processRunner.Calls[1].Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderReportsNamedJsonPipelineStepFailure()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", "marketplace blocked"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", null);

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal("Register plugin marketplace failed with exit code 17: marketplace blocked", result.Message);
			Assert.Equal(17, result.ExitCode);
			Assert.Equal(ToolboxTelemetryErrorKind.ProcessFailed, result.ErrorKind);
			Assert.Single(processRunner.Calls);
		}

		[Fact]
		public async Task ConfiguredProviderReportsJsonInstallCommandFailure()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(1, true, null, "", "Failed to install plugin: plugin not found"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", null);

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Equal("Install plugin failed with exit code 1: Failed to install plugin: plugin not found", result.Message);
			Assert.Equal(3, processRunner.Calls.Count);
		}

		[Fact]
		public async Task ConfiguredProviderReportsChangedJsonArrayShapeAsUnknown()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"""
				[
				  { "name": "sample-plugin@sample-marketplace", "scope": "user" }
				]
				"""));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", null);

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.Unknown, state.Kind);
			Assert.Contains("id property 'id'", state.Message, StringComparison.Ordinal);
		}

		[Fact]
		public async Task ConfiguredProviderReportsChangedJsonArrayMatchShapeAsUnknown()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				0,
				true,
				null,
				"""
				[
				  { "id": "sample-plugin@sample-marketplace", "version": "1.2.3" }
				]
				"""));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", null);

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.Unknown, state.Kind);
			Assert.Contains("match property 'scope'", state.Message, StringComparison.Ordinal);
		}

		[Fact]
		public async Task ConfiguredProviderReportsNamedJsonQueryStepFailure()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(17, true, null, "", "auth missing"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", null);

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.Unknown, state.Kind);
			Assert.Equal("Query plugins failed with exit code 17: auth missing", state.Message);
		}

		[Fact]
		public async Task ConfiguredProviderAcceptsConfiguredQuerySuccessExitCode()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(
				2,
				true,
				null,
				"""
				[
				  { "id": "sample-plugin@sample-marketplace", "scope": "user", "version": "1.2.3" }
				]
				"""));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.Query!.SuccessExitCodes.Add(2);
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			ToolExtensionState state = await provider.GetStateAsync(extension, CancellationToken.None);

			Assert.Equal(ToolExtensionStateKind.Installed, state.Kind);
		}

		[Fact]
		public async Task ConfiguredProviderDoesNotOverrideDeployParametersUnlessAllowed()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(JsonPluginQueryResult("sample-plugin", "1.2.3"));
			ToolExtensionHostInfo hostInfo = MakeJsonHostInfo("https://example.invalid/json-host");
			hostInfo.Adapter!.AllowedParameters.Clear();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(processRunner, NullToolExtensionInstallStateStore.Instance, new[] { hostInfo }, NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", null) with
			{
				Parameters = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
				{
					["marketplaceName"] = "untrusted-marketplace",
					["marketplaceUrl"] = "https://example.invalid/untrusted.git",
				},
			};

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal(new[] { "plugin", "marketplace", "add", "https://example.invalid/sample-marketplace.git" }, processRunner.Calls[0].Arguments);
			Assert.Equal(new[] { "plugin", "install", "sample-plugin@sample-marketplace", "--scope", "user" }, processRunner.Calls[2].Arguments);
		}

		[Fact]
		public async Task ConfiguredProviderRejectsSourcePathOutsideToolDirectory()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakePackageExtension("../helper.package");

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Empty(processRunner.Calls);
			Assert.Equal(ToolboxTelemetryErrorKind.InvalidConfiguration, result.ErrorKind);
		}

		[Fact]
		public async Task ConfiguredProviderRejectsInvalidSourcePathWithoutThrowing()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakePackageExtension("Extensions\0helper.package");

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Contains("source", result.Message, StringComparison.OrdinalIgnoreCase);
			Assert.Empty(processRunner.Calls);
		}

		[Fact]
		public void ConfiguredProviderRequiresStableExtensionId()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakePackageExtension("Extensions/helper.package", id: String.Empty);

			Assert.False(provider.CanInstall(extension));
		}

		[Fact]
		public async Task ConfiguredProviderUsesDeployConfiguredWindowsCommandFallback()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			processRunner.StartFailures.Add("line-host");
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null));
			processRunner.Results.Enqueue(new ToolExtensionProcessResult(0, true, null, "publisher.extension@1.2.3"));
			ConfiguredToolExtensionProvider provider = CreateProvider(processRunner);
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", null);

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			if (OperatingSystem.IsWindows())
			{
				Assert.True(result.Success);
				Assert.Equal(new[] { "line-host", "cmd.exe", "line-host", "cmd.exe" }, processRunner.Calls.ConvertAll(x => x.FileName));
				Assert.Equal(new[] { "/d", "/c", "line-host.cmd", "--install-extension", "publisher.extension" }, processRunner.Calls[1].Arguments);
			}
			else
			{
				Assert.False(result.Success);
				Assert.Single(processRunner.Calls);
			}
		}

		[Fact]
		public async Task ConfiguredProviderRejectsUnsafeCommandShellArguments()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ToolExtensionHostInfo hostInfo = MakeLineHostInfo("https://example.invalid/line-host");
			hostInfo.Adapter!.Commands = new List<ToolExtensionCommandCandidateDeploySettings>
			{
				new ToolExtensionCommandCandidateDeploySettings
				{
					FileName = "cmd.exe",
					Platform = "windows",
					Arguments = new List<string> { "/d", "/c", "line-host.cmd" },
				},
			};
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(
				processRunner,
				NullToolExtensionInstallStateStore.Instance,
				new[] { hostInfo },
				NullLogger<ConfiguredToolExtensionProvider>.Instance);
			ToolExtensionInfo extension = MakeEditorExtension("unsafe\" & echo injected & echo \"", null);

			ToolExtensionInstallResult result = await provider.InstallAsync(extension, CancellationToken.None);

			if (OperatingSystem.IsWindows())
			{
				Assert.False(result.Success);
				Assert.Contains("unsafe for cmd.exe", result.Message, StringComparison.OrdinalIgnoreCase);
				Assert.Equal(ToolboxTelemetryErrorKind.InvalidConfiguration, result.ErrorKind);
				Assert.Empty(processRunner.Calls);
			}
		}

		[Fact]
		public async Task ToolExtensionManagerOpensHostSetupUrlFromHostMetadata()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ToolExtensionHostRegistry hostRegistry = new ToolExtensionHostRegistry(new[]
			{
				MakeLineHostInfo("https://example.invalid/line-host"),
			});
			ToolExtensionManager manager = new ToolExtensionManager(Array.Empty<IToolExtensionProvider>(), processRunner, hostRegistry);
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3") with
			{
				SetupUrl = "https://untrusted.example.invalid/setup",
			};

			ToolExtensionInstallResult result = await manager.InstallHostAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal("https://example.invalid/line-host", Assert.Single(processRunner.OpenedUrls));
			Assert.Empty(processRunner.Calls);
		}

		[Fact]
		public void ToolExtensionHostRegistryAppliesDeploySettings()
		{
			ToolExtensionHostRegistry hostRegistry = ToolExtensionHostRegistry.Create(new ToolExtensionsDeploySettings
			{
				Hosts = new List<ToolExtensionHostDeploySettings>
				{
					new ToolExtensionHostDeploySettings
					{
						Host = "lineHost",
						Aliases = new List<string> { "lineHostAlias" },
						DisplayName = "Line Host",
						MissingStatusText = "Requires Line Host",
						InstallActionText = "Install Line Host",
						SetupUrl = "https://example.invalid/line-host",
						Adapter = CreateLineHostAdapter(),
					},
				},
			});

			ToolExtensionHostInfo? hostInfo = hostRegistry.Find("lineHostAlias");

			Assert.NotNull(hostInfo);
			Assert.Equal("Line Host", hostInfo.DisplayName);
			Assert.Equal("Requires Line Host", hostInfo.MissingStatusText);
			Assert.Equal("Install Line Host", hostInfo.InstallActionText);
			Assert.Equal("https://example.invalid/line-host", hostInfo.SetupUrl);
			Assert.NotNull(hostInfo.Adapter);
			Assert.Equal("command", hostInfo.Adapter!.Type);
		}

		[Fact]
		public void ToolExtensionHostRegistryDoesNotSynthesizeLineHostMetadata()
		{
			ToolExtensionHostRegistry hostRegistry = ToolExtensionHostRegistry.Create();

			Assert.Null(hostRegistry.Find("lineHost"));
		}

		[Fact]
		public void ToolExtensionHostRegistryDoesNotSynthesizeSetupCopy()
		{
			ToolExtensionHostRegistry hostRegistry = ToolExtensionHostRegistry.Create(new ToolExtensionsDeploySettings
			{
				Hosts = new List<ToolExtensionHostDeploySettings>
				{
					new ToolExtensionHostDeploySettings
					{
						Host = "customHost",
						DisplayName = "Custom Host",
						SetupUrl = "https://example.invalid/custom",
					},
				},
			});

			ToolExtensionHostInfo? hostInfo = hostRegistry.Find("customHost");

			Assert.NotNull(hostInfo);
			Assert.Equal("Custom Host", hostInfo!.DisplayName);
			Assert.Equal(String.Empty, hostInfo.MissingStatusText);
			Assert.Equal(String.Empty, hostInfo.InstallActionText);
			Assert.Equal("https://example.invalid/custom", hostInfo.SetupUrl);
		}

		[Fact]
		public void ToolExtensionHostRegistryRejectsAliasCollisions()
		{
			Assert.Throws<InvalidOperationException>(() => ToolExtensionHostRegistry.Create(new ToolExtensionsDeploySettings
			{
				Hosts = new List<ToolExtensionHostDeploySettings>
				{
					new ToolExtensionHostDeploySettings
					{
						Host = "lineHost",
						Aliases = new List<string> { "editor" },
					},
					new ToolExtensionHostDeploySettings
					{
						Host = "hostB",
						Aliases = new List<string> { "editor" },
					},
				},
			}));
		}

		[Fact]
		public async Task ToolExtensionManagerOpensManifestGuideUrlWithoutHostMetadata()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ToolExtensionManager manager = new ToolExtensionManager(Array.Empty<IToolExtensionProvider>(), processRunner, ToolExtensionHostRegistry.Create());
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3") with
			{
				Management = "guide",
				SetupUrl = "https://example.invalid/setup",
			};

			ToolExtensionInstallResult result = await manager.InstallHostAsync(extension, CancellationToken.None);

			Assert.True(result.Success);
			Assert.Equal("https://example.invalid/setup", Assert.Single(processRunner.OpenedUrls));
			Assert.Empty(processRunner.Calls);
		}

		[Fact]
		public async Task ToolExtensionManagerRejectsManifestSetupUrlForInstallManagedExtensionWithoutHostMetadata()
		{
			FakeProcessRunner processRunner = new FakeProcessRunner();
			ToolExtensionManager manager = new ToolExtensionManager(Array.Empty<IToolExtensionProvider>(), processRunner, ToolExtensionHostRegistry.Create());
			ToolExtensionInfo extension = MakeEditorExtension("publisher.extension", "1.2.3") with
			{
				SetupUrl = "https://untrusted.example.invalid/setup",
			};

			ToolExtensionInstallResult result = await manager.InstallHostAsync(extension, CancellationToken.None);

			Assert.False(result.Success);
			Assert.Empty(processRunner.OpenedUrls);
			Assert.Empty(processRunner.Calls);
		}

		[Fact]
		public async Task ProcessRunnerKillsStartedProcessOnCancellation()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "powershell.exe requires Windows.");

			FileReference pidFile = FileReference.Combine(_tempDir, "tool-extension-process.pid");
			ToolExtensionProcessRunner runner = new ToolExtensionProcessRunner(NullLogger<ToolExtensionProcessRunner>.Instance);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();
			Task<ToolExtensionProcessResult> runTask = runner.RunAsync(
				"powershell.exe",
				new[]
				{
					"-NoProfile",
					"-ExecutionPolicy",
					"Bypass",
					"-Command",
					$"Set-Content -LiteralPath '{EscapePowerShellString(pidFile.FullName)}' -Value $PID; Start-Sleep -Seconds 60",
				},
				cancellationSource.Token);

			await WaitForFileAsync(pidFile);
			int processId = Int32.Parse(FileReference.ReadAllText(pidFile).Trim(), CultureInfo.InvariantCulture);

			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => runTask);
			await WaitForProcessExitAsync(processId);
			Assert.False(IsProcessRunning(processId));
		}

		[Fact]
		public async Task ConfiguredProviderCallerCancellationStopsWaitingForSharedQuery()
		{
			BlockingProcessRunner processRunner = new BlockingProcessRunner();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(
				processRunner,
				NullToolExtensionInstallStateStore.Instance,
				new[] { MakeJsonHostInfo("https://example.invalid/json-host") },
				NullLogger<ConfiguredToolExtensionProvider>.Instance,
				TimeSpan.FromMinutes(1),
				TimeSpan.FromMinutes(1));
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");
			using CancellationTokenSource cancellationSource = new CancellationTokenSource();

			Task<ToolExtensionState> cancelledQuery = provider.GetStateAsync(extension, cancellationSource.Token);
			await processRunner.StartedTask;
			cancellationSource.Cancel();

			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => cancelledQuery);
			Task<ToolExtensionState> sharedQuery = provider.GetStateAsync(extension, CancellationToken.None);
			processRunner.Complete(new ToolExtensionProcessResult(0, true, null, "[]"));

			Assert.Equal(ToolExtensionStateKind.NotInstalled, (await sharedQuery).Kind);
			Assert.Equal(1, processRunner.RunCount);
		}

		[Fact]
		public async Task ConfiguredProviderBoundsExpiredInFlightSharedQuery()
		{
			BlockingProcessRunner processRunner = new BlockingProcessRunner();
			ConfiguredToolExtensionProvider provider = new ConfiguredToolExtensionProvider(
				processRunner,
				NullToolExtensionInstallStateStore.Instance,
				new[] { MakeJsonHostInfo("https://example.invalid/json-host") },
				NullLogger<ConfiguredToolExtensionProvider>.Instance,
				TimeSpan.Zero,
				TimeSpan.FromMilliseconds(100));
			ToolExtensionInfo extension = MakeJsonPluginExtension("sample-plugin", "1.2.3");

			Task<ToolExtensionState> firstQuery = provider.GetStateAsync(extension, CancellationToken.None);
			await processRunner.StartedTask;
			await Task.Delay(10);
			Task<ToolExtensionState> secondQuery = provider.GetStateAsync(extension, CancellationToken.None);

			ToolExtensionState[] states = await Task.WhenAll(firstQuery, secondQuery);

			Assert.All(states, state => Assert.Equal(ToolExtensionStateKind.Unknown, state.Kind));
			Assert.All(states, state => Assert.Equal("Host query timed out.", state.Message));
			Assert.True(processRunner.CancellationObserved);
			Assert.Equal(1, processRunner.RunCount);
		}

		[AvaloniaTheory]
		[InlineData(null, false)]
		[InlineData("missing.png", false)]
		[InlineData("custom.png", true)]
		public void MainIconDistinguishesCustomArtworkFromHostFallback(string? iconPath, bool expectCustomArtwork)
		{
			FileReference customIcon = FileReference.Combine(_tempDir, "custom.png");
			using (Stream source = Avalonia.Platform.AssetLoader.Open(new Uri("avares://UnrealToolbox/Resources/UnrealEngineLogo.png")))
			using (FileStream destination = File.Create(customIcon.FullName))
			{
				source.CopyTo(destination);
			}
			ToolExtensionInfo extension = MakePackageExtension("Extensions/helper.package") with { Icon = iconPath };
			ToolExtensionHostInfo hostInfo = new ToolExtensionHostInfo
			{
				Host = "lineHost",
				DisplayName = "Line Host",
				Icon = new ToolExtensionHostIconDeploySettings { Type = "file", FileName = customIcon.FullName },
			};

			using Bitmap? icon = ToolExtensionIconResolver.TryCreateIcon(extension, hostInfo, out bool hasExtensionIcon);

			Assert.NotNull(icon);
			Assert.Equal(expectCustomArtwork, hasExtensionIcon);
		}

		[Fact]
		public void AssociatedIconsRetainAvailableHighResolutionArtwork()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "System.Drawing requires Windows.");
			using System.Drawing.Bitmap sourceBitmap = new System.Drawing.Bitmap(256, 256);
			using (System.Drawing.Graphics graphics = System.Drawing.Graphics.FromImage(sourceBitmap))
			{
				graphics.Clear(System.Drawing.Color.CornflowerBlue);
			}
			sourceBitmap.SetPixel(0, 0, System.Drawing.Color.Transparent);
			using MemoryStream imageStream = new MemoryStream();
			sourceBitmap.Save(imageStream, System.Drawing.Imaging.ImageFormat.Png);
			byte[] imageBytes = imageStream.ToArray();
			string iconPath = Path.Combine(_tempDir.FullName, "large-application.ico");
			using (BinaryWriter writer = new BinaryWriter(File.Create(iconPath)))
			{
				writer.Write((ushort)0);
				writer.Write((ushort)1);
				writer.Write((ushort)1);
				writer.Write(new byte[4]);
				writer.Write((ushort)1);
				writer.Write((ushort)32);
				writer.Write(imageBytes.Length);
				writer.Write(22);
				writer.Write(imageBytes);
			}

			byte[]? iconBytes = ToolExtensionIconResolver.GetAssociatedIconBytes(iconPath);

			Assert.NotNull(iconBytes);
			using MemoryStream resultStream = new MemoryStream(iconBytes);
			using System.Drawing.Bitmap resultBitmap = new System.Drawing.Bitmap(resultStream);
			Assert.Equal(256, resultBitmap.Width);
			Assert.Equal(256, resultBitmap.Height);
			Assert.Equal(System.Drawing.Color.CornflowerBlue.ToArgb(), resultBitmap.GetPixel(128, 128).ToArgb());
			Assert.Equal(0, resultBitmap.GetPixel(0, 0).A);
		}

		[Theory]
		[InlineData(".cmd")]
		[InlineData(".txt")]
		public void AssociatedIconsRetainFileAssociationFallback(string extension)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "System.Drawing requires Windows.");
			string filePath = Path.Combine(_tempDir.FullName, "associated-file" + extension);
			File.WriteAllText(filePath, String.Empty);

			byte[]? iconBytes = ToolExtensionIconResolver.GetAssociatedIconBytes(filePath);

			Assert.NotNull(iconBytes);
			using MemoryStream resultStream = new MemoryStream(iconBytes);
			using System.Drawing.Bitmap resultBitmap = new System.Drawing.Bitmap(resultStream);
			Assert.True(resultBitmap.Width > 0 && resultBitmap.Height > 0);
		}

		[Theory]
		[InlineData("OpenAI.Missing_abcdefghijklm!App")]
		[InlineData("shell:AppsFolder\\OpenAI.Codex_2p2nqsd0c76g0!App")]
		[InlineData("OpenAI.Codex_2p2nqsd0c76g0!App/other")]
		public void AssociatedIconsRetainFallbackForUnavailableOrInvalidApplicationIdentity(string applicationUserModelId)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "System.Drawing requires Windows.");
			string filePath = Path.Combine(_tempDir.FullName, "associated-file.txt");
			File.WriteAllText(filePath, String.Empty);

			byte[]? expected = ToolExtensionIconResolver.GetAssociatedIconBytes(filePath);
			byte[]? actual = ToolExtensionIconResolver.GetAssociatedIconBytes(filePath, applicationUserModelId);

			Assert.NotNull(expected);
			Assert.Equal(expected, actual);
		}

		[Fact]
		public void RegisteredApplicationIconsPreserveTransparencyAndColor()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "System.Drawing requires Windows.");
			using System.Drawing.Bitmap source = new System.Drawing.Bitmap(2, 2, System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
			source.SetPixel(0, 0, System.Drawing.Color.Transparent);
			source.SetPixel(1, 0, System.Drawing.Color.FromArgb(128, 255, 0, 0));
			source.SetPixel(1, 1, System.Drawing.Color.Blue);
			IntPtr handle = source.GetHbitmap();
			try
			{
				byte[] iconBytes = ToolExtensionIconResolver.ReadShellIconBytes(handle);
				using MemoryStream stream = new MemoryStream(iconBytes);
				using System.Drawing.Bitmap result = new System.Drawing.Bitmap(stream);
				Assert.Equal(0, result.GetPixel(0, 0).A);
				Assert.Equal(128, result.GetPixel(1, 0).A);
				Assert.Equal(255, result.GetPixel(1, 0).R);
				Assert.Equal(System.Drawing.Color.Blue.ToArgb(), result.GetPixel(1, 1).ToArgb());
			}
			finally
			{
				_ = DeleteObject(handle);
			}
		}

		[DllImport("gdi32.dll", ExactSpelling = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		static extern bool DeleteObject(IntPtr bitmap);

		[Fact]
		public void FilterIconConversionPreservesAlphaAndAppliesOneColor()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "System.Drawing requires Windows.");
			using System.Drawing.Bitmap sourceBitmap = new System.Drawing.Bitmap(2, 1, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
			sourceBitmap.SetPixel(0, 0, System.Drawing.Color.FromArgb(128, 240, 64, 32));
			sourceBitmap.SetPixel(1, 0, System.Drawing.Color.FromArgb(0, 16, 32, 64));
			using MemoryStream sourceStream = new MemoryStream();
			sourceBitmap.Save(sourceStream, System.Drawing.Imaging.ImageFormat.Png);

			byte[]? iconBytes = ToolExtensionIconResolver.TryCreateMonochromeIconBytes(sourceStream.ToArray(), Color.Parse("#123456"));

			Assert.NotNull(iconBytes);
			using MemoryStream resultStream = new MemoryStream(iconBytes);
			using System.Drawing.Bitmap resultBitmap = new System.Drawing.Bitmap(resultStream);
			System.Drawing.Color tintedPixel = resultBitmap.GetPixel(0, 0);
			System.Drawing.Color transparentPixel = resultBitmap.GetPixel(1, 0);

			Assert.Equal(128, tintedPixel.A);
			Assert.Equal(0x12, tintedPixel.R);
			Assert.Equal(0x34, tintedPixel.G);
			Assert.Equal(0x56, tintedPixel.B);
			Assert.Equal(0, transparentPixel.A);
		}

		[Fact]
		public void FilterIconConversionDropsDarkNeutralExecutableBackdrop()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "System.Drawing requires Windows.");
			using System.Drawing.Bitmap sourceBitmap = new System.Drawing.Bitmap(3, 1, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
			sourceBitmap.SetPixel(0, 0, System.Drawing.Color.FromArgb(255, 24, 24, 28));
			sourceBitmap.SetPixel(1, 0, System.Drawing.Color.FromArgb(255, 80, 40, 20));
			sourceBitmap.SetPixel(2, 0, System.Drawing.Color.FromArgb(255, 230, 125, 91));
			using MemoryStream sourceStream = new MemoryStream();
			sourceBitmap.Save(sourceStream, System.Drawing.Imaging.ImageFormat.Png);

			byte[]? iconBytes = ToolExtensionIconResolver.TryCreateMonochromeIconBytes(sourceStream.ToArray(), Color.Parse("#123456"));

			Assert.NotNull(iconBytes);
			using MemoryStream resultStream = new MemoryStream(iconBytes);
			using System.Drawing.Bitmap resultBitmap = new System.Drawing.Bitmap(resultStream);
			System.Drawing.Color backdropPixel = resultBitmap.GetPixel(0, 0);
			System.Drawing.Color coloredBackdropPixel = resultBitmap.GetPixel(1, 0);
			System.Drawing.Color foregroundPixel = resultBitmap.GetPixel(2, 0);

			Assert.Equal(0, backdropPixel.A);
			Assert.Equal(0, coloredBackdropPixel.A);
			Assert.Equal(255, foregroundPixel.A);
			Assert.Equal(0x12, foregroundPixel.R);
			Assert.Equal(0x34, foregroundPixel.G);
			Assert.Equal(0x56, foregroundPixel.B);
		}

		ConfiguredToolExtensionProvider CreateProvider(FakeProcessRunner processRunner, IToolExtensionInstallStateStore? stateStore = null)
			=> new ConfiguredToolExtensionProvider(processRunner, stateStore ?? NullToolExtensionInstallStateStore.Instance, new[] { MakeLineHostInfo("https://example.invalid/line-host"), MakeJsonHostInfo("https://example.invalid/json-host") }, NullLogger<ConfiguredToolExtensionProvider>.Instance);

		ToolExtensionInfo MakePackageExtension(string sourcePath, string? profile = null, string id = "sample-extension", string? version = null)
			=> MakeExtension("package", id, version, sourcePath, profile);

		ToolExtensionInfo MakeEditorExtension(string id, string? version)
			=> MakeExtension("editorExtension", id, version, null, null);

		ToolExtensionInfo MakeJsonPluginExtension(string id, string? version)
			=> MakeExtension("pluginPackage", id, version, null, null) with
			{
				Host = "jsonHost",
			};

		ToolExtensionInfo MakeExtension(string kind, string id, string? version, string? sourcePath, string? profile)
		{
			return new ToolExtensionInfo
			{
				ToolId = new ToolId("test-tool"),
				ToolName = "Test Tool",
				ToolDir = _tempDir,
				Host = "lineHost",
				Kind = kind,
				Id = id,
				DisplayName = "Test Extension",
				Policy = "recommended",
				Management = "install",
				Version = version,
				Profile = profile,
				SourcePath = sourcePath,
			};
		}

		static ToolExtensionHostInfo MakeLineHostInfo(string setupUrl)
		{
			return new ToolExtensionHostInfo
			{
				Host = "lineHost",
				Aliases = new[] { "lineHostShortName", "lineHostAlias" },
				DisplayName = "Line Host",
				MissingStatusText = "Requires Line Host",
				InstallActionText = "Install Line Host",
				SetupUrl = setupUrl,
				Adapter = CreateLineHostAdapter(),
			};
		}

		static ToolExtensionHostInfo MakeJsonHostInfo(string setupUrl)
		{
			return new ToolExtensionHostInfo
			{
				Host = "jsonHost",
				Aliases = new[] { "jsonHostAlias", "jsonHostLegacy" },
				DisplayName = "JSON Host",
				MissingStatusText = "Requires JSON Host",
				InstallActionText = "Install JSON Host",
				SetupUrl = setupUrl,
				Adapter = CreateJsonAdapter(),
			};
		}

		static ToolExtensionHostAdapterDeploySettings CreateLineHostAdapter()
		{
			return new ToolExtensionHostAdapterDeploySettings
			{
				Type = "command",
				SupportedKinds = new List<string> { "package", "editorExtension" },
				Commands = new List<ToolExtensionCommandCandidateDeploySettings>
				{
					new ToolExtensionCommandCandidateDeploySettings
					{
						FileName = "line-host",
					},
					new ToolExtensionCommandCandidateDeploySettings
					{
						FileName = "cmd.exe",
						Platform = "windows",
						Arguments = new List<string> { "/d", "/c", "line-host.cmd" },
					},
				},
				InstallTargets = new List<ToolExtensionInstallTargetDeploySettings>
				{
					new ToolExtensionInstallTargetDeploySettings
					{
						Kind = "package",
						Template = "$(sourcePath)",
					},
					new ToolExtensionInstallTargetDeploySettings
					{
						Kind = "editorExtension",
						Template = "$(idAndVersion)",
					},
				},
				ProfileArguments = new List<string> { "--profile", "$(profile)" },
				Query = new ToolExtensionCommandDeploySettings
				{
					Arguments = new List<string> { "--list-extensions", "--show-versions" },
					Parser = "idVersionLines",
				},
				Install = new ToolExtensionCommandDeploySettings
				{
					Arguments = new List<string> { "--install-extension", "$(installTarget)" },
				},
			};
		}

		static string EscapePowerShellString(string value)
			=> value.Replace("'", "''", StringComparison.Ordinal);

		static async Task WaitForFileAsync(FileReference file)
		{
			for (int idx = 0; idx < 100; idx++)
			{
				if (FileReference.Exists(file))
				{
					return;
				}
				await Task.Delay(50);
			}
			Assert.True(FileReference.Exists(file));
		}

		static async Task WaitForProcessExitAsync(int processId)
		{
			for (int idx = 0; idx < 100; idx++)
			{
				if (!IsProcessRunning(processId))
				{
					return;
				}
				await Task.Delay(50);
			}
		}

		static bool IsProcessRunning(int processId)
		{
			try
			{
				using Process process = Process.GetProcessById(processId);
				return !process.HasExited;
			}
			catch (ArgumentException)
			{
				return false;
			}
		}

		static ToolExtensionProcessResult JsonPluginQueryResult(string id, string version)
			=> new ToolExtensionProcessResult(0, true, null, $"[{{\"id\":\"{id}@sample-marketplace\",\"scope\":\"user\",\"version\":\"{version}\"}}]");

		static ToolExtensionHostAdapterDeploySettings CreateJsonAdapter()
		{
			return new ToolExtensionHostAdapterDeploySettings
			{
				Type = "command",
				SupportedKinds = new List<string> { "pluginPackage" },
				Parameters = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
				{
					["marketplaceName"] = "sample-marketplace",
					["marketplaceUrl"] = "https://example.invalid/sample-marketplace.git",
					["scope"] = "user",
				},
				AllowedParameters = new List<string> { "marketplaceName", "marketplaceUrl" },
				Commands = new List<ToolExtensionCommandCandidateDeploySettings>
				{
					new ToolExtensionCommandCandidateDeploySettings
					{
						FileName = "sample-plugin-host",
					},
				},
				InstallTargets = new List<ToolExtensionInstallTargetDeploySettings>
				{
					new ToolExtensionInstallTargetDeploySettings
					{
						Kind = "pluginPackage",
						Template = "$(id)@$(marketplaceName)",
					},
				},
				Query = new ToolExtensionCommandDeploySettings
				{
					Name = "Query plugins",
					Arguments = new List<string> { "plugin", "list", "--json" },
					Parser = "jsonArray",
					IdTemplate = "$(installTarget)",
					IdProperty = "id",
					VersionProperty = "version",
					MatchProperties = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
					{
						["scope"] = "$(scope)",
					},
				},
				PreInstall = new List<ToolExtensionCommandDeploySettings>
				{
					new ToolExtensionCommandDeploySettings
					{
						Name = "Register plugin marketplace",
						Arguments = new List<string> { "plugin", "marketplace", "add", "$(marketplaceUrl)" },
					},
					new ToolExtensionCommandDeploySettings
					{
						Name = "Refresh plugin marketplace",
						Arguments = new List<string> { "plugin", "marketplace", "update", "$(marketplaceName)" },
					},
				},
				Install = new ToolExtensionCommandDeploySettings
				{
					Name = "Install plugin",
					Arguments = new List<string> { "plugin", "install", "$(installTarget)", "--scope", "$(scope)" },
				},
				Update = new ToolExtensionCommandDeploySettings
				{
					Name = "Update plugin",
					Arguments = new List<string> { "plugin", "update", "$(installTarget)", "--scope", "$(scope)" },
				},
				Uninstall = new ToolExtensionCommandDeploySettings
				{
					Name = "Uninstall plugin",
					Arguments = new List<string> { "plugin", "uninstall", "$(installTarget)", "--scope", "$(scope)", "-y" },
				},
			};
		}

		record class ProcessCall(string FileName, IReadOnlyList<string> Arguments, bool UseNativeBatchArgumentQuoting = false);

		sealed class FakeProcessRunner : IToolExtensionProcessRunner
		{
			public Exception? Failure { get; init; }
			public List<ProcessCall> Calls { get; } = new List<ProcessCall>();
			public List<string> OpenedUrls { get; } = new List<string>();
			public HashSet<string> StartFailures { get; } = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			public Queue<ToolExtensionProcessResult> Results { get; } = new Queue<ToolExtensionProcessResult>();

			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken)
				=> RunAsync(fileName, arguments, false, cancellationToken);

			public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, bool useNativeBatchArgumentQuoting, CancellationToken cancellationToken)
			{
				Calls.Add(new ProcessCall(fileName, arguments.ToArray(), useNativeBatchArgumentQuoting));
				if (Failure != null)
				{
					return Task.FromException<ToolExtensionProcessResult>(Failure);
				}
				if (StartFailures.Contains(fileName))
				{
					return Task.FromResult(new ToolExtensionProcessResult(-1, false, "missing"));
				}
				if (Results.Count > 0)
				{
					return Task.FromResult(Results.Dequeue());
				}
				return Task.FromResult(new ToolExtensionProcessResult(0, true, null));
			}

			public Task<ToolExtensionProcessResult> OpenUrlAsync(string url, CancellationToken cancellationToken)
			{
				OpenedUrls.Add(url);
				return Task.FromResult(new ToolExtensionProcessResult(0, true, null));
			}
		}

		sealed class RecordingTelemetry : IToolboxTelemetry
		{
			public string SessionId => "extension-action-session";
			public List<ToolboxTelemetryEvent> Events { get; } = new List<ToolboxTelemetryEvent>();
			public int FlushCount { get; private set; }

			public void Record(ToolboxTelemetryEvent telemetryEvent) => Events.Add(telemetryEvent);

			public Task FlushAsync(TimeSpan timeout, CancellationToken cancellationToken)
			{
				FlushCount++;
				return Task.CompletedTask;
			}

			public ValueTask DisposeAsync() => ValueTask.CompletedTask;
		}

		sealed class BlockingProcessRunner : IToolExtensionProcessRunner
		{
			readonly TaskCompletionSource _startedCompletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			readonly TaskCompletionSource<ToolExtensionProcessResult> _resultCompletion = new TaskCompletionSource<ToolExtensionProcessResult>(TaskCreationOptions.RunContinuationsAsynchronously);
			int _runCount;

			public Task StartedTask => _startedCompletion.Task;
			public int RunCount => _runCount;
			public bool CancellationObserved { get; private set; }

			public async Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken)
			{
				Interlocked.Increment(ref _runCount);
				_startedCompletion.TrySetResult();
				try
				{
					return await _resultCompletion.Task.WaitAsync(cancellationToken);
				}
				catch (OperationCanceledException)
				{
					CancellationObserved = true;
					throw;
				}
			}

			public Task<ToolExtensionProcessResult> OpenUrlAsync(string url, CancellationToken cancellationToken)
				=> Task.FromResult(new ToolExtensionProcessResult(0, true, null));

			public void Complete(ToolExtensionProcessResult result)
				=> _resultCompletion.TrySetResult(result);
		}

		sealed class VerificationBlockingProcessRunner : IToolExtensionProcessRunner
		{
			readonly TaskCompletionSource _queryStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

			public Task QueryStartedTask => _queryStarted.Task;
			public bool CancellationObserved { get; private set; }

			public async Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken)
			{
				if (!arguments.SequenceEqual(new[] { "plugin", "list", "--json" }))
				{
					return new ToolExtensionProcessResult(0, true, null);
				}
				_queryStarted.TrySetResult();
				try
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				catch (OperationCanceledException)
				{
					CancellationObserved = true;
					throw;
				}
				return new ToolExtensionProcessResult(0, true, null, "[]");
			}

			public Task<ToolExtensionProcessResult> OpenUrlAsync(string url, CancellationToken cancellationToken)
				=> Task.FromResult(new ToolExtensionProcessResult(0, true, null));
		}

		sealed class MemoryToolExtensionInstallStateStore : IToolExtensionInstallStateStore
		{
			readonly Dictionary<string, ToolExtensionInstallRecord> _records = new Dictionary<string, ToolExtensionInstallRecord>(StringComparer.OrdinalIgnoreCase);

			public ToolExtensionInstallRecord? GetRecord(ToolExtensionInfo extension)
			{
				_records.TryGetValue(extension.Id, out ToolExtensionInstallRecord? record);
				return record;
			}

			public void SetRecord(ToolExtensionInfo extension, ToolExtensionInstallRecord record)
				=> _records[extension.Id] = record;

			public void RemoveRecord(ToolExtensionInfo extension)
				=> _records.Remove(extension.Id);
		}
	}
}
