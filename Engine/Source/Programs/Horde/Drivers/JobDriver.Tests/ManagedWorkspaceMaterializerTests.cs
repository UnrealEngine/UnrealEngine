// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce.Fixture;
using HordeCommon.Rpc.Messages;
using JobDriver.Execution;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;
using SyncOptions = JobDriver.Execution.SyncOptions;

namespace JobDriver.Tests;

[TestClass]
public class ManagedWorkspaceMaterializerTests : BasePerforceFixtureTest
{
	private static Tracer NoOpTracer { get; } = TracerProvider.Default.GetTracer("NoOp");

	[TestMethod]
	[DataRow(true, DisplayName = "Get logger before sync")]
	[DataRow(false, DisplayName = "Get logger after sync")]
	public async Task Logger_RelativeDepotPath_Async(bool getLoggerBeforeSync)
	{
		using ManagedWorkspaceMaterializer pm = await CreateMwmAsync(PerforceSnapshot.FooMain);
		TestLogger baseLogger = new();
		ILogger materializerLogger;
		
		if (getLoggerBeforeSync)
		{
			materializerLogger = pm.GetLogger(baseLogger);
			await pm.SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, -1, new SyncOptions(), CancellationToken.None);
		}
		else
		{
			await pm.SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, -1, new SyncOptions(), CancellationToken.None);
			materializerLogger = pm.GetLogger(baseLogger);
		}

		Assert.AreNotEqual(baseLogger, materializerLogger);
		FileReference source = FileReference.Combine(pm.SyncDir, "Sub1", "Sub2", "MyFile.txt");
		LogValue fileValue = LogValue.SourceFile(source, source.GetFileName());
		materializerLogger.LogError(KnownLogEvents.Compiler, "Testing path resolution {File}", fileValue);
		Assert.AreEqual(1, baseLogger.Entries.Count);

		if (baseLogger.Entries[0].State is JsonLogEvent jle)
		{
			JsonDocument document = JsonDocument.Parse(jle.Data);
			JsonElement fileElement = document.RootElement.GetProperty("properties").GetProperty("File");
			Assert.AreEqual("MyFile.txt", fileElement.GetProperty("$text").GetString());
			Assert.AreEqual("Sub1/Sub2/MyFile.txt", fileElement.GetProperty("relativePath").GetString());
			Assert.AreEqual("//Foo/Main/Sub1/Sub2/MyFile.txt@9", fileElement.GetProperty("depotPath").GetString());
		}
		else
		{
			Assert.Fail("Unable to find JsonLogEvent");
		}
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_RemovesOnlyTrackedFilesAsync()
	{
		using ManagedWorkspaceMaterializer mwm = await CreateMwmAsync(PerforceSnapshot.FooMain);
		await mwm.SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, -1, new SyncOptions(), CancellationToken.None);

		// A file we know is in the workspace, plus a local-only file that isn't tracked
		FileReference trackedFile = FileReference.Combine(mwm.SyncDir, "main.cpp");
		FileReference untrackedFile = FileReference.Combine(mwm.SyncDir, "untracked.txt");
		await File.WriteAllTextAsync(untrackedFile.FullName, "untracked content");

		HashSet<FileReference> candidates = new() { trackedFile, untrackedFile };

		// Act - PreserveTrackedFilesAsync uses ManagedWorkspace's cached have-table (FilterTrackedFiles)
		TestLogger log = new();
		int preserved = await mwm.PreserveTrackedFilesAsync(candidates, log, CancellationToken.None);

		// Assert - tracked file is preserved (removed from the delete set), untracked file remains
		Assert.AreEqual(1, preserved, "Only the tracked file should be preserved");
		Assert.DoesNotContain(trackedFile, candidates, "Tracked file should be removed from the cleanup set");
		Assert.Contains(untrackedFile, candidates, "Untracked file should remain in the cleanup set");
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_EmptySetReturnsZeroAsync()
	{
		using ManagedWorkspaceMaterializer mwm = await CreateMwmAsync(PerforceSnapshot.FooMain);
		await mwm.SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, -1, new SyncOptions(), CancellationToken.None);

		HashSet<FileReference> candidates = new();

		// Act
		TestLogger log = new();
		int preserved = await mwm.PreserveTrackedFilesAsync(candidates, log, CancellationToken.None);

		// Assert - nothing to preserve, set stays empty
		Assert.AreEqual(0, preserved, "Empty candidate set preserves nothing");
		Assert.AreEqual(0, candidates.Count, "Candidate set should remain empty");
	}

	[TestMethod]
	public async Task Finalize_WithConfiguredCacheLimit_PurgesCacheAsync()
	{
		// Exercises the wiring the parsing/purge-primitive tests don't cover: a configured limit (the workspace
		// 'maxCacheSize' method key) must flow through FinalizeAsync into a ManagedWorkspace purge. maxCacheSize=0
		// means "trim everything", so the content cache must be empty afterwards.
		using ManagedWorkspaceMaterializer mwm = await CreateMwmAsync(PerforceSnapshot.FooMain, method: "name=managedWorkspace&maxCacheSize=0");

		// Syncing CL 7 then CL 1 leaves CL 7's file contents behind in the workspace content cache.
		await mwm.SyncAsync(7, -1, new SyncOptions(), CancellationToken.None);
		await mwm.SyncAsync(1, -1, new SyncOptions(), CancellationToken.None);

		string cacheDir = DirectoryReference.Combine(mwm.BaseDir, "Cache").FullName;
		Assert.IsTrue(Directory.Exists(cacheDir) && Directory.GetFiles(cacheDir, "*", SearchOption.AllDirectories).Length > 0,
			"Precondition: the content cache should be populated before finalize");

		// Act
		await mwm.FinalizeAsync(CancellationToken.None);

		// Assert - the configured limit reached the purge and evicted everything.
		Assert.AreEqual(0, Directory.GetFiles(cacheDir, "*", SearchOption.AllDirectories).Length,
			"Content cache should be empty after finalize with maxCacheSize=0");
	}

	private async Task<ManagedWorkspaceMaterializer> CreateMwmAsync(string stream, string? dataDir = null, string? identifier = "mwmTest", string[]? view = null, string? method = null)
	{
		ILogger logger = LoggerFactory.CreateLogger("MWM");
		RpcAgentWorkspace raw = new ()
		{
			ServerAndPort = PerforceConnection.ServerAndPort,
			UserName = PerforceConnection.UserName,
			Password = PerforceConnection.Settings.Password,
			Identifier = $"{TestGuid}-{identifier}",
			Stream = stream,
			Method = method ?? "",
			MinScratchSpace = 1
		};
		raw.View.AddRange(view ?? []);
		return await ManagedWorkspaceMaterializer.CreateAsync(raw, dataDir is null ? TempDir : new DirectoryReference(dataDir), false, true, NoOpTracer, logger, CancellationToken.None);
	}
}

