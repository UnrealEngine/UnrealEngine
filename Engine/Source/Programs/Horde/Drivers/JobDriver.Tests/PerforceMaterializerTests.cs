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
using EpicGames.Perforce;
using EpicGames.Perforce.Fixture;
using HordeCommon.Rpc.Messages;
using JobDriver.Execution;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using OpenTelemetry.Trace;
using SyncOptions = JobDriver.Execution.SyncOptions;

namespace JobDriver.Tests;

public record TestLoggerEntry(LogLevel LogLevel, EventId EventId, object? State);
public class TestLogger : ILogger
{
	public List<TestLoggerEntry> Entries { get; } = [];
	public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
	{
		Entries.Add(new TestLoggerEntry(logLevel, eventId, state));
	}

	public bool IsEnabled(LogLevel logLevel) => true;
	public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
}

/// <summary>
/// Logger wrapper that captures formatted messages while delegating to an inner logger.
/// </summary>
public class LogCapture : ILogger
{
	private readonly ILogger _inner;
	public List<string> Messages { get; } = [];

	public LogCapture(ILogger inner) => _inner = inner;

	public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
	{
		Messages.Add(formatter(state, exception));
		_inner.Log(logLevel, eventId, state, exception, formatter);
	}

	public bool IsEnabled(LogLevel logLevel) => _inner.IsEnabled(logLevel);
	public IDisposable? BeginScope<TState>(TState state) where TState : notnull => _inner.BeginScope(state);
}

[TestClass]
public class PerforceMaterializerTests : BasePerforceFixtureTest
{
	private static Tracer NoOpTracer { get; } = TracerProvider.Default.GetTracer("NoOp");
	private static int s_idCounter = 0;
	private readonly (string clientFile, long size, string digest, string content) _untrackedFile = ("random.txt", 11, "3E25960A79DBC69B674CD4EC67A72C62", "Hello world");

	[TestMethod]
	public async Task WalkChangeListsWithReusedMaterializerAsync()
	{
		CancellationToken ct = CancellationToken.None;
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		List<WorkspaceState> states = new(PerforceSnapshot.FooMainStates);
		states.AddRange(states.SkipLast(1).Reverse());
		foreach (WorkspaceState ss in states)
		{
			await pm.SyncAsync(ss.Cl, ss.ShelvedCl, new SyncOptions() { RemoveUntracked = false }, ct);
			PerforceSnapshot.GetSnapshot().GetStream(ss.Stream).GetWorkspace(ss.Cl, ss.ShelvedCl).AssertDepotFiles(pm.SyncDir.FullName);
			await pm.FinalizeAsync(ct);
		}
	}

