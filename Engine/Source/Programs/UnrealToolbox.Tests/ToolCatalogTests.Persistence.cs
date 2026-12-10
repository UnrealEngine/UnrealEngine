// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde.Tools;
using Xunit;

namespace UnrealToolbox.Tests
{
	public partial class ToolCatalogTests
	{
		[Theory]
		[InlineData("disk-full")]
		[InlineData("handle-disk-full")]
		public async Task RefreshStateWriteFailurePreservesSavedCatalogAndRetriesLatestState(string failureKind)
		{
			Exception failure = failureKind switch
			{
				"disk-full" => new IOException("Disk full", unchecked((int)0x80070070)),
				"handle-disk-full" => new IOException("Disk full", unchecked((int)0x80070027)),
				_ => throw new ArgumentException("Unknown failure", nameof(failureKind))
			};
			DirectoryReference.CreateDirectory(_tempRoot);
			FileReference.WriteAllText(_configFile, """{"autoUpdate":false,"items":[]}""");
			byte[] savedData = FileReference.ReadAllBytes(_configFile);
			bool failWrites = true;
			async Task WriteAsync(FileReference file, byte[] data, CancellationToken cancellationToken)
			{
				if (Volatile.Read(ref failWrites))
				{
					// Leave an incomplete transaction, as a disk-full write can do.
					using FileTransactionStream stream = FileTransaction.OpenWrite(file);
					await stream.WriteAsync(data.AsMemory(0, 12), cancellationToken);
					throw failure;
				}
				await FileTransaction.WriteAllBytesAsync(file, data, cancellationToken);
			}

			using SentryTestScope sentry = new SentryTestScope();
			CapturingLogger<ToolCatalog> logger = new CapturingLogger<ToolCatalog>();
			ToolId toolId = new ToolId("refresh-persistence");
			MarketplaceTool[] tools = { MakeTool(toolId, "Unsaved refresh", latest: MakeMarketplaceDeployment()) };
			IToolboxTelemetry telemetry = new NullToolboxTelemetry("refresh-persistence");
			await using ToolCatalog catalog = new ToolCatalog(new[] { new ImmediateMarketplace(tools) }, logger, telemetry,
				new ToolboxTelemetryEventBuilder(telemetry.SessionId, "unknown", "unknown"),
				NullToolLaunchSettingsService.Instance, null, null, _configFile, _toolsDir,
				stateWriter: WriteAsync, sentry: sentry.Sentry);
			catalog.Start();
			ToolCatalogRefreshSummary summary = await catalog.InitialRefreshTask.WaitAsync(TimeSpan.FromSeconds(10));

			Assert.Equal(ToolboxTelemetryStartupCatalogState.Success, summary.StartupCatalogState);
			catalog.UpdateMainThread();
			Assert.Equal("Unsaved refresh", Assert.Single(((IToolCatalog)catalog).Items).Name);
			Assert.Equal(savedData, FileReference.ReadAllBytes(_configFile));
			Assert.Equal(savedData, FileTransaction.ReadAllBytes(_configFile));
			(Exception actual, string message) = await logger.WarningLogged.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.Same(failure, actual);
			Assert.Contains("Unable to save refreshed catalog state", message, StringComparison.Ordinal);
			Assert.Contains(_configFile.FullName, message, StringComparison.Ordinal);

			tools[0] = MakeTool(toolId, "Latest refresh", latest: MakeMarketplaceDeployment());
			Volatile.Write(ref failWrites, false);
			Assert.Equal(ToolCatalogRefreshResult.Success,
				await catalog.RequestUpdateAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(10)));
			catalog.UpdateMainThread();
			Assert.Equal("Latest refresh", Assert.Single(((IToolCatalog)catalog).Items).Name);
			using JsonDocument saved = JsonDocument.Parse(FileReference.ReadAllBytes(_configFile));
			Assert.Equal("Latest refresh", Assert.Single(saved.RootElement.GetProperty("items").EnumerateArray()).GetProperty("name").GetString());
			Assert.False(File.Exists(_configFile.FullName + ".incoming"));
			await catalog.StopAsync(CancellationToken.None);
			await sentry.FlushAsync();
			Assert.Empty(sentry.Transport.Events);
			Assert.Single(sentry.Transport.Transactions
				.SelectMany(transaction => transaction.GetProperty("spans").EnumerateArray())
				.Where(span => span.GetProperty("op").GetString() == "catalog.persist" && span.GetProperty("status").GetString() == "internal_error"));
		}

		[Theory]
		[InlineData("io")]
		[InlineData("access")]
		[InlineData("programming")]
		[InlineData("cancellation")]
		public async Task RefreshStateSavePreservesOtherFailures(string failureKind)
		{
			Exception failure = failureKind switch
			{
				"io" => new IOException("Other I/O failure"),
				"access" => new UnauthorizedAccessException("Access denied"),
				"programming" => new InvalidOperationException("Invalid state"),
				"cancellation" => new OperationCanceledException(),
				_ => throw new ArgumentException("Unknown failure", nameof(failureKind))
			};
			bool failWrites = true;
			await using ToolCatalog catalog = CreateCatalogWithStateWriter((file, data, token) => failWrites
				? Task.FromException(failure) : FileTransaction.WriteAllBytesAsync(file, data, token));
			try
			{
				MethodInfo pollMethod = typeof(ToolCatalog).GetMethod("PollForUpdatesOnceAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
				Task poll = Assert.IsAssignableFrom<Task>(pollMethod.Invoke(catalog, new object[] { CancellationToken.None }));
				Assert.Same(failure, await Record.ExceptionAsync(() => poll));
			}
			finally
			{
				failWrites = false;
			}
		}
	}
}