	[TestMethod]
	[Ignore] // Disabled for now as it mutates the stream. Need to obliterate after submit, or similar kind of restore
	public async Task Submit_Async()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		
		await pm.SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, -1, new SyncOptions(), CancellationToken.None);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(7).AssertDepotFiles(pm.SyncDir.FullName);
		await SubmitFileAsync(pm, "Adding new file", "hello.txt", "Hello world!");
		await pm.FinalizeAsync(CancellationToken.None);
	}

	[TestMethod]
	[DataRow(true, DisplayName = "Get logger before sync")]
	[DataRow(false, DisplayName = "Get logger after sync")]
	public async Task Logger_RelativeDepotPath_Async(bool getLoggerBeforeSync)
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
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
	[DataRow(PerforceSnapshot.FooMain, IWorkspaceMaterializer.LatestChangeNumber, 9)]
	[DataRow(PerforceSnapshot.FooMain, IWorkspaceMaterializer.LatestChangeNumber, 9, true)]
	[DataRow(PerforceSnapshot.FooMainSparseDev, IWorkspaceMaterializer.LatestChangeNumber, 9)]
	[DataRow(PerforceSnapshot.FooMainSparseDev, 13, 13)]
	public async Task Sync_Async(string streamName, int changeNum, int expectedChangeNum, bool syncTwice = false)
	{
		using PerforceMaterializer pm = CreatePm(streamName);
		
		await pm.SyncAsync(changeNum, -1, new SyncOptions(), CancellationToken.None);
		if (syncTwice)
		{
			await pm.SyncAsync(changeNum, -1, new SyncOptions(), CancellationToken.None);
		}
		PerforceSnapshot.GetSnapshot().GetStream(streamName).GetWorkspace(expectedChangeNum).AssertDepotFiles(pm.SyncDir.FullName);
		await pm.FinalizeAsync(CancellationToken.None);

		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(CancellationToken.None);
		Assert.AreEqual(expectedChangeNum, state!.Changelist);
	}

	[TestMethod]
	public async Task Sync_RemoveUntracked_Async()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		WorkspaceState ws = PerforceSnapshot.Main(2) with
		{
			RemoveUntracked = true,
			OnPostSync = () => SimulateWorkspaceChanges(pm.SyncDir.FullName)
		};
		await SyncToStateAsync(pm, ws, CancellationToken.None);
	}
	
	[TestMethod]
	public async Task Sync_KeepUntracked_Async()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		string addedFile = $"{pm.SyncDir.FullName}/Data/added.txt";
		WorkspaceState ws = PerforceSnapshot.Main(2) with
		{
			RemoveUntracked = false,
			OnPostSync = () => { File.WriteAllText(addedFile, "New file"); }
		};
		await SyncToStateAsync(pm, ws, CancellationToken.None);
		
		// Verify file is *not* cleaned up by materializer
		Assert.AreEqual("New file", await File.ReadAllTextAsync(addedFile));
	}
	
	[TestMethod]
	public async Task Conform_RemoveUntracked_Async()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(2, -1, new SyncOptions(), CancellationToken.None);
		SimulateWorkspaceChanges(pm.SyncDir.FullName);
		
		await pm.ConformAsync(true, CancellationToken.None);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).AssertDepotFiles(pm.SyncDir.FullName);
	}
	
	[TestMethod]
	public async Task Conform_KeepUntracked_Async()
	{
		// Arrange
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(5, -1, new SyncOptions(), CancellationToken.None);
		await File.WriteAllTextAsync(Path.Join(pm.SyncDir.FullName, _untrackedFile.clientFile), _untrackedFile.content);
		
		// Act
		await pm.ConformAsync(false, CancellationToken.None);
		
		// Assert
		HashSet<WorkspaceFile> expectedWorkspaceFiles = new (PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).Files); // Copy set
		HashSet<WorkspaceFile> actualLocalFiles = PerforceSnapshot.GetLocalFileSet(pm.SyncDir.FullName);
		expectedWorkspaceFiles.Add(WorkspaceFile.Create(_untrackedFile.clientFile, _untrackedFile.content));
		WorkspaceSnapshot.AssertFileSets(actualLocalFiles, expectedWorkspaceFiles);
	}
	
	[TestMethod]
	[DataRow(true, DisplayName = "Remove untracked files")]
	[DataRow(false, DisplayName = "Keep untracked files")]
	public async Task Conform_EndToEnd_Async(bool removeUntrackedFiles )
	{
		string identifier = "end-to-end";
		RpcAgentWorkspace raw = new ()
		{
			ServerAndPort = PerforceConnection.ServerAndPort,
			UserName = PerforceConnection.UserName,
			Password = PerforceConnection.Settings.Password,
			Identifier = $"{TestGuid}-{identifier}",
			Stream = PerforceSnapshot.FooMain,
			Method = "name=perforce"
		};
		
		using PerforceMaterializer pm = CreatePm(raw.Stream, dataDir: Path.Join(TempDir.FullName, raw.Identifier), identifier: raw.Identifier);
		await pm.SyncAsync(2, -1, new SyncOptions(), CancellationToken.None);
		SimulateWorkspaceChanges(pm.SyncDir.FullName);
		
		ILogger logger = LoggerFactory.CreateLogger("PM");
		ServiceCollection services = [];
		services.AddSingleton<ILogger<PerforceMaterializer>>(x => LoggerFactory.CreateLogger<PerforceMaterializer>());
		services.AddSingleton<Tracer>(x => NoOpTracer);
		IServiceProvider serviceProvider = services.BuildServiceProvider();
		List<IWorkspaceMaterializerFactory> factories = [new PerforceMaterializerFactory(serviceProvider)];
		
		await PerforceExecutor.ConformMaterializersAsync(factories, TempDir, [raw], removeUntrackedFiles, [], NoOpTracer, logger, CancellationToken.None);
	}

	[TestMethod]
	public async Task Conform_WithDeletedClient_ShouldStillClean_Async()
	{
		// Arrange: Sync first, then delete the client, simulating a stale/deleted client
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(2, -1, new SyncOptions(), CancellationToken.None);
		await pm.FinalizeAsync(CancellationToken.None);

		// Delete the client to simulate a stale client scenario
		await pm.DeleteClientForTestAsync(CancellationToken.None);
		
		// Pollute the workspace with an untracked file
		await File.WriteAllTextAsync(Path.Join(pm.SyncDir.FullName, _untrackedFile.clientFile), _untrackedFile.content);

		// Act: Conform with removeUntrackedFiles=true (which triggers CleanAsync)
		// This should recreate the client and successfully clean
		await pm.ConformAsync(true, CancellationToken.None);

		// Assert: Workspace should be valid
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).AssertDepotFiles(pm.SyncDir.FullName);
	}

	[TestMethod]
	public async Task Sync_WithChangedClientName_ShouldFlushNotWipe_Async()
	{
		CancellationToken ct = CancellationToken.None;
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// Step 1: Sync to CL 2 and finalize so state is saved to disk
		await pm.SyncAsync(2, -1, new SyncOptions { RemoveUntracked = false }, ct);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(2).AssertDepotFiles(pm.SyncDir.FullName);
		await pm.FinalizeAsync(ct);

		// Step 2: Write a marker file into the workspace directory
		string markerPath = Path.Join(pm.SyncDir.FullName, "_edge_test_marker.txt");
		await File.WriteAllTextAsync(markerPath, "marker", ct);
		Assert.IsTrue(File.Exists(markerPath));

		// Step 3: Tamper with the client name in State.json to simulate an edge server switch
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(state);
		state = state with { Client = "Horde+PM+FAKE+id+fakeEdge" };
		string stateFilePath = Path.Join(pm.BaseDir.FullName, "State.json");
		await File.WriteAllTextAsync(stateFilePath, JsonSerializer.Serialize(state, new JsonSerializerOptions { WriteIndented = true }), ct);

		// Step 4: Sync to CL 5  - edge server switch should flush, not wipe
		await pm.SyncAsync(5, -1, new SyncOptions { RemoveUntracked = false }, ct);

		// Step 5: Assert the marker file still exists (workspace was NOT wiped, only flushed)
		Assert.IsTrue(File.Exists(markerPath));
	}

	[TestMethod]
	public async Task Sync_WithChangedClientNameAfterFinalizedPreflight_ShouldFlushNotWipe_Async()
	{
		// Finalize a preflight so the clean state retains its shelved changelist but no dirty files.
		CancellationToken ct = CancellationToken.None;
		LogCapture log = new(LoggerFactory.CreateLogger("PM"));
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain, logger: log);

		await pm.SyncAsync(7, 8, new SyncOptions { RemoveUntracked = false }, ct);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(7, 8).AssertDepotFiles(pm.SyncDir.FullName);
		await pm.FinalizeAsync(ct);

		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(state);
		Assert.AreEqual(PerforceMaterializer.TransactionStatus.Clean, state!.Status);
		Assert.AreEqual(7, state.Changelist);
		Assert.AreEqual(8, state.ShelvedChangelist);
		Assert.AreEqual(0, state.DirtyFiles.Count);

		string markerPath = Path.Join(pm.SyncDir.FullName, "_finalized_preflight_marker.txt");
		await File.WriteAllTextAsync(markerPath, "marker", ct);

		// Change only the persisted client name to simulate an edge server switch.
		state = state with { Client = "Horde+PM+FAKE+id+fakeEdge" };
		string stateFilePath = Path.Join(pm.BaseDir.FullName, "State.json");
		await File.WriteAllTextAsync(stateFilePath, JsonSerializer.Serialize(state, new JsonSerializerOptions { WriteIndented = true }), ct);

		log.Messages.Clear();

		await pm.SyncAsync(9, 8, new SyncOptions { RemoveUntracked = false }, ct);

		Assert.IsFalse(log.Messages.Any(m => m.Contains("Deleting local workspace files", StringComparison.Ordinal)));
		Assert.IsTrue(File.Exists(markerPath));

		File.Delete(markerPath);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9, 8).AssertDepotFiles(pm.SyncDir.FullName);

		await pm.FinalizeAsync(ct);
		PerforceMaterializer.State? finalState = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(finalState);
		Assert.AreEqual(PerforceMaterializer.TransactionStatus.Clean, finalState!.Status);
		Assert.AreEqual(9, finalState.Changelist);
		Assert.AreEqual(8, finalState.ShelvedChangelist);
		Assert.AreEqual(0, finalState.DirtyFiles.Count);
	}

	[TestMethod]
	public async Task Sync_WithChangedClientNameAndDirtyFiles_ShouldRevertAndSync_Async()
	{
		CancellationToken ct = CancellationToken.None;
		LogCapture log = new(LoggerFactory.CreateLogger("PM"));
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain, logger: log);

		// Sync to CL 2 and finalize so state is saved to disk
		await pm.SyncAsync(2, -1, new SyncOptions { RemoveUntracked = false }, ct);
		await pm.FinalizeAsync(ct);

		// Write a marker file to later verify the workspace was not wiped
		string markerPath = Path.Join(pm.SyncDir.FullName, "_edge_dirty_marker.txt");
		await File.WriteAllTextAsync(markerPath, "marker", ct);

		// Simulate an edge switch with an applied preflight overlay recorded in DirtyFiles.
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(state);
		string oldClientName = "Horde+PM+FAKE+id+fakeEdge";
		string relativePath = PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(2).Files.First().Path;
		state = state with
		{
			Client = oldClientName,
			Status = PerforceMaterializer.TransactionStatus.Clean,
			ShelvedChangelist = 8,
			DirtyFiles = [new PerforceMaterializer.WorkspaceFile($"//{oldClientName}/{relativePath}", Path.Join(pm.SyncDir.FullName, relativePath))]
		};
		string stateFilePath = Path.Join(pm.BaseDir.FullName, "State.json");
		await File.WriteAllTextAsync(stateFilePath, JsonSerializer.Serialize(state, new JsonSerializerOptions { WriteIndented = true }), ct);

		log.Messages.Clear();

		// Dirty files should be restored through the remapped client without wiping the workspace.
		await pm.SyncAsync(5, -1, new SyncOptions { RemoveUntracked = false }, ct);

		Assert.IsFalse(log.Messages.Any(m => m.Contains("Deleting local workspace files", StringComparison.Ordinal)));
		Assert.IsTrue(File.Exists(markerPath));

		File.Delete(markerPath);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(5).AssertDepotFiles(pm.SyncDir.FullName);
	}

	[TestMethod]
	public async Task Sync_WithChangedClientNameAndStream_ShouldWipe_Async()
	{
		CancellationToken ct = CancellationToken.None;
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// Step 1: Sync to CL 2 and finalize so state is saved to disk
		await pm.SyncAsync(2, -1, new SyncOptions { RemoveUntracked = false }, ct);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(2).AssertDepotFiles(pm.SyncDir.FullName);
		await pm.FinalizeAsync(ct);

		// Step 2: Write a marker file into the workspace directory
		string markerPath = Path.Join(pm.SyncDir.FullName, "_edge_test_marker.txt");
		await File.WriteAllTextAsync(markerPath, "marker", ct);
		Assert.IsTrue(File.Exists(markerPath));

		// Step 3: Tamper with both client name AND stream to simulate a genuine workspace change
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(state);
		state = state with { Client = "Horde+PM+FAKE+id+fakeEdge", Stream = "//Foo/OtherStream" };
		string stateFilePath = Path.Join(pm.BaseDir.FullName, "State.json");
		await File.WriteAllTextAsync(stateFilePath, JsonSerializer.Serialize(state, new JsonSerializerOptions { WriteIndented = true }), ct);

		// Step 4: Sync  - the combined changes should trigger isDirty and wipe the workspace
		await pm.SyncAsync(5, -1, new SyncOptions { RemoveUntracked = false }, ct);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(5).AssertDepotFiles(pm.SyncDir.FullName);

		// Step 5: Assert the marker file was deleted (workspace was wiped because isDirty was true)
		Assert.IsFalse(File.Exists(markerPath));
	}

	[TestMethod]
	[DataRow("version", "version mismatch", DisplayName = "State written by an incompatible version")]
	[DataRow("status", "previous transaction did not complete", DisplayName = "Previous transaction did not complete")]
	[DataRow("identifier", "identifier mismatch", DisplayName = "Workspace identifier changed")]
	[DataRow("stream", "stream mismatch", DisplayName = "Stream changed")]
	[DataRow("changelist", "no valid changelist", DisplayName = "No valid changelist in state")]
	[DataRow("missing", "missing state", DisplayName = "No state at all")]
	public async Task Sync_WithGenuineDirtyCause_ShouldStillWipe_Async(string cause, string expectedReason)
	{
		// Each incompatible state also carries a historical shelf and an edge-switched client.
		CancellationToken ct = CancellationToken.None;
		LogCapture log = new(LoggerFactory.CreateLogger("PM"));
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain, logger: log);

		await pm.SyncAsync(2, -1, new SyncOptions { RemoveUntracked = false }, ct);
		await pm.FinalizeAsync(ct);

		string markerPath = Path.Join(pm.SyncDir.FullName, "_edge_wipe_marker.txt");
		await File.WriteAllTextAsync(markerPath, "marker", ct);

		string stateFilePath = Path.Join(pm.BaseDir.FullName, "State.json");
		if (cause == "missing")
		{
			File.Delete(stateFilePath);
		}
		else
		{
			PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
			Assert.IsNotNull(state);
			state = state with { Client = "Horde+PM+FAKE+id+fakeEdge", ShelvedChangelist = 8 };
			state = cause switch
			{
				"version" => state with { Version = PerforceMaterializer.CurrentStateVersion - 1 },
				"status" => state with { Status = PerforceMaterializer.TransactionStatus.Dirty },
				"identifier" => state with { Identifier = "some-other-workspace" },
				"stream" => state with { Stream = "//Foo/OtherStream" },
				"changelist" => state with { Changelist = -1 },
				_ => throw new ArgumentException($"Unhandled cause '{cause}'", nameof(cause))
			};
			await File.WriteAllTextAsync(stateFilePath, JsonSerializer.Serialize(state, new JsonSerializerOptions { WriteIndented = true }), ct);
		}

		log.Messages.Clear();

		await pm.SyncAsync(5, -1, new SyncOptions { RemoveUntracked = false }, ct);

		Assert.IsTrue(log.Messages.Any(m => m.Contains("Deleting local workspace files", StringComparison.Ordinal)));
		Assert.IsTrue(log.Messages.Any(m => m.Contains("Wiping the workspace and re-syncing from scratch", StringComparison.Ordinal) && m.Contains(expectedReason, StringComparison.Ordinal)));
		Assert.IsFalse(File.Exists(markerPath));
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(5).AssertDepotFiles(pm.SyncDir.FullName);
	}

	[TestMethod]
	public async Task Sync_EdgeSwitch_StreamViewChanged_ShouldSyncMissingFiles_Async()
	{
		// Regression: when the stream view changed (a new share/import path appeared) and the agent moves
		// to a different edge server, the blanket "p4 sync -k @oldCL" flush claims the new edge already has
		// every file in the CURRENT view - including paths whose files were never physically synced. The
		// final sync then skips those files. The fix must clear the have records for unrecognised view
		// paths so the final sync restores them, without wiping or full-resyncing the workspace.
		//
		// COVERAGE NOTE: this sets StreamView = null and specifically exercises the upgrade/no-previous-
		// view fallback branch (!havePreviousView). The import-bearing fixture test below separately drives
		// the real ChangeView command sequence for forward/backward pin moves and pin add/remove transitions.
		// Newly-added/removed view paths remain covered by the existing unpinned tests and pure helpers.
		CancellationToken ct = CancellationToken.None;
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// Sync to CL 9 and finalize so state (incl. the stream view) is persisted.
		await pm.SyncAsync(9, -1, new SyncOptions { RemoveUntracked = false }, ct);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).AssertDepotFiles(pm.SyncDir.FullName);
		await pm.FinalizeAsync(ct);

		// Untracked marker to prove the workspace is not wiped.
		string markerPath = Path.Join(pm.SyncDir.FullName, "_new_path_marker.txt");
		await File.WriteAllTextAsync(markerPath, "marker", ct);

		// Simulate a view path the new edge has never physically synced: delete a tracked file from disk
		// while the (stale) have table still claims it is present.
		string relativePath = PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).Files.First().Path;
		string missingFile = Path.Join(pm.SyncDir.FullName, relativePath);
		Assert.IsTrue(File.Exists(missingFile));
		File.SetAttributes(missingFile, FileAttributes.Normal); // Perforce syncs files read-only on Windows; clear before delete
		File.Delete(missingFile);

		// Tamper State.json: edge-server switch (new client) + a stale view hash with no recorded view, so
		// the materializer cannot account for the path and must clear its have records before the final sync.
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(state);
		state = state with { Client = "Horde+PM+FAKE+id+fakeEdge", StreamView = null, StreamViewHash = "stale-force-view-change" };
		string stateFilePath = Path.Join(pm.BaseDir.FullName, "State.json");
		await File.WriteAllTextAsync(stateFilePath, JsonSerializer.Serialize(state, new JsonSerializerOptions { WriteIndented = true }), ct);

		// Re-sync to the same CL across the simulated edge switch.
		await pm.SyncAsync(9, -1, new SyncOptions { RemoveUntracked = false }, ct);

		// The missing file must be restored (previously skipped due to have-table poisoning) and the
		// workspace must not have been wiped.
		Assert.IsTrue(File.Exists(missingFile), "File for the unrecognised view path should be re-synced after the edge switch");
		Assert.IsTrue(File.Exists(markerPath), "Workspace should not be wiped on edge switch");

		File.Delete(markerPath);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).AssertDepotFiles(pm.SyncDir.FullName);
	}

	[TestMethod]
	public async Task Sync_EdgeRecreation_ChangeViewPinTransitions_ReconcileDiskExactly_Async()
	{
		// Exercise the real production data shape and p4 command sequence: pins exist only in ChangeView,
		// the client is recreated with an empty have table, and the workspace files survive the edge hop.
		// The fixture history deliberately contains adds, deletes, edits, and a rename across CL 4 -> 9.
		CancellationToken ct = CancellationToken.None;
		string streamName = $"//Foo/PinReconcile-{TestGuid}";
		const string Identifier = "pin-reconcile";
		const string MarkerFile = "_pin_reconcile_marker.txt";
		PerforceMaterializer? pm = null;

		async Task RecreateAtPinAsync(long? pin, int expectedWorkspaceCl, bool simulateLegacyState = false)
		{
			Assert.IsNotNull(pm);
			await pm.FinalizeAsync(ct);
			if (simulateLegacyState)
			{
				PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
				Assert.IsNotNull(state);
				state = state with
				{
					StreamChangeView = null,
					StreamViewHash = PerforceMaterializer.ComputeStreamViewHash(state.StreamView),
				};
				string stateFilePath = Path.Join(pm.BaseDir.FullName, "State.json");
				await File.WriteAllTextAsync(stateFilePath, JsonSerializer.Serialize(state, new JsonSerializerOptions { WriteIndented = true }), ct);
			}
			await pm.DeleteClientForTestAsync(ct); // new edge/client starts with no have table
			pm.Dispose();
			pm = null;

			await UpdatePinnedTestStreamAsync(streamName, pin, ct);
			pm = CreatePm(streamName, identifier: Identifier);
			await pm.SyncAsync(9, -1, new SyncOptions { RemoveUntracked = false }, ct);

			HashSet<WorkspaceFile> actualFiles = PerforceSnapshot.GetLocalFileSet(pm.SyncDir.FullName);
			Assert.AreEqual(1, actualFiles.RemoveWhere(x => x.Path == MarkerFile));
			HashSet<WorkspaceFile> expectedFiles = PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(expectedWorkspaceCl).Files;
			WorkspaceSnapshot.AssertFileSets(actualFiles, expectedFiles);
		}

		try
		{
			await UpdatePinnedTestStreamAsync(streamName, 4, ct);
			pm = CreatePm(streamName, identifier: Identifier);
			await pm.SyncAsync(9, -1, new SyncOptions { RemoveUntracked = false }, ct);
			PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(4).AssertDepotFiles(pm.SyncDir.FullName);
			await File.WriteAllTextAsync(Path.Join(pm.SyncDir.FullName, MarkerFile), "marker", ct);

			await RecreateAtPinAsync(9, 9, simulateLegacyState: true); // one-time upgrade decontamination
			await RecreateAtPinAsync(4, 4);    // rollback: stale shared.h/moredata.txt must be deleted
			await RecreateAtPinAsync(9, 9);    // forward pin move with a known previous ChangeView
			await RecreateAtPinAsync(4, 4);    // rollback: stale shared.h/moredata.txt must be deleted
			await RecreateAtPinAsync(null, 9); // pin removed: common.h must be deleted, newer files fetched
			await RecreateAtPinAsync(4, 4);    // pin added below marker: same exact rollback repair
		}
		finally
		{
			if (pm != null)
			{
				try
				{
					await pm.DeleteClientForTestAsync(ct);
				}
				finally
				{
					pm.Dispose();
				}
			}
			await DeleteTestStreamAsync(streamName, ct);
		}
	}

	[TestMethod]
	public async Task Sync_EdgeSwitch_PureUpgradeOldState_TrustsFlush_NoMassResync_Async()
	{
		// Rollout safety (the deliberate counterpart to the test above). On the FIRST post-deploy edge
		// switch on a machine still holding OLD-format state - no StreamViewHash AND no StreamView, because
		// this build is the first to write them - there is NO prior view baseline to diff against. The
		// materializer must NOT clear have records for every view path: doing so would make the final sync
		// re-download the ENTIRE workspace, across the whole fleet at once. Instead it trusts the blanket
		// "p4 sync -k @oldCL" flush and records a new-format baseline for next time.
		//
		// This is the same setup as Sync_EdgeSwitch_StreamViewChanged_ShouldSyncMissingFiles_Async, with one
		// difference: there the tampered StreamViewHash is a non-empty STALE value (a *detected* change, so
		// have records are cleared and the missing file is restored); here it is NULL (a pure upgrade, no
		// signal of change), so have records are left intact and the deleted file is intentionally NOT
		// restored. The opposite outcomes pin down the detectedRealViewChange gate.
		CancellationToken ct = CancellationToken.None;
		LogCapture log = new(LoggerFactory.CreateLogger("PM"));
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain, logger: log);

		// Sync to CL 9 and finalize so state is persisted.
		await pm.SyncAsync(9, -1, new SyncOptions { RemoveUntracked = false }, ct);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).AssertDepotFiles(pm.SyncDir.FullName);
		await pm.FinalizeAsync(ct);

		// Untracked marker to prove the workspace is not wiped.
		string markerPath = Path.Join(pm.SyncDir.FullName, "_pure_upgrade_marker.txt");
		await File.WriteAllTextAsync(markerPath, "marker", ct);

		// Delete a tracked file from disk while the (stale) have table still claims it is present.
		string relativePath = PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).Files.First().Path;
		string missingFile = Path.Join(pm.SyncDir.FullName, relativePath);
		Assert.IsTrue(File.Exists(missingFile));
		File.SetAttributes(missingFile, FileAttributes.Normal); // Perforce syncs files read-only on Windows; clear before delete
		File.Delete(missingFile);

		// Tamper State.json into the OLD pre-view format: edge-server switch (new client) AND no view
		// baseline at all - StreamView null AND StreamViewHash null. This is the pure-upgrade case.
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(state);
		state = state with { Client = "Horde+PM+FAKE+id+fakeEdge", StreamView = null, StreamViewHash = null, ImportsWithCLs = null };
		string stateFilePath = Path.Join(pm.BaseDir.FullName, "State.json");
		await File.WriteAllTextAsync(stateFilePath, JsonSerializer.Serialize(state, new JsonSerializerOptions { WriteIndented = true }), ct);

		log.Messages.Clear(); // isolate the upgrade re-sync below

		// Re-sync to the same CL across the simulated edge switch on old-format state.
		await pm.SyncAsync(9, -1, new SyncOptions { RemoveUntracked = false }, ct);

		// It must have taken the "trust the flush" upgrade branch and cleared NO have records.
		Assert.IsTrue(log.Messages.Any(m => m.Contains("trusting flush", StringComparison.Ordinal)),
			"Pure-upgrade edge switch should log that it trusts the flush instead of clearing have records");
		Assert.IsFalse(log.Messages.Any(m => m.Contains("#none", StringComparison.Ordinal)),
			"Pure-upgrade edge switch must NOT issue any 'sync -k #none' have-clear (that would force a fleet-wide re-sync)");

		// Because have records were left intact, the deleted file is intentionally NOT restored - this is
		// the trade-off that avoids the mass re-sync (contrast the detected-change test above).
		Assert.IsFalse(File.Exists(missingFile),
			"Pure-upgrade edge switch should trust the flush and NOT re-download the deleted file");

		// Workspace not wiped, and a new-format baseline is now persisted so the NEXT edge switch reconciles precisely.
		Assert.IsTrue(File.Exists(markerPath), "Workspace should not be wiped on edge switch");
		PerforceMaterializer.State? after = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(after);
		Assert.IsFalse(string.IsNullOrEmpty(after!.StreamViewHash), "New-format StreamViewHash should be recorded after the upgrade sync");
		Assert.IsNotNull(after.StreamView, "New-format StreamView should be recorded after the upgrade sync");

		File.Delete(markerPath);
	}

	[TestMethod]
	[DataRow(true, DisplayName = "Fresh sync")]
	[DataRow(false, DisplayName = "Subsequent sync")]
	public async Task Finalize_AlwaysRunsClean_Async(bool isFreshSync)
	{
		// FinalizeAsync should always run CleanAsync when RemoveUntracked=true,
		// even on a fresh sync, because the job/build step runs between SyncAsync and FinalizeAsync and may modify the workspace.
		LogCapture log = new(LoggerFactory.CreateLogger("PM"));
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain, logger: log);

		if (!isFreshSync)
		{
			await pm.SyncAsync(2, -1, new SyncOptions { RemoveUntracked = true }, CancellationToken.None);
			await pm.FinalizeAsync(CancellationToken.None);
		}

		await pm.SyncAsync(5, -1, new SyncOptions { RemoveUntracked = true }, CancellationToken.None);
		log.Messages.Clear();

		await pm.FinalizeAsync(CancellationToken.None);

		Assert.IsTrue(log.Messages.Any(m => m.Contains("Cleaning files", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task Conform_FreshState_SkipsClean_Async()
	{
		// ConformAsync with no prior state (fresh) should skip CleanAsync even when removeUntrackedFiles=true.
		LogCapture log = new(LoggerFactory.CreateLogger("PM"));
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain, logger: log);
		log.Messages.Clear();

		await pm.ConformAsync(true, CancellationToken.None);

		Assert.IsFalse(log.Messages.Any(m => m.Contains("Cleaning files", StringComparison.Ordinal)));
	}

	[TestMethod]
	public async Task Conform_ExistingState_RunsClean_Async()
	{
		// ConformAsync with existing state should run CleanAsync when removeUntrackedFiles=true.
		LogCapture log = new(LoggerFactory.CreateLogger("PM"));
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain, logger: log);

		// Establish state with a first sync+finalize
		await pm.SyncAsync(2, -1, new SyncOptions(), CancellationToken.None);
		await pm.FinalizeAsync(CancellationToken.None);
		log.Messages.Clear();

		await pm.ConformAsync(true, CancellationToken.None);

		Assert.IsTrue(log.Messages.Any(m => m.Contains("Cleaning files", StringComparison.Ordinal)));
	}

	[TestMethod]
	[DataRow("Platforms/...", "//Foo/Main/Platforms/... //MyComputer/Platforms/...")]
	[DataRow(" Platforms/...", "//Foo/Main/Platforms/... //MyComputer/Platforms/...")]
	[DataRow("/Engine/Build/...", "//Foo/Main/Engine/Build/... //MyComputer/Engine/Build/...")]
	[DataRow("-/Engine/Docs/...", "-//Foo/Main/Engine/Docs/... //MyComputer/Engine/Docs/...")]
	[DataRow("   -/Engine/Docs/...", "-//Foo/Main/Engine/Docs/... //MyComputer/Engine/Docs/...")]
	public void ConvertHordeViews(string hordeView, string expected)
	{
		string actual = PerforceMaterializer.ConvertHordeViewToClientView(hordeView, "//Foo/Main", "MyComputer");
		Assert.AreEqual(expected, actual);
	}

	[TestMethod]
	public async Task TestAllStatesAsync()
	{
		List<WorkspaceState> mainStates = new(PerforceSnapshot.FooMainStates);
		List<WorkspaceState> releaseStates = new(PerforceSnapshot.FooReleaseStates);
		
		mainStates = mainStates.Select(x => x with { RemoveUntracked = true }).ToList();
		releaseStates = releaseStates.Select(x => x with { RemoveUntracked = true }).ToList();
		
		WorkspaceState?[] localStates = [null, ..mainStates, ..releaseStates];
		WorkspaceState[] targetStates = [..mainStates, ..releaseStates];

		foreach (WorkspaceState? localState in localStates)
		{
			// Server state can only be empty or match the local state for now
			// This could theoretically differ, so checking as "serverStates = [..localStates]" would be more robust
			// But requires more (slightly expensive) checks 
			WorkspaceState?[] serverStates = [null, localState];
			foreach (WorkspaceState? serverState in serverStates)
			{
				foreach (WorkspaceState targetState in targetStates)
				{
					await SyncWithScenarioAsync(localState, serverState, targetState, CancellationToken.None);
				}
			}
		}
	}

	private record SyncScenario(WorkspaceState? LocalState, WorkspaceState? ServerState, WorkspaceState TargetState);

	private Task SyncWithScenarioAsync(WorkspaceState? localState, WorkspaceState? serverState, WorkspaceState targetState, CancellationToken cancellationToken)
	{
		return SyncWithScenarioAsync(new SyncScenario(localState, serverState, targetState), cancellationToken);
	}

	private async Task SyncWithScenarioAsync(SyncScenario scenario, CancellationToken cancellationToken)
	{
		RemoveTempDir();
		CreateTempDir();
		string id = $"pmTest-{s_idCounter++}";
        
		if (scenario.LocalState != null)
		{
			// Initialize a local state with files corresponding to given stream state, but delete the client
			using PerforceMaterializer pm = CreatePm(scenario.LocalState.Stream, identifier: id);
			await SyncToStateAsync(pm, scenario.LocalState, cancellationToken);
			await pm.DeleteClientForTestAsync(cancellationToken);
		}
		
		if (scenario.ServerState != null)
		{
			string stateDir = TempDir.FullName;
			string backupDir = TempDir.FullName + "-backup";
			if (Directory.Exists(stateDir))
			{
				// Save the original local state so the sync below cannot overwrite
				Directory.Move(stateDir, backupDir);
			}
			
			using PerforceMaterializer pm = CreatePm(scenario.ServerState.Stream, identifier: id);
			await SyncToStateAsync(pm, scenario.ServerState, cancellationToken);

			// Now that the workspace has been synced, reset the local files back
			DeletePerforceDir(stateDir);
			if (Directory.Exists(backupDir))
			{
				Directory.Move(backupDir, stateDir);
			}
		}

		{
			Console.WriteLine($" Local state: {scenario.LocalState}");
			Console.WriteLine($"Server state: {scenario.ServerState}");
			Console.WriteLine($"Target state: {scenario.TargetState}");
			Console.WriteLine("Syncing ...");
			using PerforceMaterializer pm = CreatePm(scenario.TargetState.Stream, identifier: id);
			await SyncToStateAsync(pm, scenario.TargetState, cancellationToken);
		}
	}

	private static async Task SyncToStateAsync(PerforceMaterializer pm, WorkspaceState state, CancellationToken cancellationToken)
	{
		state.OnPreSync?.Invoke();
		await pm.SyncAsync(state.Cl, state.ShelvedCl, new SyncOptions { RemoveUntracked = state.RemoveUntracked }, cancellationToken);
		PerforceSnapshot.GetSnapshot().GetStream(state.Stream).GetWorkspace(state.Cl, state.ShelvedCl).AssertDepotFiles(pm.SyncDir.FullName);

		state.OnPostSync?.Invoke(); // Perform imaginary file operations to workspace
		await pm.FinalizeAsync(cancellationToken);

		if (state.RemoveUntracked)
		{
			// Only verify files on disk if they are expected to be cleaned up.
			// Note that shelved CL is not checked for as state file/have-list does not represent that.
			// Materializer simply p4 prints those. 
			PerforceSnapshot.GetSnapshot().GetStream(state.Stream).GetWorkspace(state.Cl).AssertDepotFiles(pm.SyncDir.FullName);	
		}
		
		PerforceMaterializer.State? pmState = await pm.LoadStateForTestAsync(cancellationToken);
		Assert.AreEqual(state.Cl, pmState!.Changelist);
		Assert.AreEqual(state.ShelvedCl, pmState!.ShelvedChangelist);
		Assert.AreEqual(state.Stream, pmState.Stream);
		Assert.AreEqual(PerforceMaterializer.TransactionStatus.Clean, pmState.Status);
	}

	[TestMethod]
	public async Task Sync_WithNonExistentShelvedCl_ShouldNotThrow_Async()
	{
		CancellationToken ct = CancellationToken.None;
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// Sync to CL 2 with a shelved CL that does not exist on the server
		await pm.SyncAsync(2, 999999, new SyncOptions { RemoveUntracked = false }, ct);
		await pm.FinalizeAsync(ct);

		// State should be Clean with shelvedCl reset to 0
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(state);
		Assert.AreEqual(2, state!.Changelist);
		Assert.AreEqual(0, state.ShelvedChangelist);
		Assert.AreEqual(PerforceMaterializer.TransactionStatus.Clean, state.Status);
	}

	[TestMethod]
	public async Task Sync_AfterMissingShelve_ShouldNotWipeWorkspace_Async()
	{
		CancellationToken ct = CancellationToken.None;
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// Step 1: Sync to CL 2 with a non-existent shelf (graceful recovery)
		await pm.SyncAsync(2, 999999, new SyncOptions { RemoveUntracked = false }, ct);
		await pm.FinalizeAsync(ct);

		// Step 2: Write a marker file to detect if workspace gets wiped
		string markerPath = Path.Join(pm.SyncDir.FullName, "_shelf_recovery_marker.txt");
		await File.WriteAllTextAsync(markerPath, "marker", ct);

		// Step 3: Sync to CL 5 normally (no shelf)
		await pm.SyncAsync(5, -1, new SyncOptions { RemoveUntracked = false }, ct);
		await pm.FinalizeAsync(ct);

		// Marker file should still exist - workspace was not wiped because state was Clean.
		// Not asserting an exact depot match: RemoveUntracked=false intentionally preserves the
		// marker, which is an untracked file and would fail AssertDepotFiles.
		Assert.IsTrue(File.Exists(markerPath));
		File.Delete(markerPath); // remove the untracked marker before comparing the depot file set
	}

	[TestMethod]
	public async Task Sync_WithDeletedShelve_ShouldRecoverGracefully_Async()
	{
		CancellationToken ct = CancellationToken.None;
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// Step 1: Sync with the real shelved CL 8 to establish a working state
		await pm.SyncAsync(7, 8, new SyncOptions { RemoveUntracked = false }, ct);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(7, 8).AssertDepotFiles(pm.SyncDir.FullName);
		await pm.FinalizeAsync(ct);

		// Step 2: Now sync again with a non-existent shelf (simulating deletion)
		await pm.SyncAsync(9, 999999, new SyncOptions { RemoveUntracked = false }, ct);
		await pm.FinalizeAsync(ct);

		// State should be Clean and workspace should have CL 9 files (without any shelf applied)
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(ct);
		Assert.IsNotNull(state);
		Assert.AreEqual(9, state!.Changelist);
		Assert.AreEqual(0, state.ShelvedChangelist);
		Assert.AreEqual(PerforceMaterializer.TransactionStatus.Clean, state.Status);
		PerforceSnapshot.GetSnapshot().GetStream(PerforceSnapshot.FooMain).GetWorkspace(9).AssertDepotFiles(pm.SyncDir.FullName);
	}

	// ---------------------------------------------------------------------------------------------
	// Standalone unit tests for the stream-view reconciliation helpers. These don't drive a sync, so
	// they validate the import-pin parsing, last-match-wins precedence, and view-hash stability that
	// the edge-switch reconciliation depends on - coverage the integration tests can't reach with the
	// current import-less fixture streams.
	// ---------------------------------------------------------------------------------------------

	[TestMethod]
	public void ParseIncludeEntries_ExtractsPinsAndSkipsExclusions()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// Real "p4 stream -o -v" format: depot SOURCE (left, with optional @CL) -> stream-RELATIVE target.
		List<string> view =
		[
			"//Foo/Main/... ...",                          // unpinned share
			"//UE5/Release/...@12345 Engine/Release/...",  // pinned import
			"-//UE5/Main/Secret/... Engine/Secret/...",    // exclusion - must be skipped
		];

		List<(string SyncPath, long? PinnedCl)> entries = pm.ParseIncludeEntriesForTest(view);

		// The syncable path is the SOURCE depot path (with any @CL stripped), NOT the relative target.
		Assert.AreEqual(2, entries.Count, "Exclusion lines must be skipped");
		Assert.AreEqual("//Foo/Main/...", entries[0].SyncPath);
		Assert.IsNull(entries[0].PinnedCl, "Unpinned share should have no pin");
		Assert.AreEqual("//UE5/Release/...", entries[1].SyncPath, "Sync path is the source depot path, @CL stripped");
		Assert.AreEqual(12345L, entries[1].PinnedCl, "Pinned import @CL should be extracted");
	}

	[TestMethod]
	public void ParseIncludeEntries_HandlesChangelistsAboveIntMax()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		const long BigCl = 5_000_000_000L; // > int.MaxValue (~2.1B)

		List<(string SyncPath, long? PinnedCl)> entries =
			pm.ParseIncludeEntriesForTest([$"//UE5/Big/...@{BigCl} Engine/Big/..."]);

		Assert.AreEqual(1, entries.Count);
		Assert.AreEqual("//UE5/Big/...", entries[0].SyncPath);
		Assert.AreEqual(BigCl, entries[0].PinnedCl, "Changelists above int.MaxValue must not be silently dropped");
	}

	[TestMethod]
	public void ParseIncludeEntries_TreatsNonNumericRevSpecAsUnpinned()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		List<(string SyncPath, long? PinnedCl)> entries =
			pm.ParseIncludeEntriesForTest(["//UE5/Lib/...@ReleaseLabel Engine/Lib/..."]);

		Assert.AreEqual(1, entries.Count);
		Assert.AreEqual("//UE5/Lib/...", entries[0].SyncPath, "Revision spec stripped from the source path");
		Assert.IsNull(entries[0].PinnedCl, "A non-numeric @label revspec is not a CL pin");
	}

	[TestMethod]
	public void ToLastWinsMap_UsesLastMatchPrecedence()
	{
		// Perforce view semantics are last-match-wins: the later pinned entry must override the
		// earlier unpinned one for the same target path.
		List<(string SyncPath, long? PinnedCl)> entries =
		[
			("//Foo/Main/Lib/...", null),
			("//Foo/Main/Lib/...", 500L),
		];

		Dictionary<string, long?> map = PerforceMaterializer.ToLastWinsMap(entries);

		Assert.AreEqual(1, map.Count);
		Assert.AreEqual(500L, map["//Foo/Main/Lib/..."], "Last matching entry must win");
	}

	[TestMethod]
	public void ComputeStreamViewHash_ChangesWhenImportPinChanges()
	{
		List<string> viewA = ["//UE5/Lib/...@100 Engine/Lib/..."];
		List<string> viewB = ["//UE5/Lib/...@200 Engine/Lib/..."];

		string hashA = PerforceMaterializer.ComputeStreamViewHash(viewA);
		string hashB = PerforceMaterializer.ComputeStreamViewHash(viewB);

		Assert.AreNotEqual(hashA, hashB, "Changing an import @CL must change the view hash");
		Assert.AreEqual(hashA, PerforceMaterializer.ComputeStreamViewHash(viewA), "Hash must be stable for identical input");
		Assert.AreEqual(string.Empty, PerforceMaterializer.ComputeStreamViewHash(null), "Null view hashes to empty");
	}

	[TestMethod]
	public void ParseChangeViewEntries_ExtractsPinsFromChangeViewLines()
	{
		// Real "p4 stream -o -v" output: View lines carry no revision specs. Each pinned import,
		// including inherited pins, is one single-token ChangeView line "//depot/path/...@CL".
		const long BigCl = 5_000_000_000L; // > int.MaxValue (~2.1B)
		List<string> changeView =
		[
			"//UE5/Release/...@12345678",
			$"//UE5/Big/...@{BigCl}",
			"//UE5/Lib/...@ReleaseLabel",   // non-numeric revspec - skipped (still hashed raw)
			"NotADepotPath@123",            // malformed - skipped
		];

		List<(string SyncPath, long? PinnedCl)> entries = PerforceMaterializer.ParseChangeViewEntries(changeView);

		// Non-numeric and malformed lines must be skipped.
		Assert.AreEqual(2, entries.Count);
		Assert.AreEqual("//UE5/Release/...", entries[0].SyncPath);
		Assert.AreEqual(12345678L, entries[0].PinnedCl);
		Assert.AreEqual("//UE5/Big/...", entries[1].SyncPath);
		// Changelists above int.MaxValue must not be silently dropped.
		Assert.AreEqual(BigCl, entries[1].PinnedCl);
		// A null ChangeView parses to empty.
		Assert.AreEqual(0, PerforceMaterializer.ParseChangeViewEntries(null).Count);
	}

	[TestMethod]
	public void ComputeStreamViewHash_ChangesWhenChangeViewPinChanges()
	{
		// A production pin move leaves the View bit-identical; only ChangeView differs. If the hash
		// ignored ChangeView, streamViewChanged would stay false and the edge-swap reconcile would
		// never run.
		List<string> view = ["//UE5/Release/... ..."];
		List<string> changeViewA = ["//UE5/Release/...@12345678"];
		List<string> changeViewB = ["//UE5/Release/...@12345999"];

		string hashA = PerforceMaterializer.ComputeStreamViewHash(view, changeViewA);
		string hashB = PerforceMaterializer.ComputeStreamViewHash(view, changeViewB);

		// A pin move visible only in ChangeView must change the view hash, stably.
		Assert.AreNotEqual(hashA, hashB);
		Assert.AreEqual(hashA, PerforceMaterializer.ComputeStreamViewHash(view, changeViewA));

		// Back-compat: streams without pinned imports must hash identically to the View-only format, so the
		// fleet's unpinned workspaces see no spurious view-change (and no re-sync) on upgrade.
		Assert.AreEqual(PerforceMaterializer.ComputeStreamViewHash(view), PerforceMaterializer.ComputeStreamViewHash(view, []));
		Assert.AreEqual(string.Empty, PerforceMaterializer.ComputeStreamViewHash(null, null));
		// A pinned stream with no view mapping must still produce a hash.
		Assert.AreNotEqual(string.Empty, PerforceMaterializer.ComputeStreamViewHash(null, changeViewA));
	}

	[TestMethod]
	public void ChangeViewPins_TakePrecedenceOverUnpinnedViewMappings()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// Shape of a real pinned virtual stream as "p4 stream -o -v" reports it (paths de-branded):
		// no View line carries a revision spec, and both pins, including the far-future sentinel on
		// a nested subtree, appear only in ChangeView.
		List<string> view =
		[
			"//Depot/Dev-Stable/... ...",
			"-//Other/Main/_/_/Project/Extras/... Project/Extras/...",
			"//Depot/Dev-Stable/Project/Extras/Build/... Project/Extras/Build/...",
			"//Depot/Feature/... Project/Extras/Feature/...",
		];
		List<string> changeView =
		[
			"//Depot/Dev-Stable/...@12345678",
			"//Depot/Dev-Stable/Project/Extras/Build/...@999999999",
		];

		// Production append order: View entries first, ChangeView pins last, so the last-wins collapse lets
		// a pin override the same path's unpinned View mapping.
		Dictionary<string, long?> map = PerforceMaterializer.ToLastWinsMap(
			pm.ParseIncludeEntriesForTest(view).Concat(PerforceMaterializer.ParseChangeViewEntries(changeView)));

		// Three included view paths (the exclusion is skipped); the pins add no keys of their own.
		Assert.AreEqual(3, map.Count);
		Assert.AreEqual(12345678L, map["//Depot/Dev-Stable/..."]);
		Assert.AreEqual(999999999L, map["//Depot/Dev-Stable/Project/Extras/Build/..."]);
		Assert.IsNull(map["//Depot/Feature/..."]);

		// Pin the ordering contract SyncAsync depends on: appending the pins FIRST loses them in the
		// collapse and the pinned root import reads back as unpinned.
		Dictionary<string, long?> wrongOrder = PerforceMaterializer.ToLastWinsMap(
			PerforceMaterializer.ParseChangeViewEntries(changeView).Concat(pm.ParseIncludeEntriesForTest(view)));
		Assert.IsNull(wrongOrder["//Depot/Dev-Stable/..."]);
	}

	[TestMethod]
	public void GetPinTransitionCorrection_ClampsSnapshotsToWhatCanBeOnDisk()
	{
		// Ordinary pin move, both pins below the workspace marker.
		Assert.AreEqual((100L, 200L, false), PerforceMaterializer.GetPinTransitionCorrection(100, 200, 5000));

		// Both pins are above the marker (production carries a far-future sentinel): neither can put files
		// beyond the marker on disk, so the blanket flush already describes the previous snapshot exactly.
		Assert.AreEqual((5000L, 5000L, false), PerforceMaterializer.GetPinTransitionCorrection(999999999, 1000000000, 5000));

		// Adding a pin above the marker and removing a pin below it are expressed with null pin values.
		Assert.AreEqual((5000L, 5000L, false), PerforceMaterializer.GetPinTransitionCorrection(null, 6000, 5000));
		Assert.AreEqual((4000L, 5000L, false), PerforceMaterializer.GetPinTransitionCorrection(4000, null, 5000));
	}

	[TestMethod]
	public void GetPinTransitionCorrection_RequiresExactForceSyncWhenNewSnapshotIsOlder()
	{
		Assert.AreEqual((4000L, 3000L, true), PerforceMaterializer.GetPinTransitionCorrection(4000, 3000, 5000));

		// Same rollback with the old pin above the marker: disk is capped at the marker, still above the pin.
		Assert.AreEqual((5000L, 4999L, true), PerforceMaterializer.GetPinTransitionCorrection(999999999, 4999, 5000));

		// Adding a pin below an unpinned workspace marker is also a backward effective transition.
		Assert.AreEqual((5000L, 3000L, true), PerforceMaterializer.GetPinTransitionCorrection(null, 3000, 5000));
	}

	[TestMethod]
	public void AddUnpinnedEntriesForAddedPins_RecognizesPinInheritedOnPreviouslyMappedSubtree()
	{
		List<(string SyncPath, long? PinnedCl)> previousViewEntries = [("//Depot/Dev-Stable/...", null)];
		Dictionary<string, long?> previousEntries = PerforceMaterializer.ToLastWinsMap(previousViewEntries);

		PerforceMaterializer.AddUnpinnedEntriesForAddedPins(
			previousEntries,
			previousViewEntries,
			[("//Depot/Dev-Stable/Project/Build/...", 12345678L), ("//Depot/New/...", 22222222L)]);

		// The inherited subtree was already on disk through the broader mapping and must transition from
		// unpinned. The unrelated pin is a genuinely new import and must remain absent from the old map.
		Assert.IsTrue(previousEntries.ContainsKey("//Depot/Dev-Stable/Project/Build/..."));
		Assert.IsNull(previousEntries["//Depot/Dev-Stable/Project/Build/..."]);
		Assert.IsFalse(previousEntries.ContainsKey("//Depot/New/..."));
	}

	[TestMethod]
	public void AddUnpinnedEntriesForAddedPins_SiblingNamePrefixDoesNotEstablishCoverage()
	{
		// "//Depot/Dev" (a single-file mapping, no "/...") is a string prefix of the pin path but not
		// an ancestor segment. False coverage would route the new import into the existing-transition
		// branch, which does nothing when the pin is above the marker and leaves poisoned have records.
		List<(string SyncPath, long? PinnedCl)> previousViewEntries = [("//Depot/Dev", null)];
		Dictionary<string, long?> previousEntries = PerforceMaterializer.ToLastWinsMap(previousViewEntries);

		PerforceMaterializer.AddUnpinnedEntriesForAddedPins(
			previousEntries, previousViewEntries, [("//Depot/Development/...", 12345678L)]);

		Assert.IsFalse(previousEntries.ContainsKey("//Depot/Development/..."));
	}

	[TestMethod]
	public void AddUnpinnedEntriesForRemovedPins_SiblingNamePrefixDoesNotEstablishCoverage()
	{
		// Same segment-boundary rule on the removed-pin side: a false "still covered" match would both
		// skip the removed-path cleanup and land the reconcile in the inert disk-already-matches branch,
		// permanently orphaning the removed import's files on disk.
		List<(string SyncPath, long? PinnedCl)> currentViewEntries = [("//Depot/Dev", null)];
		List<(string SyncPath, long? PinnedCl)> currentEntries = [.. currentViewEntries];

		PerforceMaterializer.AddUnpinnedEntriesForRemovedPins(
			currentEntries, currentViewEntries, [], [("//Depot/Development/...", 12345678L)]);

		Assert.AreEqual(1, currentEntries.Count);
	}

	[TestMethod]
	public void AddUnpinnedEntriesForRemovedPins_SynthesizesUnpinnedEntryForStillMappedImport()
	{
		// A dropped pin leaves no trace on the current side: the View is unchanged and the path vanishes
		// from ChangeView. Without a synthesized unpinned entry, removed-path cleanup would delete the
		// subtree and re-download it.
		List<(string SyncPath, long? PinnedCl)> currentEntries =
		[
			("//Depot/Dev-Stable/...", null),
			("//Depot/Feature/...", null),
		];

		PerforceMaterializer.AddUnpinnedEntriesForRemovedPins(currentEntries, currentEntries.ToList(), [], [("//Depot/Dev-Stable/...", 12345678L)]);

		Assert.AreEqual(3, currentEntries.Count);
		Assert.AreEqual("//Depot/Dev-Stable/...", currentEntries[2].SyncPath);
		Assert.IsNull(currentEntries[2].PinnedCl);
		// The collapse then reconciles the path as pinned -> unpinned.
		Assert.IsNull(PerforceMaterializer.ToLastWinsMap(currentEntries)["//Depot/Dev-Stable/..."]);
	}

	[TestMethod]
	public void AddUnpinnedEntriesForRemovedPins_CoversPinInheritedOnSubtreeOfBroaderMapping()
	{
		// Pins are inherited from parent stream specs, so a removed pin may name a subtree that has no view
		// line of its own. It is still mapped (via the broader import) and must reconcile in place.
		List<(string SyncPath, long? PinnedCl)> currentEntries = [("//Depot/Dev-Stable/...", null)];

		PerforceMaterializer.AddUnpinnedEntriesForRemovedPins(
			currentEntries, currentEntries.ToList(), [], [("//Depot/Dev-Stable/Project/Extras/Build/...", 999999999L)]);

		Assert.AreEqual(2, currentEntries.Count);
		Assert.AreEqual("//Depot/Dev-Stable/Project/Extras/Build/...", currentEntries[1].SyncPath);
		Assert.IsNull(currentEntries[1].PinnedCl);
	}

	[TestMethod]
	public void AddUnpinnedEntriesForRemovedPins_NarrowerViewDoesNotCoverWholeOldPin()
	{
		List<(string SyncPath, long? PinnedCl)> currentEntries = [("//Depot/Root/Surviving/...", null)];

		PerforceMaterializer.AddUnpinnedEntriesForRemovedPins(
			currentEntries,
			currentEntries.ToList(),
			[],
			[("//Depot/Root/...", 12345678L)]);

		// A surviving child mapping cannot turn the whole old root pin into an unpinned current path; files
		// elsewhere under the old root still need the removed-path cleanup.
		Assert.AreEqual(1, currentEntries.Count);
	}

	[TestMethod]
	public void AddUnpinnedEntriesForRemovedPins_LeavesUnmappedAndStillPinnedPathsAlone()
	{
		List<(string SyncPath, long? PinnedCl)> currentEntries = [("//Depot/Dev-Stable/...", null)];

		PerforceMaterializer.AddUnpinnedEntriesForRemovedPins(
			currentEntries,
			currentEntries.ToList(),
			// Still pinned (at a new CL) - the last-wins collapse already reconciles it as a pin move.
			[("//Depot/Dev-Stable/...", 22222222L)],
			[("//Depot/Dev-Stable/...", 12345678L), ("//Depot/Gone/...", 33333333L)]);

		// Nothing synthesized: the live pin needs no help, and the import that left the view entirely must
		// fall to the removed-path cleanup so its stale files are actually deleted.
		Assert.AreEqual(1, currentEntries.Count);
	}

	[TestMethod]
	public void AddUnpinnedEntriesForRemovedPins_ChangeViewAloneDoesNotEstablishCoverage()
	{
		List<(string SyncPath, long? PinnedCl)> currentViewEntries = [("//Depot/Mapped/...", null)];
		List<(string SyncPath, long? PinnedCl)> currentChangeViewEntries = [("//Depot/Outside/...", 22222222L)];
		List<(string SyncPath, long? PinnedCl)> currentEntries = [.. currentViewEntries, .. currentChangeViewEntries];

		PerforceMaterializer.AddUnpinnedEntriesForRemovedPins(
			currentEntries,
			currentViewEntries,
			currentChangeViewEntries,
			[("//Depot/Outside/Subtree/...", 12345678L)]);

		// ChangeView can contain a pin outside the client view. Its prefix must not make an old, removed pin
		// look mapped; otherwise reconciliation attempts an invalid sync instead of leaving it for cleanup.
		Assert.AreEqual(2, currentEntries.Count);
	}

	private PerforceMaterializer CreatePm(string stream, string? dataDir = null, string? identifier = "pmTest", string[]? view = null, ILogger? logger = null)
	{
		logger ??= LoggerFactory.CreateLogger("PM");
		RpcAgentWorkspace raw = new ()
		{
			ServerAndPort = PerforceConnection.ServerAndPort,
			UserName = PerforceConnection.UserName,
			Password = PerforceConnection.Settings.Password,
			Identifier = $"{TestGuid}-{identifier}",
			Stream = stream,
		};
		raw.View.AddRange(view ?? []);
		PerforceMaterializerOptions options = new(dataDir ?? TempDir.FullName, raw);
		return new PerforceMaterializer(options, NoOpTracer, logger);
	}

	private async Task UpdatePinnedTestStreamAsync(string streamName, long? pin, CancellationToken cancellationToken)
	{
		string importPath = pin == null ? "import ... //Foo/Main/..." : $"import ... //Foo/Main/...@{pin}";
		string owner = PerforceConnection.UserName ?? throw new InvalidOperationException("Perforce fixture user is unavailable");
		StreamRecord stream = new(streamName, owner, streamName[(streamName.LastIndexOf('/') + 1)..], "none", "mainline", "inherit", [importPath]);
		PerforceResponse response = await PerforceConnection.TryUpdateStreamAsync(stream, cancellationToken);
		response.EnsureSuccess();
	}

	private async Task DeleteTestStreamAsync(string streamName, CancellationToken cancellationToken)
	{
		List<PerforceResponse> responses = await PerforceConnection.CommandAsync("stream", ["-d", streamName], null, null, cancellationToken);
		foreach (PerforceResponse response in responses)
		{
			response.EnsureSuccess();
		}
	}
	
	private static async Task SubmitFileAsync(PerforceMaterializer pm, string clDescription, string filename, string fileContent)
	{
		string tempFile = Path.Join(pm.SyncDir.FullName, filename);
		await File.WriteAllTextAsync(tempFile, fileContent);

		IPerforceConnection perforce = await pm.GetPerforceWithClientAsync();
		List<AddRecord> addRecords = await perforce.AddAsync(-1, tempFile);
		ChangeRecord change = new () { Description = clDescription };
		change.Files.Add(addRecords[0].DepotFile);
		change = await perforce.CreateChangeAsync(change);
		await perforce.SubmitAsync(change.Number, SubmitOptions.None);
	}

	private static void SimulateWorkspaceChanges(string rootDir)
	{
		// With CleanOptions.ModifiedTimes, last modified time of a file is too close in time for Perforce client to detect a change.
		// We nudge it just by a second to simulate real-world behavior.
		// Using digest-based change detection is simply unfeasible for the size of streams Horde handles.
		_ = new FileInfo($"{rootDir}/main.cpp") { IsReadOnly = false };
		File.AppendAllText($"{rootDir}/main.cpp", " appended text!");
		_ = new FileInfo($"{rootDir}/main.cpp") { LastWriteTime = DateTime.Now - TimeSpan.FromSeconds(1) };

		File.Move($"{rootDir}/main.h", $"{rootDir}/main-moved.h");
		File.WriteAllText($"{rootDir}/Data/added.txt", "New file");
				
		_ = new FileInfo($"{rootDir}/common.h") { IsReadOnly = false };
		File.Delete($"{rootDir}/common.h");
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_RemovesOnlyTrackedFilesAsync()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(5, -1, new SyncOptions(), CancellationToken.None);

		// A file we know is in the workspace, plus a local-only file that isn't tracked
		FileReference trackedFile = FileReference.Combine(pm.SyncDir, "main.cpp");
		FileReference untrackedFile = FileReference.Combine(pm.SyncDir, "untracked.txt");
		await File.WriteAllTextAsync(untrackedFile.FullName, "untracked content");

		HashSet<FileReference> candidates = new() { trackedFile, untrackedFile };

		// Act
		TestLogger log = new();
		int preserved = await pm.PreserveTrackedFilesAsync(candidates, log, CancellationToken.None);

		// Assert - tracked file is preserved (removed from the delete set), untracked file remains
		Assert.AreEqual(1, preserved, "Only the tracked file should be preserved");
		Assert.DoesNotContain(trackedFile, candidates, "Tracked file should be removed from the cleanup set");
		Assert.Contains(untrackedFile, candidates, "Untracked file should remain in the cleanup set");
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_AddsFilesToStateAsync()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(5, -1, new SyncOptions(), CancellationToken.None);
		await pm.FinalizeAsync(CancellationToken.None);

		FileReference file1 = FileReference.Combine(pm.SyncDir, "main.cpp");
		FileReference file2 = FileReference.Combine(pm.SyncDir, "main.h");

		// Act - preserving tracked files records them as dirty for restoration
		TestLogger log = new();
		await pm.PreserveTrackedFilesAsync(new HashSet<FileReference> { file1, file2 }, log, CancellationToken.None);

		// Assert - Load state and verify dirty files were added
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(CancellationToken.None);
		Assert.IsNotNull(state);
		Assert.AreEqual(PerforceMaterializer.TransactionStatus.Clean, state.Status, "Status should remain Clean (Dirty would trigger full wipe)");
		Assert.IsTrue(state.DirtyFiles.Count >= 2, "At least 2 files should be marked dirty");

		// Verify our files are in the dirty list
		HashSet<string> dirtyPaths = state.DirtyFiles.Select(df => df.LocalFile).ToHashSet();
		Assert.Contains(file1.FullName, dirtyPaths, "file1 should be in dirty files");
		Assert.Contains(file2.FullName, dirtyPaths, "file2 should be in dirty files");
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_RestoredOnNextSyncAsync()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(5, -1, new SyncOptions(), CancellationToken.None);
		await pm.FinalizeAsync(CancellationToken.None);

		FileReference file = FileReference.Combine(pm.SyncDir, "main.cpp");

		// Preserve (and mark dirty) before overwriting, mirroring the cleanup flow
		string originalContent = await File.ReadAllTextAsync(file.FullName);
		TestLogger log = new();
		await pm.PreserveTrackedFilesAsync(new HashSet<FileReference> { file }, log, CancellationToken.None);

		// Modify the file to simulate temp storage overwrite
		_ = new FileInfo(file.FullName) { IsReadOnly = false }; // Make writable before modifying
		await File.WriteAllTextAsync(file.FullName, "OVERWRITTEN BY TEMP STORAGE");
		Assert.AreNotEqual(originalContent, await File.ReadAllTextAsync(file.FullName), "File should be modified");

		// Act - Sync to same changelist (should restore dirty files)
		await pm.SyncAsync(5, -1, new SyncOptions(), CancellationToken.None);

		// Assert - File should be restored to original content
		string restoredContent = await File.ReadAllTextAsync(file.FullName);
		Assert.AreEqual(originalContent, restoredContent, "File should be restored to depot version");

		// Verify state is clean after finalize
		await pm.FinalizeAsync(CancellationToken.None);
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(CancellationToken.None);
		Assert.AreEqual(PerforceMaterializer.TransactionStatus.Clean, state!.Status, "Status should be Clean after finalize");
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_UntrackedOnlyMarksNothingDirtyAsync()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(5, -1, new SyncOptions(), CancellationToken.None);
		await pm.FinalizeAsync(CancellationToken.None);

		// A purely local file that is not in the depot
		FileReference untracked = FileReference.Combine(pm.SyncDir, "local-only.dat");
		await File.WriteAllTextAsync(untracked.FullName, "local only");
		HashSet<FileReference> candidates = new() { untracked };

		// Act
		TestLogger log = new();
		int preserved = await pm.PreserveTrackedFilesAsync(candidates, log, CancellationToken.None);

		// Assert - nothing preserved, file remains eligible for cleanup, no dirty files recorded
		Assert.AreEqual(0, preserved, "No tracked files to preserve");
		Assert.Contains(untracked, candidates, "Untracked file should remain in the cleanup set");

		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(CancellationToken.None);
		Assert.AreEqual(PerforceMaterializer.TransactionStatus.Clean, state!.Status, "Status should remain Clean");
		Assert.AreEqual(0, state.DirtyFiles.Count, "No files should be marked dirty");
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_DeletedAtHeadNotInHave_IsNotPreservedAsync()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, -1, new SyncOptions(), CancellationToken.None);
		await pm.FinalizeAsync(CancellationToken.None);

		// unused.cpp was deleted at CL 4, so it has no have record and its head action is delete.
		// A local file with that name (e.g. a step output) must not be treated as a tracked file to restore.
		FileReference deletedAtHead = FileReference.Combine(pm.SyncDir, "unused.cpp");
		await File.WriteAllTextAsync(deletedAtHead.FullName, "local file at a path deleted in the depot");
		HashSet<FileReference> candidates = new() { deletedAtHead };

		int preserved = await pm.PreserveTrackedFilesAsync(candidates, new TestLogger(), CancellationToken.None);

		Assert.AreEqual(0, preserved, "File deleted at head has no live revision to restore");
		Assert.Contains(deletedAtHead, candidates, "File should remain eligible for cleanup");

		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(CancellationToken.None);
		Assert.AreEqual(0, state!.DirtyFiles.Count, "File deleted at head must not be queued for re-sync");
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_SyncedAtHeadLiveRevision_IsPreservedAsync()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);
		await pm.SyncAsync(IWorkspaceMaterializer.LatestChangeNumber, -1, new SyncOptions(), CancellationToken.None);
		await pm.FinalizeAsync(CancellationToken.None);

		FileReference tracked = FileReference.Combine(pm.SyncDir, "main.cpp");
		HashSet<FileReference> candidates = new() { tracked };

		int preserved = await pm.PreserveTrackedFilesAsync(candidates, new TestLogger(), CancellationToken.None);

		Assert.AreEqual(1, preserved);
		Assert.DoesNotContain(tracked, candidates, "Tracked file must be removed from the cleanup set");

		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(CancellationToken.None);
		Assert.AreEqual(1, state!.DirtyFiles.Count);
	}

	[TestMethod]
	public async Task PreserveTrackedFiles_HaveOlderRevisionThanDeletedHead_IsPreservedAsync()
	{
		using PerforceMaterializer pm = CreatePm(PerforceSnapshot.FooMain);

		// At CL 3 unused.cpp#1 is live and synced; head (#2) is a delete.
		await pm.SyncAsync(3, -1, new SyncOptions(), CancellationToken.None);
		await pm.FinalizeAsync(CancellationToken.None);

		FileReference tracked = FileReference.Combine(pm.SyncDir, "unused.cpp");
		HashSet<FileReference> candidates = new() { tracked };

		int preserved = await pm.PreserveTrackedFilesAsync(candidates, new TestLogger(), CancellationToken.None);

		Assert.AreEqual(1, preserved, "Synced live revision exists in the have table and is restorable");
		PerforceMaterializer.State? state = await pm.LoadStateForTestAsync(CancellationToken.None);
		Assert.AreEqual(1, state!.DirtyFiles.Count);
	}
}
