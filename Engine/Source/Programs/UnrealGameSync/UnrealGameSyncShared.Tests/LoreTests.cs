// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealGameSync.Lore;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// Tests for the Lore CLI output decoding, the CL-to-revision index and the sync filter to Lore view translation.
	/// Event lines are trimmed copies of output recorded from lore 0.10.0 against the //Depot/Main mirror.
	/// </summary>
	public class LoreTests
	{
		const string RevA = "1111111111111111111111111111111111111111111111111111111111111111";
		const string RevB = "2222222222222222222222222222222222222222222222222222222222222222";
		const string Zero = "0000000000000000000000000000000000000000000000000000000000000000";

		static List<LoreEvent> Parse(LoreOutputParser parser, params string[] lines)
		{
			List<LoreEvent> events = new List<LoreEvent>();
			foreach (string line in lines)
			{
				LoreEvent? ev = parser.ProcessLine(line);
				if (ev != null)
				{
					events.Add(ev);
				}
			}
			return events;
		}

		[Fact]
		public void SuccessfulCommandIsSucceeded()
		{
			LoreOutputParser parser = new LoreOutputParser();
			Parse(parser,
				"{\"tagName\":\"revisionFind\",\"data\":{\"signature\":\"" + RevA + "\"}}",
				"{\"tagName\":\"complete\",\"data\":{\"status\":0,\"error\":{\"errorCode\":0,\"message\":\"\",\"traceLocations\":[]}}}",
				"{\"tagName\":\"authUserInfo\",\"data\":{\"id\":\"0123456789abcdef0123456789abcdef\",\"name\":\"someone\"}}",
				"{\"tagName\":\"complete\",\"data\":{\"status\":0,\"error\":{\"errorCode\":0,\"message\":\"\",\"traceLocations\":[]}}}");
			LoreCommandResult result = parser.GetResult("revision find", 0, TimeSpan.Zero);
			Assert.True(result.Succeeded);
			Assert.Equal(4, result.EventCount);
		}

		[Fact]
		public void FailedStatusIsAnErrorEvenWithExitCodeZero()
		{
			LoreOutputParser parser = new LoreOutputParser();
			Parse(parser,
				"{\"tagName\":\"log\",\"data\":{\"level\":\"error\",\"category\":0,\"timestamp\":1790900164174,\"location\":\"lore_revision::relay\",\"message\":\"Not found\\n  at error.rs:30:9\"}}",
				"{\"tagName\":\"complete\",\"data\":{\"status\":79,\"error\":{\"errorCode\":79,\"message\":\"Not found\",\"traceLocations\":[]}}}");
			LoreCommandResult result = parser.GetResult("revision info", 0, TimeSpan.Zero);
			Assert.False(result.Succeeded);
			Assert.Equal(79, result.Status);
			Assert.Equal("Not found", result.ErrorMessage);
			Assert.Equal(79, new LoreException(result).ErrorCode);
		}

		[Fact]
		public void ErrorTextLineIsAnError()
		{
			LoreOutputParser parser = new LoreOutputParser();
			Parse(parser, "[Error] Not authorized to access repository", "  at somewhere.rs:1:1");
			LoreCommandResult result = parser.GetResult("push", 0, TimeSpan.Zero);
			Assert.False(result.Succeeded);
			Assert.Equal("Not authorized to access repository", result.ErrorMessage);
		}

		[Fact]
		public void NotAuthenticatedIsRecognized()
		{
			LoreOutputParser parser = new LoreOutputParser();
			Parse(parser, "{\"tagName\":\"complete\",\"data\":{\"status\":16,\"error\":{\"errorCode\":16,\"message\":\"Not authenticated\",\"traceLocations\":[]}}}");
			Assert.True(new LoreException(parser.GetResult("clone", 16, TimeSpan.Zero)).IsNotAuthenticated);
		}

		[Fact]
		public void HistoryEntriesCarryChangelistMetadata()
		{
			LoreOutputParser parser = new LoreOutputParser();
			List<LoreEvent> events = Parse(parser,
				"{\"tagName\":\"revisionHistory\",\"data\":{\"repository\":\"00112233445566778899aabbccddeeff\",\"branch\":\"ffeeddccbbaa99887766554433221100\"}}",
				"{\"tagName\":\"revisionHistoryEntry\",\"data\":{\"revision\":\"" + RevA + "\",\"revisionNumber\":724599,\"parent\":[\"" + RevB + "\",\"" + Zero + "\"]}}",
				"{\"tagName\":\"metadata\",\"data\":{\"key\":\"p4-changelist\",\"value\":{\"tagName\":\"string\",\"data\":\"813907\"}}}",
				"{\"tagName\":\"metadata\",\"data\":{\"key\":\"branch\",\"value\":{\"tagName\":\"context\",\"data\":\"ffeeddccbbaa99887766554433221100\"}}}",
				"{\"tagName\":\"metadata\",\"data\":{\"key\":\"timestamp\",\"value\":{\"tagName\":\"numeric\",\"data\":1790897767438}}}",
				"{\"tagName\":\"metadata\",\"data\":{\"key\":\"message\",\"value\":{\"tagName\":\"string\",\"data\":\"[Project] Visual update\"}}}");

			LoreRevision revision = LoreRevision.FromEvent(events[1]);
			foreach (LoreEvent ev in events.Skip(2))
			{
				revision.AddMetadata(ev);
			}
			Assert.Equal(RevA, revision.Signature);
			Assert.Equal(724599, revision.Number);
			Assert.Equal(new[] { RevB }, revision.Parents);
			Assert.Equal(813907, revision.Changelist);
			Assert.Equal("[Project] Visual update", revision.Message);
			Assert.Equal(new DateTime(2026, 10, 1, 23, 36, 7, 438, DateTimeKind.Utc), revision.CommitTimeUtc);
		}

		[Fact]
		public void DiffEntriesAreClassified()
		{
			LoreOutputParser parser = new LoreOutputParser();
			List<LoreEvent> events = Parse(parser,
				"{\"tagName\":\"filterExclude\",\"data\":{\"reason\":1,\"path\":\"GenerateProjectFiles.command\"}}",
				"{\"tagName\":\"revisionDiffFile\",\"data\":{\"path\":\"Engine/Binaries/Linux/zen\",\"action\":\"keep\",\"oldIsFile\":1,\"newIsFile\":1,\"oldAddress\":\"e2f9-01\",\"newAddress\":\"5577-01\",\"fromPath\":\"\"}}",
				"{\"tagName\":\"revisionDiffFile\",\"data\":{\"path\":\"Engine/Source/Programs/UnrealGameSync/UnrealGameSyncShared.Tests/ToolboxMappingTests.cs\",\"action\":\"add\",\"oldIsFile\":0,\"newIsFile\":1,\"oldAddress\":\"0000-00\",\"newAddress\":\"77aa-01\",\"fromPath\":\"\"}}",
				"{\"tagName\":\"revisionDiffFile\",\"data\":{\"path\":\"Engine/Source/Programs/UnrealGameSync/BuildUGS.xml\",\"action\":\"delete\",\"oldIsFile\":1,\"newIsFile\":0,\"oldAddress\":\"91bc-01\",\"newAddress\":\"0000-00\",\"fromPath\":\"\"}}",
				"{\"tagName\":\"revisionDiffFile\",\"data\":{\"path\":\"Engine/Source/Programs/NewDir\",\"action\":\"add\",\"oldIsFile\":0,\"newIsFile\":0,\"oldAddress\":\"0000-00\",\"newAddress\":\"12cd-01\",\"fromPath\":\"\"}}");

			List<LoreDiffEntry> entries = events.Where(x => x.TagName == "revisionDiffFile").Select(LoreDiffEntry.FromEvent).ToList();
			Assert.Equal(LoreChangeKind.Modified, entries[0].Kind);
			Assert.True(entries[0].IsFile);
			Assert.Equal(LoreChangeKind.Added, entries[1].Kind);
			Assert.True(entries[1].IsFile);
			Assert.Equal(LoreChangeKind.Deleted, entries[2].Kind);
			Assert.True(entries[2].IsFile);
			Assert.Equal(LoreChangeKind.Added, entries[3].Kind);
			Assert.False(entries[3].IsFile);
		}

		[Fact]
		public void SyncAndCloneProgressAreDecoded()
		{
			LoreEvent sync = LoreEvent.TryParse("{\"tagName\":\"revisionSyncProgress\",\"data\":{\"fileUpdate\":1,\"fileUpdateTotal\":3,\"fileDelete\":0,\"fileDeleteTotal\":2,\"fileAutomerge\":0,\"fileConflict\":0,\"bytesUpdate\":16270,\"bytesUpdateTotal\":40000,\"discoveryComplete\":true}}")!;
			LoreProgress syncProgress = LoreProgress.FromEvent(sync)!;
			Assert.Equal(1, syncProgress.Files);
			Assert.Equal(3, syncProgress.TotalFiles);
			Assert.Equal(2, syncProgress.TotalDeletes);
			Assert.Equal(40000, syncProgress.TotalBytes);
			Assert.True(syncProgress.DiscoveryComplete);

			LoreEvent clone = LoreEvent.TryParse("{\"tagName\":\"repositoryCloneProgress\",\"data\":{\"count\":{\"fileComplete\":361,\"fileRetain\":0,\"fileReplace\":0,\"fileCount\":361,\"fileInflight\":0,\"fragmentInflight\":0,\"bytesTransferred\":5368969,\"bytesTotal\":5368969,\"discoveryComplete\":true}}}")!;
			LoreProgress cloneProgress = LoreProgress.FromEvent(clone)!;
			Assert.Equal(361, cloneProgress.Files);
			Assert.Equal(5368969, cloneProgress.Bytes);

			Assert.Null(LoreProgress.FromEvent(LoreEvent.TryParse("{\"tagName\":\"log\",\"data\":{}}")!));
		}

		static LoreCli CreateShellCli(string? instance)
		{
			// Stands in for lore.exe: no global arguments, so the "command" is a PowerShell script
			EpicGames.Core.FileReference powershell = new EpicGames.Core.FileReference(System.IO.Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe"));
			EpicGames.Core.DirectoryReference? instanceDir = (instance == null) ? null : new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), instance));
			if (instanceDir != null)
			{
				EpicGames.Core.DirectoryReference.CreateDirectory(instanceDir);
			}
			return new LoreCli(powershell, instanceDir, NullLogger.Instance) { GlobalArguments = Array.Empty<string>() };
		}

		[Fact]
		public async Task CancellingKillsTheProcessAsync()
		{
			if (!OperatingSystem.IsWindows())
			{
				return;
			}
			LoreCli cli = CreateShellCli(null);
			using CancellationTokenSource cancellationSource = new CancellationTokenSource(TimeSpan.FromMilliseconds(500));
			System.Diagnostics.Stopwatch timer = System.Diagnostics.Stopwatch.StartNew();
			await Assert.ThrowsAnyAsync<OperationCanceledException>(() => cli.RunAsync(new[] { "-NoProfile", "-Command", "Start-Sleep -Seconds 30" }, null, cancellationSource.Token));
			Assert.True(timer.Elapsed < TimeSpan.FromSeconds(15), $"Cancellation took {timer.Elapsed}");
		}

		[Fact]
		public async Task CommandsForOneInstanceRunOneAtATimeAsync()
		{
			EpicGames.Core.DirectoryReference instance = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-test-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference sameInstance = new EpicGames.Core.DirectoryReference(instance.FullName.ToUpperInvariant() + System.IO.Path.DirectorySeparatorChar);
			EpicGames.Core.DirectoryReference otherInstance = new EpicGames.Core.DirectoryReference(instance.FullName + "-other");

			IDisposable held = await LoreInstanceLock.AcquireAsync(instance, CancellationToken.None);
			Task<IDisposable> waiting = LoreInstanceLock.AcquireAsync(sameInstance, CancellationToken.None);
			using (IDisposable other = await LoreInstanceLock.AcquireAsync(otherInstance, CancellationToken.None))
			{
				await Task.Delay(100);
				Assert.False(waiting.IsCompleted, "A second command for the same instance must wait (paths compare case-insensitively)");
			}

			held.Dispose();
			held.Dispose(); // releasing twice is harmless
			using IDisposable acquired = await waiting.WaitAsync(TimeSpan.FromSeconds(5));
		}

		[Fact]
		public void NonEventLinesAreIgnored()
		{
			Assert.Null(LoreEvent.TryParse("[Warn] Still waiting for lock held by another process after 5 seconds"));
			Assert.Null(LoreEvent.TryParse("{not json"));
			Assert.Null(LoreEvent.TryParse(""));
		}

		// Fake mirror history: revisions newest first, numbered, each mirroring a CL (some skipped or repeated)
		sealed class FakeHistory
		{
			public List<LoreRevision> Revisions { get; } = new List<LoreRevision>(); // newest first
			public int Calls { get; private set; }

			public void Prepend(long number, int? change, string? signature = null)
			{
				string sig = signature ?? $"sig{number}";
				LoreRevision revision = new LoreRevision(sig, number, Revisions.Count > 0 ? new[] { Revisions[0].Signature } : Array.Empty<string>());
				if (change.HasValue)
				{
					revision.Metadata[LoreRevision.ChangelistKey] = change.Value.ToString(System.Globalization.CultureInfo.InvariantCulture);
				}
				Revisions.Insert(0, revision);
			}

			public Task<List<LoreRevision>> ReadAsync(int count, string? fromRevision, CancellationToken cancellationToken)
			{
				Calls++;
				int start = (fromRevision == null) ? 0 : Revisions.FindIndex(x => x.Signature == fromRevision);
				if (start < 0)
				{
					return Task.FromResult(new List<LoreRevision>());
				}
				List<LoreRevision> page = Revisions.Skip(start).Take(count).ToList();
				RevisionsRead += page.Count;
				return Task.FromResult(page);
			}

			public int RevisionsRead { get; private set; }
			public int NumberCalls { get; private set; }
			public Func<LoreRevision, LoreRevision?>? TamperByNumber { get; set; }

			public Task<LoreRevision?> ReadByNumberAsync(long number, CancellationToken cancellationToken)
			{
				NumberCalls++;
				LoreRevision? revision = Revisions.FirstOrDefault(x => x.Number == number);
				return Task.FromResult((revision != null && TamperByNumber != null) ? TamperByNumber(revision) : revision);
			}
		}

		static FakeHistory CreateHistory(int count)
		{
			FakeHistory history = new FakeHistory();
			for (int idx = 1; idx <= count; idx++)
			{
				// CLs go up by 10; every 7th revision has no CL (eg. a reconcile commit)
				history.Prepend(idx, (idx % 7 == 0) ? null : 1000 + (idx * 10));
			}
			return history;
		}

		[Fact]
		public async Task IndexBuildsAndResolvesNearestChangeAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 16, InitialDepth = 50 };
			await index.RefreshAsync(CancellationToken.None);

			Assert.Equal(2000, index.Newest!.Value.Change);
			Assert.True(index.TryGetExact(1990, out LoreIndexEntry exact));
			Assert.Equal("sig99", exact.Signature);

			// 1995 isn't a mirrored CL: resolves to 1990
			Assert.True(index.TryGetAtOrBefore(1995, out LoreIndexEntry nearest));
			Assert.Equal(1990, nearest.Change);
			Assert.False(index.TryGetExact(1995, out _));

			// Revision 98 has no CL, so 1980 resolves to revision 97's CL 1970
			Assert.True(index.TryGetAtOrBefore(1985, out LoreIndexEntry skipped));
			Assert.Equal(1970, skipped.Change);

			Assert.True(index.IsNewerThanMirror(2001));
			Assert.False(index.TryGetAtOrBefore(1000, out _)); // older than the initial depth
		}

		[Fact]
		public async Task IndexRefreshesIncrementallyAsync()
		{
			FakeHistory history = CreateHistory(40);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 8, InitialDepth = 20 };
			await index.RefreshAsync(CancellationToken.None);
			int callsAfterBuild = history.Calls;

			history.Prepend(41, 1410);
			history.Prepend(42, 1420);
			int added = await index.RefreshAsync(CancellationToken.None);

			Assert.Equal(2, added);
			Assert.Equal(1420, index.Newest!.Value.Change);
			Assert.Equal(1, history.Calls - callsAfterBuild);
		}

		[Fact]
		public async Task IndexRebuildsWhenHistoryIsRewrittenAsync()
		{
			FakeHistory history = CreateHistory(30);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 8, InitialDepth = 20, MaxIncrementalDepth = 25 };
			await index.RefreshAsync(CancellationToken.None);

			// The branch is recreated: same CLs, new signatures
			FakeHistory rewritten = new FakeHistory();
			for (int idx = 1; idx <= 31; idx++)
			{
				rewritten.Prepend(idx, (idx % 7 == 0) ? null : 1000 + (idx * 10), $"new{idx}");
			}
			history.Revisions.Clear();
			history.Revisions.AddRange(rewritten.Revisions);

			await index.RefreshAsync(CancellationToken.None);
			Assert.True(index.TryGetExact(1300, out LoreIndexEntry entry));
			Assert.Equal("new30", entry.Signature);
		}

		[Fact]
		public async Task IndexExtendsIntoOlderHistoryAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 16, InitialDepth = 20 };
			await index.RefreshAsync(CancellationToken.None);
			Assert.False(index.TryGetAtOrBefore(1200, out _));

			Assert.True(await index.ExtendAsync(1200, 1000, CancellationToken.None));
			Assert.True(index.TryGetExact(1200, out LoreIndexEntry entry));
			Assert.Equal("sig20", entry.Signature);
			Assert.True(index.TryGetExact(2000, out _));
		}

		// Adds revisions up to `count` to a history from CreateHistory, numbered and with changelists the same way
		static void GrowHistory(FakeHistory history, int count)
		{
			for (int idx = (int)history.Revisions[0].Number + 1; idx <= count; idx++)
			{
				history.Prepend(idx, (idx % 7 == 0) ? null : 1000 + (idx * 10));
			}
		}

		[Fact]
		public async Task IndexFarBehindReadsDownToTheTargetAndLeavesAGapAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 8, InitialDepth = 20, MaxCatchUpDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);
			Assert.Equal(1810, index.Oldest!.Value.Change);

			// 100 revisions later, a sync to revision 195 (CL 2950) reads only revisions 200-195
			GrowHistory(history, 200);
			int calls = history.Calls;
			await index.RefreshAsync(2950, CancellationToken.None);
			Assert.Equal(1, history.Calls - calls);
			Assert.True(index.HasGap);
			Assert.Equal(3000, index.Newest!.Value.Change);
			Assert.True(index.TryGetExact(2950, out LoreIndexEntry target));
			Assert.Equal("sig195", target.Signature);

			// Changelists in the gap have no answer (the entry below it, CL 2000, would be the wrong revision); either side of it do
			Assert.True(index.IsInGap(2500));
			Assert.False(index.TryGetAtOrBefore(2500, out _));
			Assert.False(index.IsInGap(2000));
			Assert.False(index.TryGetAtOrBefore(2005, out _));
			Assert.True(index.TryGetAtOrBefore(2000, out LoreIndexEntry below));
			Assert.Equal("sig100", below.Signature);
			Assert.True(index.TryGetAtOrBefore(1995, out LoreIndexEntry belowGap));
			Assert.Equal(1990, belowGap.Change);

			// A lookup in the gap reads down to it, no further
			LoreIndexEntry? resolved = await LoreSync.ResolveChangeAsync(index, 2505, CancellationToken.None);
			Assert.Equal(2500, resolved!.Value.Change);
			Assert.True(index.IsInGap(2300));

			// Reading the rest closes it: every mirrored changelist from revision 81 up is there once
			await index.FillGapAsync(null, Int32.MaxValue, CancellationToken.None);
			Assert.False(index.HasGap);
			Assert.Equal(Enumerable.Range(81, 120).Where(x => x % 7 != 0).Select(x => 1000 + (x * 10)), index.Entries.Select(x => x.Change));
			Assert.True(index.TryGetExact(2300, out LoreIndexEntry filled));
			Assert.Equal("sig130", filled.Signature);
		}

		[Fact]
		public async Task IndexWalksAskForFewRevisionsFirstAsync()
		{
			// Lore fetches every revision a history call asks for, so a refresh that stops at the latest revision asks for a few, not a page
			FakeHistory history = CreateHistory(100);
			List<int> requested = new List<int>();
			LoreRevisionIndex.HistoryReader reader = (count, fromRevision, cancellationToken) =>
			{
				requested.Add(count);
				return history.ReadAsync(count, fromRevision, cancellationToken);
			};
			LoreRevisionIndex index = new LoreRevisionIndex(reader, null, NullLogger.Instance) { PageSize = 64, FirstPageSize = 4, InitialDepth = 20, MaxCatchUpDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);
			Assert.Equal(new[] { 4, 8, 8 }, requested); // 20 revisions: 4, then 8, then the 8 left

			GrowHistory(history, 300);
			requested.Clear();
			await index.RefreshAsync(Int32.MaxValue, CancellationToken.None);
			Assert.Equal(new[] { 4 }, requested);
			Assert.Equal(4000, index.Newest!.Value.Change);

			// A long walk grows to full pages
			requested.Clear();
			await index.FillGapAsync(null, Int32.MaxValue, CancellationToken.None);
			Assert.False(index.HasGap);
			Assert.Equal(new[] { 4, 8, 16, 32, 64 }, requested.Take(5));
			Assert.All(requested.Skip(4).SkipLast(1), x => Assert.Equal(64, x));
		}

		[Fact]
		public async Task IndexFindsAChangeFarDownByNumberAsync()
		{
			FakeHistory history = CreateHistory(100);
			EpicGames.Core.FileReference file = new EpicGames.Core.FileReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-index-{Guid.NewGuid():N}.json"));
			try
			{
				LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, file, NullLogger.Instance, history.ReadByNumberAsync) { PageSize = 8, FirstPageSize = 2, InitialDepth = 20, MaxCatchUpDepth = 10, MinNumberSearchDepth = 10 };
				await index.RefreshAsync(CancellationToken.None);
				GrowHistory(history, 400);

				// About 250 revisions below the latest: the refresh stops at the latest one, and the lookup goes by number
				int before = history.RevisionsRead;
				await index.RefreshAsync(2505, CancellationToken.None);
				Assert.True(index.HasGap);
				Assert.Equal(2500, (await LoreSync.ResolveChangeAsync(index, 2505, CancellationToken.None))!.Value.Change);
				Assert.True(history.RevisionsRead - before <= 2, $"read {history.RevisionsRead - before} revisions of history");
				Assert.True(history.NumberCalls < 20, $"{history.NumberCalls} lookups by number");
				Assert.True(index.HasGap);

				// Revision 147 has no changelist: CL 2475 is revision 146's (CL 2460), which answers up to revision 148's CL
				Assert.Equal(2460, (await LoreSync.ResolveChangeAsync(index, 2475, CancellationToken.None))!.Value.Change);
				Assert.True(index.TryGetAtOrBefore(2479, out LoreIndexEntry upTo) && upTo.Change == 2460);
				Assert.False(index.TryGetAtOrBefore(2480, out _));

				// Kept next to the index, not in it (builds that don't know them save the index without them), and read back with it
				Assert.DoesNotContain("sig150", System.IO.File.ReadAllText(file.FullName), StringComparison.Ordinal);
				Assert.Contains("sig150", System.IO.File.ReadAllText(file.FullName + ".found"), StringComparison.Ordinal);
				LoreRevisionIndex reloaded = new LoreRevisionIndex(history.ReadAsync, file, NullLogger.Instance);
				await reloaded.LoadAsync(CancellationToken.None);
				Assert.True(reloaded.TryGetExact(2500, out LoreIndexEntry exact));
				Assert.Equal("sig150", exact.Signature);
			}
			finally
			{
				EpicGames.Core.FileReference.Delete(file);
				EpicGames.Core.FileReference.Delete(new EpicGames.Core.FileReference(file.FullName + ".found"));
			}
		}

		[Fact]
		public async Task IndexFindsAChangeBelowTheOldestByNumberAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance, history.ReadByNumberAsync) { PageSize = 8, InitialDepth = 20, MinNumberSearchDepth = 5 };
			await index.RefreshAsync(CancellationToken.None);
			int before = history.RevisionsRead;

			// Revision 49 has no changelist, so CL 1495 is revision 48's (CL 1480)
			Assert.Equal(1480, (await LoreSync.ResolveChangeAsync(index, 1495, CancellationToken.None))!.Value.Change);
			Assert.Equal(1100, (await LoreSync.ResolveChangeAsync(index, 1105, CancellationToken.None))!.Value.Change);
			Assert.Equal(before, history.RevisionsRead);
		}

		[Fact]
		public async Task IndexReadsHistoryWhenANumberLookupLooksWrongAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance, history.ReadByNumberAsync) { PageSize = 8, InitialDepth = 20, MaxCatchUpDepth = 10, MinNumberSearchDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);
			GrowHistory(history, 400);
			await index.RefreshAsync(2505, CancellationToken.None);

			// Lookups answering with another revision than the one asked for: history answers instead, with the same result
			history.TamperByNumber = x => (x.Number >= 200 && x.Number < 300) ? history.Revisions.First(y => y.Number == x.Number + 1) : x;
			int before = history.RevisionsRead;
			Assert.Equal(2500, (await LoreSync.ResolveChangeAsync(index, 2505, CancellationToken.None))!.Value.Change);
			Assert.True(history.RevisionsRead - before > 200);
		}

		[Fact]
		public async Task IndexReadsHistoryForChangesCloseToTheTopAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance, history.ReadByNumberAsync) { PageSize = 8, InitialDepth = 20, MaxCatchUpDepth = 10, MinNumberSearchDepth = 50 };
			await index.RefreshAsync(CancellationToken.None);
			GrowHistory(history, 400);

			// About 20 revisions below the latest: read from history, no lookups by number
			await index.RefreshAsync(4805, CancellationToken.None);
			Assert.Equal(4800, (await LoreSync.ResolveChangeAsync(index, 4805, CancellationToken.None))!.Value.Change);
			Assert.Equal(0, history.NumberCalls);
		}

		[Fact]
		public async Task IndexCatchesUpWhenNotFarBehindAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 8, InitialDepth = 20, MaxCatchUpDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);

			GrowHistory(history, 108);
			await index.RefreshAsync(2050, CancellationToken.None);
			Assert.False(index.HasGap);
			Assert.True(index.TryGetExact(2010, out _));
		}

		[Fact]
		public async Task IndexFarBehindWithAnIndexedTargetReadsOnlyTheLatestRevisionAsync()
		{
			// A backward sync to a changelist indexed already, a long time later
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 8, InitialDepth = 20, MaxCatchUpDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);

			GrowHistory(history, 300);
			await index.RefreshAsync(1900, CancellationToken.None);
			Assert.True(index.HasGap);
			Assert.Equal(4000, index.Newest!.Value.Change);
			Assert.Equal(1900, (await LoreSync.ResolveChangeAsync(index, 1900, CancellationToken.None))!.Value.Change);
			Assert.True(index.IsInGap(3000));
		}

		[Fact]
		public async Task IndexKeepsOneGapAndDropsTheEntriesBelowAnOlderOneAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 8, InitialDepth = 20, MaxCatchUpDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);
			GrowHistory(history, 200);
			await index.RefreshAsync(2950, CancellationToken.None);

			// A second long absence: revisions 195-200 stay, the ones below the first gap go, and that gap is now older history to extend into
			GrowHistory(history, 300);
			await index.RefreshAsync(3950, CancellationToken.None);
			Assert.True(index.HasGap);
			Assert.Equal(2950, index.Oldest!.Value.Change);
			Assert.True(index.HasOlderHistory);
			Assert.True(index.IsInGap(3500));
			Assert.False(index.TryGetAtOrBefore(1900, out _));

			Assert.True(await index.ExtendAsync(1900, 1000, CancellationToken.None));
			Assert.True(index.TryGetExact(1900, out LoreIndexEntry extended));
			Assert.Equal("sig90", extended.Signature);
			Assert.True(index.IsInGap(3500));
			Assert.True(index.TryGetExact(3000, out _));
		}

		[Fact]
		public async Task IndexGapIsSavedWithTheEntriesAndSurvivesAnInterruptedFillAsync()
		{
			FakeHistory history = CreateHistory(100);
			EpicGames.Core.FileReference file = new EpicGames.Core.FileReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-index-{Guid.NewGuid():N}.json"));
			try
			{
				int failAfter = Int32.MaxValue;
				LoreRevisionIndex.HistoryReader reader = (count, fromRevision, cancellationToken) => (history.Calls >= failAfter) ? throw new InvalidOperationException("lore history failed (code 143)") : history.ReadAsync(count, fromRevision, cancellationToken);
				LoreRevisionIndex index = new LoreRevisionIndex(reader, file, NullLogger.Instance) { PageSize = 8, InitialDepth = 20, MaxCatchUpDepth = 10 };
				await index.RefreshAsync(CancellationToken.None);
				GrowHistory(history, 200);
				await index.RefreshAsync(2950, CancellationToken.None);

				// Builds that read only version 2 rebuild an index with a gap rather than take it for contiguous
				Assert.Contains("\"Version\":3", System.IO.File.ReadAllText(file.FullName), StringComparison.Ordinal);

				// Part of the gap is read and saved; then the walk fails (eg. UGS is killed)
				await index.FillGapAsync(null, 16, CancellationToken.None);
				failAfter = history.Calls;
				await Assert.ThrowsAsync<InvalidOperationException>(() => index.FillGapAsync(null, Int32.MaxValue, CancellationToken.None));

				LoreRevisionIndex reloaded = new LoreRevisionIndex(history.ReadAsync, file, NullLogger.Instance) { PageSize = 8 };
				await reloaded.LoadAsync(CancellationToken.None);
				Assert.True(reloaded.HasGap);
				Assert.True(reloaded.TryGetExact(2800, out _)); // read before the failure
				Assert.False(reloaded.TryGetAtOrBefore(2300, out _));
				Assert.True(reloaded.TryGetExact(1900, out _));

				await reloaded.FillGapAsync(null, Int32.MaxValue, CancellationToken.None);
				Assert.False(reloaded.HasGap);
				Assert.True(reloaded.TryGetExact(2300, out _));
				Assert.Contains("\"Version\":2", System.IO.File.ReadAllText(file.FullName), StringComparison.Ordinal);
			}
			finally
			{
				EpicGames.Core.FileReference.Delete(file);
			}
		}

		[Fact]
		public async Task LastCodeChangeReadsTheGapInsteadOfSkippingItAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 8, InitialDepth = 20, MaxCatchUpDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);
			GrowHistory(history, 200);
			await index.RefreshAsync(2950, CancellationToken.None);

			// Only revision 150 (CL 2500, in the gap) and revision 90 (CL 1900, below it) change code
			static Task<IReadOnlyList<string>> ReadDelta(string signature, CancellationToken cancellationToken)
			{
				IReadOnlyList<string> files = (signature == "sig150" || signature == "sig90") ? new[] { "Engine/Source/Foo.cpp" } : new[] { "MyGame/Content/Foo.uasset" };
				return Task.FromResult(files);
			}
			LoreCodeChangeFinder finder = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), null, "test", NullLogger.Instance);

			// From the cache alone there's no answer across the gap
			Assert.Null(await finder.FindAsync(index, 2950, null, CancellationToken.None, cachedOnly: true));

			Assert.Equal(2500, await finder.FindAsync(index, 2950, null, CancellationToken.None));
			Assert.True(index.TryGetExact(2500, out _));
		}

		[Fact]
		public async Task LastCodeChangeReadsFewRevisionsBelowTheGapFirstAsync()
		{
			FakeHistory history = CreateHistory(100);
			List<int> requested = new List<int>();
			LoreRevisionIndex.HistoryReader reader = (count, fromRevision, cancellationToken) =>
			{
				requested.Add(count);
				return history.ReadAsync(count, fromRevision, cancellationToken);
			};
			LoreRevisionIndex index = new LoreRevisionIndex(reader, null, NullLogger.Instance) { PageSize = 64, FirstPageSize = 2, InitialDepth = 20, MaxCatchUpDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);
			GrowHistory(history, 200);
			await index.RefreshAsync(2950, CancellationToken.None);

			// Revision 192 (CL 2920), just below the top of the gap, is the code change
			static Task<IReadOnlyList<string>> ReadDelta(string signature, CancellationToken cancellationToken)
			{
				IReadOnlyList<string> files = (signature == "sig192") ? new[] { "Engine/Source/Foo.cpp" } : new[] { "MyGame/Content/Foo.uasset" };
				return Task.FromResult(files);
			}
			LoreCodeChangeFinder finder = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), null, "test", NullLogger.Instance);

			requested.Clear();
			Assert.Equal(2920, await finder.FindAsync(index, 2950, null, CancellationToken.None));
			Assert.True(requested.Sum() < 10, $"read {requested.Sum()} revisions ({String.Join(", ", requested)})");
			Assert.True(index.HasGap);
		}

		[Fact]
		public void DepotPathRecordsOnlyCoverExactMatches()
		{
			Dictionary<string, LorePerforceSync.DepotRevision?> atChange = new Dictionary<string, LorePerforceSync.DepotRevision?>(StringComparer.OrdinalIgnoreCase)
			{
				["Engine/A.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Engine/A.cpp", 5, EpicGames.Perforce.FileAction.Edit),
				["Engine/B.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Engine/B.cpp", 3, EpicGames.Perforce.FileAction.Edit),
				["Engine/C.cpp"] = null, // two depot files map here
				["Engine/D.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Engine/D.cpp", 4, EpicGames.Perforce.FileAction.Delete),
				["Imported/E.cpp"] = new LorePerforceSync.DepotRevision("//Other/Main/Imported/E.cpp", 2, EpicGames.Perforce.FileAction.Add),
				["Failed/F.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Failed/F.cpp", 1, EpicGames.Perforce.FileAction.Add),
				["Engine/G.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Engine/G.cpp", 7, EpicGames.Perforce.FileAction.Delete),
			};
			Dictionary<string, LorePerforceSync.DepotRevision?> have = new Dictionary<string, LorePerforceSync.DepotRevision?>(StringComparer.OrdinalIgnoreCase)
			{
				["Engine/A.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Engine/A.cpp", 4, EpicGames.Perforce.FileAction.None),
				["Engine/B.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Engine/B.cpp", 3, EpicGames.Perforce.FileAction.None),
				["Engine/G.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Engine/G.cpp", 6, EpicGames.Perforce.FileAction.None),
			};
			HashSet<string> failedFolders = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "Failed" };

			// D.cpp and G.cpp are deleted at the changelist: G's record goes, D has none
			LorePerforceSync.DepotPathPlan plan = LorePerforceSync.PlanDepotPathRecords(new[] { "Engine/A.cpp", "engine/b.cpp", "Engine/C.cpp", "Engine/D.cpp", "Engine/G.cpp", "Engine/Missing.cpp", "Imported/E.cpp", "Failed/F.cpp" }, 100, atChange, have, failedFolders);

			Assert.Equal(new[] { "//Depot/Main/Engine/A.cpp#5", "//Depot/Main/Engine/G.cpp#0", "//Other/Main/Imported/E.cpp#2" }, plan.Specs.Select(x => x.Spec));
			Assert.Equal(new[] { "Engine/C.cpp", "Engine/Missing.cpp", "Failed/F.cpp" }, plan.ByClientPath);
			Assert.Equal(2, plan.AlreadyRecorded);
		}

		[Fact]
		public void DepotPathRemovalsOnlyCoverFilesWithARecord()
		{
			Dictionary<string, LorePerforceSync.DepotRevision?> have = new Dictionary<string, LorePerforceSync.DepotRevision?>(StringComparer.OrdinalIgnoreCase)
			{
				["Engine/A.cpp"] = new LorePerforceSync.DepotRevision("//Depot/Main/Engine/A.cpp", 4, EpicGames.Perforce.FileAction.None),
				["Engine/C.cpp"] = null,
			};

			LorePerforceSync.DepotPathPlan plan = LorePerforceSync.PlanDepotPathRecords(new[] { "Engine/A.cpp", "Engine/C.cpp", "Engine/NotSynced.cpp" }, 0, new Dictionary<string, LorePerforceSync.DepotRevision?>(), have, new HashSet<string>());

			Assert.Equal(new[] { "//Depot/Main/Engine/A.cpp#0" }, plan.Specs.Select(x => x.Spec));
			Assert.Equal(new[] { "Engine/C.cpp" }, plan.ByClientPath);
			Assert.Equal(1, plan.AlreadyRecorded);
		}

		[Fact]
		public void FolderRecordsOnlyCoverFoldersThatRecordExactlyTheFiles()
		{
			List<(string, bool)> preview = new List<(string, bool)>
			{
				("A/x.cpp", false), ("A/y.cpp", false),
				("B/x.cpp", false), ("B/sub/filtered.cpp", false), // not on disk: B and B/sub can't be wildcards
				("C/kept.h", false),                                // kept with local edits: not recorded
				("D/old.h", true), ("D/z.h", false),                // removing the record of a file not on disk is right
				("E/del.h", true),                                  // removing the record of a file on disk isn't
				("G/1.h", false), ("G/2.h", false), ("G/3.h", false),
				("H/a/1.h", false), ("H/a/2.h", false), ("H/b/1.h", false),
			};
			List<string> toRecord = new List<string> { "A/x.cpp", "A/y.cpp", "B/x.cpp", "D/z.h", "E/del.h", "F/unlisted.h", "G/1.h", "G/2.h", "G/3.h", "H/a/1.h", "H/a/2.h", "H/b/1.h" };

			(List<(string Folder, int Files)> folders, List<string> files) = LorePerforceSync.PlanFolderRecords(preview, toRecord, 2);

			Assert.Equal(new[] { "A", "D", "H/a", "H/b" }, folders.Select(x => x.Folder));
			Assert.Equal(new[] { "B/x.cpp", "E/del.h", "F/unlisted.h", "G/1.h", "G/2.h", "G/3.h" }, files);
		}

		[Fact]
		public void FolderRecordsStayInsideThePreviewedFolders()
		{
			List<(string, bool)> preview = new List<(string, bool)> { ("A/B/C/D/x.h", false) };
			List<string> toRecord = new List<string> { "A/B/C/D/x.h", "A/B/C/E/y.h" };

			// Without the previewed folders every folder up to the workspace root looks safe, though A/B/C/E was never previewed
			(List<(string Folder, int Files)> unbounded, _) = LorePerforceSync.PlanFolderRecords(preview, toRecord, 10);
			Assert.Equal(new[] { "" }, unbounded.Select(x => x.Folder));

			(List<(string Folder, int Files)> folders, List<string> files) = LorePerforceSync.PlanFolderRecords(preview, toRecord, 10, new[] { "A/B/C/D" });
			Assert.Equal(new[] { "A/B/C/D" }, folders.Select(x => x.Folder));
			Assert.Equal(new[] { "A/B/C/E/y.h" }, files);
		}

		[Fact]
		public async Task IndexKeepsExtendedHistoryWhenTheWalkFailsAsync()
		{
			FakeHistory history = CreateHistory(6000);
			EpicGames.Core.FileReference file = new EpicGames.Core.FileReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-index-{Guid.NewGuid():N}.json"));
			try
			{
				int failAfter = Int32.MaxValue;
				LoreRevisionIndex.HistoryReader reader = (count, fromRevision, cancellationToken) => (history.Calls >= failAfter) ? throw new InvalidOperationException("lore history failed (code 143)") : history.ReadAsync(count, fromRevision, cancellationToken);
				LoreRevisionIndex index = new LoreRevisionIndex(reader, file, NullLogger.Instance) { PageSize = 500, FirstPageSize = 500, InitialDepth = 20 };
				await index.RefreshAsync(CancellationToken.None);
				int oldestBefore = index.Oldest!.Value.Change;

				// The first chunk (2,500 revisions, 5 pages) completes; the walk fails in the second
				failAfter = history.Calls + 7;
				await Assert.ThrowsAsync<InvalidOperationException>(() => index.ExtendAsync(1200, 100000, CancellationToken.None));

				LoreRevisionIndex reloaded = new LoreRevisionIndex(history.ReadAsync, file, NullLogger.Instance) { PageSize = 500, InitialDepth = 20 };
				await reloaded.LoadAsync(CancellationToken.None);
				Assert.True(reloaded.Oldest!.Value.Change < oldestBefore - 20000);
				Assert.True(await reloaded.ExtendAsync(1200, 100000, CancellationToken.None));
				Assert.True(reloaded.TryGetExact(1200, out LoreIndexEntry entry));
				Assert.Equal("sig20", entry.Signature);
			}
			finally
			{
				EpicGames.Core.FileReference.Delete(file);
			}
		}

		[Fact]
		public async Task IndexKeepsNewestRevisionForRepeatedChangeAsync()
		{
			FakeHistory history = new FakeHistory();
			history.Prepend(1, 500);
			history.Prepend(2, 500); // initial import batches share the snapshot CL
			history.Prepend(3, 500);
			history.Prepend(4, 510);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance);
			await index.RefreshAsync(CancellationToken.None);

			Assert.True(index.TryGetExact(500, out LoreIndexEntry entry));
			Assert.Equal("sig3", entry.Signature);
			Assert.Equal(2, index.Count);
		}

		static readonly string[] s_syncPaths = { "/*", "/Engine/...", "/MyGame/...", "/Samples/Games/Lyra/..." };

		static readonly string[] s_samplePaths =
		{
			"GenerateProjectFiles.bat", "Default.uprojectdirs", "QAGame/QAGame.uproject", "Sandbox/Foo/Bar.uasset", "Samples/Games/Other/Content/X.uasset",
			"Samples/Games/Lyra/Content/Y.uasset", "Engine/Binaries/Win64/UnrealEditor.exe", "Engine/Binaries/Mac/UnrealEditor", "Engine/Binaries/Win64/UnrealEditor.pdb",
			"Engine/Source/Runtime/Core/Private/Misc/Paths.cpp", "Engine/Source/Editor/UnrealEd/Private/Editor.cpp", "Engine/Content/Tutorial/Intro.uasset",
			"Engine/Content/Tutorial/Keep/Intro.uasset", "engine/content/tutorial/lower.uasset", "MyGame/Content/__ExternalActors__/A/B/C.uasset",
			"MyGame/Plugins/GameFeatures/FeatureA/Content/Hat.uasset", "MyGame/Plugins/GameFeatures/FeatureA/Docs/Readme.md",
			"MyGame/Plugins/Foo/Content/Bar.umap", "MyGame/Build/Build.version", "Engine/Build/Build.version", "MyGame/Extras/Mac/Tool.dylib",
			"Engine/Extras/ThirdPartyNotUE/Foo.zip", "Engine/Platforms/Mac/Source/Mac.cpp", "MyGame/Platforms/PlatformA/Config/PlatformAEngine.ini",
		};

		static void AssertViewMatchesFilter(string[] syncPaths, string[] rules, string[] paths)
		{
			FileFilter syncPathsFilter = new FileFilter(FileFilterType.Exclude);
			foreach (string syncPath in syncPaths)
			{
				syncPathsFilter.Include(syncPath);
			}
			FileFilter filter = WorkspaceUpdate.CreateTransferFilter(WorkspaceUpdate.CreateSyncFileFilter(rules), WorkspaceUpdateOptions.Sync);
			LoreViewMatcher matcher = new LoreViewMatcher(LoreViewBuilder.Build(syncPaths, rules, new[] { WorkspaceUpdate.BuildVersionFileName }));

			foreach (string path in paths)
			{
				bool expected = syncPathsFilter.Matches("/" + path) && filter.Matches("/" + path);
				Assert.True(expected == matcher.Matches(path), $"{path}: UGS {(expected ? "includes" : "excludes")} it, the Lore view does not");
			}
		}

		[Theory]
		[InlineData(0)]
		[InlineData(499)]
		[InlineData(500)]
		[InlineData(1183)]
		[InlineData(1500)]
		public void HaveTableBatchesHoldEveryPathOnce(int count)
		{
			List<string> paths = Enumerable.Range(0, count).Select(x => $"Dir/File{x}.cpp").ToList();
			List<IReadOnlyList<string>> batches = LorePerforceSync.SplitIntoBatches(paths, 500);
			Assert.Equal(paths, batches.SelectMany(x => x));
			Assert.All(batches, x => Assert.InRange(x.Count, 1, 500));
		}

		[Fact]
		public void ViewMatchesFilterForCategoryExclusions()
		{
			string[] rules =
			{
				"-/Engine/Binaries/Mac/...", "-*.pdb", "-/Engine/Content/Tutorial/...", "/Engine/Content/Tutorial/Keep/...", "-.../Mac/...",
				"-/MyGame/Plugins/GameFeatures/FeatureA/...", "/MyGame/Plugins/GameFeatures/FeatureA/Docs/...", "-/Engine/Extras/ThirdPartyNotUE/",
				"-/MyGame/Platforms/PlatformA/...",
			};
			AssertViewMatchesFilter(s_syncPaths, rules, s_samplePaths);
		}

		[Fact]
		public void ViewMatchesFilterForUnanchoredIncludes()
		{
			// An unanchored include can't pull in files outside the sync paths (eg. QAGame/QAGame.uproject)
			string[] rules = { "-*.uproject", "*.uproject", "-.../Content/...", ".../Content/__ExternalActors__/..." };
			AssertViewMatchesFilter(s_syncPaths, rules, s_samplePaths);
		}

		[Fact]
		public void ViewMatchesFilterForWholeStream()
		{
			string[] rules = { "-/Sandbox/...", "-*.pdb" };
			AssertViewMatchesFilter(new[] { "/..." }, rules, s_samplePaths);
		}

		[Fact]
		public void TopLevelSyncPathIsFilesOnly()
		{
			List<string> view = LoreViewBuilder.Build(new[] { "/*", "/Engine/..." }, Array.Empty<string>());
			int fileLine = view.IndexOf("!/*");
			Assert.True(fileLine > 0);
			Assert.Equal("/*/", view[fileLine + 1]);
			Assert.True(view.IndexOf("!/Engine/**") > fileLine + 1);

			LoreViewMatcher matcher = new LoreViewMatcher(view);
			Assert.True(matcher.Matches("RunUAT.bat"));
			Assert.False(matcher.Matches("Sandbox/Foo.txt"));
			Assert.True(matcher.Matches("Engine/Foo.txt"));
		}

		[Fact]
		public void IncludingAFolderDoesNotIncludeItsContents()
		{
			// As Lore 0.10.0 does on the safety workspace: '!/*' after '/**' brings in the top-level folders, not the files below them
			string[] view = { "/**", "!/*", "!/Engine/Source/Runtime/Core/**", "/Engine/Source/Runtime/Core/Public/Misc/**" };
			LoreViewMatcher matcher = new LoreViewMatcher(view);
			Assert.True(matcher.Matches("GenerateProjectFiles.bat"));
			Assert.False(matcher.Matches("Engine/Content/Localization/Category/en/Category.po"));
			Assert.True(matcher.Matches("Engine/Source/Runtime/Core/Public/Core.h"));
			Assert.False(matcher.Matches("Engine/Source/Runtime/Core/Public/Misc/AES.h"));
			Assert.True(new LoreViewMatcher(view.Append("!/Engine/Content/Localization/Category/en/**")).Matches("Engine/Content/Localization/Category/en/Category.po"));
		}

		[Theory]
		[InlineData("lore.example.com/Game", "lore.example.com", "lores://lore.example.com/Game")]
		[InlineData("lores://lore.example.com/Studio/Game", "lore.example.com", "lores://lore.example.com/Studio/Game")]
		public void RemotesAreParsed(string remote, string host, string url)
		{
			Assert.Equal(host, LoreAccess.GetHost(remote));
			Assert.Equal(url, LoreAccess.GetRepositoryAddress(remote));
		}

		[Fact]
		public void WorkspaceBackendSettingsRoundTrip()
		{
			EpicGames.Core.DirectoryReference rootDir = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-settings-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference.CreateDirectory(rootDir);

			UserWorkspaceSettings settings = new UserWorkspaceSettings { RootDir = rootDir, Backend = WorkspaceBackend.Lore, Lore = new LoreWorkspaceSettings { Remote = "lore.example.com/Game", Branch = "release-1.0", SharedStore = @"E:\LoreStore", Stream = "//Depot/Release-1.0", AllWrite = true, TakeoverChange = 781768, TakeoverRevision = RevA } };
			settings.Save(NullLogger.Instance);

			Assert.True(UserWorkspaceSettings.TryLoad(rootDir, out UserWorkspaceSettings? loaded));
			Assert.Equal(WorkspaceBackend.Lore, loaded!.Backend);
			Assert.Equal("lore.example.com/Game", loaded.Lore!.Remote);
			Assert.Equal("release-1.0", loaded.Lore.Branch);
			Assert.Equal(@"E:\LoreStore", loaded.Lore.SharedStore);
			Assert.Equal("//Depot/Release-1.0", loaded.Lore.Stream);
			Assert.True(loaded.Lore.AllWrite);
			Assert.Equal(781768, loaded.Lore.TakeoverChange);
			Assert.Equal(RevA, loaded.Lore.TakeoverRevision);

			// Settings written before the Lore backend existed load as Perforce workspaces
			EpicGames.Core.FileReference.WriteAllText(UserWorkspaceSettings.GetConfigFile(rootDir), "{ \"ClientName\": \"old\" }");
			Assert.True(UserWorkspaceSettings.TryLoad(rootDir, out UserWorkspaceSettings? old));
			Assert.Equal(WorkspaceBackend.Perforce, old!.Backend);
			Assert.Null(old.Lore);
		}

		[Fact]
		public void SyncedRecordsSurviveAFailureAfterLoreWroteAndAResetDataFolder()
		{
			EpicGames.Core.DirectoryReference rootDir = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-records-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference dataFolder = EpicGames.Core.DirectoryReference.Combine(rootDir, ".ugs");
			EpicGames.Core.DirectoryReference.CreateDirectory(dataFolder);
			EpicGames.Core.DirectoryReference.CreateDirectory(EpicGames.Core.DirectoryReference.Combine(rootDir, ".lore"));

			LoreSyncedRecords.Activate(dataFolder);

			// A transfer to 150 stops after Lore wrote it (the instance mirrors 150): the next one settles its records as written
			LoreSyncedRecords.AddProvisional(dataFolder, new[] { "A.cpp", "B.cpp", "Kept.cpp" }, new[] { "Kept.cpp" }, 150);
			LoreSyncedRecords.SettleProvisional(dataFolder, 150);

			// A transfer to 180 stops before Lore finished (the instance still mirrors 150): its records are dropped, the written ones stay
			LoreSyncedRecords.AddProvisional(dataFolder, new[] { "C.cpp" }, Array.Empty<string>(), 180);
			Assert.Equal(new Dictionary<string, int> { ["C.cpp"] = 180 }, LoreSyncedRecords.LoadPending(dataFolder).Provisional);
			LoreSyncedRecords.SettleProvisional(dataFolder, 150);
			LoreRecordsPending pending = LoreSyncedRecords.LoadPending(dataFolder);
			Assert.Equal(new Dictionary<string, int> { ["A.cpp"] = 150, ["B.cpp"] = 150 }, pending.Changes);
			Assert.Empty(pending.Provisional);

			// The repair is only marked started while one is pending
			LoreSyncedRecords.MarkRepairStarted(dataFolder);
			Assert.False(LoreSyncedRecords.LoadPending(dataFolder).RepairStarted);
			pending.RepairChange = 140;
			LoreSyncedRecords.SavePending(dataFolder, pending);
			LoreSyncedRecords.MarkRepairStarted(dataFolder);

			// The .ugs folder is reset: the marker and the records to make come back from the Lore instance's copies
			EpicGames.Core.DirectoryReference.Delete(dataFolder, true);
			EpicGames.Core.DirectoryReference.CreateDirectory(dataFolder);
			Assert.True(LoreSyncedRecords.IsActive(dataFolder));
			LoreRecordsPending restored = LoreSyncedRecords.LoadPending(dataFolder);
			Assert.Equal(pending.Changes, restored.Changes);
			Assert.Equal(140, restored.RepairChange);
			Assert.True(restored.RepairStarted);

			LoreSyncedRecords.Deactivate(dataFolder);
			Assert.False(LoreSyncedRecords.IsActive(dataFolder));
			Assert.True(LoreSyncedRecords.LoadPending(dataFolder).IsEmpty);
			EpicGames.Core.DirectoryReference.Delete(rootDir, true);
		}

		[Fact]
		public void FilesRecordedBeforeLoreWroteSettleAgainstTheInstance()
		{
			EpicGames.Core.DirectoryReference rootDir = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-prerecord-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference dataFolder = EpicGames.Core.DirectoryReference.Combine(rootDir, ".ugs");
			EpicGames.Core.DirectoryReference.CreateDirectory(dataFolder);
			LoreSyncedRecords.Activate(dataFolder);

			// A backward transfer from 200 to 150 recorded A and B at 150 before Lore wrote, and Lore wrote 150: nothing left to record
			LoreSyncedRecords.AddProvisional(dataFolder, new[] { "A.cpp", "B.cpp" }, Array.Empty<string>(), 150);
			LoreSyncedRecords.MarkPreRecorded(dataFolder, new[] { "A.cpp", "B.cpp" }, 150);
			Assert.False(LoreSyncedRecords.LoadPending(dataFolder).IsEmpty);
			LoreSyncedRecords.SettleProvisional(dataFolder, 150);
			Assert.True(LoreSyncedRecords.LoadPending(dataFolder).IsEmpty);

			// An older record still pending for a file recorded ahead (eg. left by the settle at the start of a retried transfer) goes too:
			// making it would put Perforce back at the newer changelist
			LoreSyncedRecords.SavePending(dataFolder, new LoreRecordsPending { Changes = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase) { ["A.cpp"] = 200 } });
			LoreSyncedRecords.AddProvisional(dataFolder, new[] { "A.cpp" }, Array.Empty<string>(), 150);
			LoreSyncedRecords.MarkPreRecorded(dataFolder, new[] { "A.cpp" }, 150);
			LoreSyncedRecords.SettleProvisional(dataFolder, 150);
			Assert.True(LoreSyncedRecords.LoadPending(dataFolder).IsEmpty);

			// The same transfer stopped before Lore wrote (the instance still mirrors 200): the records go back to 200
			LoreSyncedRecords.AddProvisional(dataFolder, new[] { "A.cpp", "B.cpp" }, Array.Empty<string>(), 150);
			LoreSyncedRecords.MarkPreRecorded(dataFolder, new[] { "A.cpp", "B.cpp" }, 150);
			LoreSyncedRecords.SettleProvisional(dataFolder, 200);
			LoreRecordsPending pending = LoreSyncedRecords.LoadPending(dataFolder);
			Assert.Equal(new Dictionary<string, int> { ["A.cpp"] = 200, ["B.cpp"] = 200 }, pending.Changes);
			Assert.Empty(pending.Provisional);
			Assert.Empty(pending.PreRecorded);

			// A file put back after a conflict loses its mark; one Lore wrote but not recorded ahead is recorded as before
			LoreSyncedRecords.SavePending(dataFolder, new LoreRecordsPending());
			LoreSyncedRecords.AddProvisional(dataFolder, new[] { "A.cpp", "C.cpp" }, Array.Empty<string>(), 150);
			LoreSyncedRecords.MarkPreRecorded(dataFolder, new[] { "A.cpp" }, 150);
			LoreSyncedRecords.UnmarkPreRecorded(dataFolder, new[] { "A.cpp" });
			LoreSyncedRecords.ForgetProvisional(dataFolder, new[] { "A.cpp" });
			LoreSyncedRecords.SettleProvisional(dataFolder, 150);
			Assert.Equal(new Dictionary<string, int> { ["C.cpp"] = 150 }, LoreSyncedRecords.LoadPending(dataFolder).Changes);
			EpicGames.Core.DirectoryReference.Delete(rootDir, true);
		}

		[Theory]
		[InlineData("/Engine/Content/...", "/Engine/Content/**", true)]
		[InlineData("*.pdb", "**/*.pdb", false)]
		[InlineData(".../Mac/...", "**/Mac/**", false)]
		[InlineData("/MyGame/Plugins/.../Content/...", "/MyGame/Plugins/**/Content/**", true)]
		[InlineData("Foo/", "**/Foo/**", false)]
		[InlineData("/Engine/Binaries/Win64/UnrealEditor*.pdb", "/Engine/Binaries/Win64/UnrealEditor*.pdb", true)]
		[InlineData("\\Engine\\Extras\\", "/Engine/Extras/**", true)]
		[InlineData("/Odd/[Name]?.txt", "/Odd/\\[Name\\]\\?.txt", true)]
		public void PatternsConvertToGlobs(string pattern, string expected, bool expectedAnchored)
		{
			Assert.Equal(expected, LoreViewBuilder.ConvertPattern(pattern, out bool anchored));
			Assert.Equal(expectedAnchored, anchored);
		}

		[Fact]
		public void LocalChangesRefusalIsRecognized()
		{
			// Recorded from a sync over two edited files: Lore names each file, then fails without writing anything
			LoreOutputParser parser = new LoreOutputParser();
			List<LoreEvent> events = Parse(parser,
				"{\"tagName\":\"log\",\"data\":{\"level\":\"error\",\"category\":0,\"timestamp\":1790952018281,\"location\":\"lore_revision::fs::realize\",\"message\":\"File has local changes: Engine/Source/Programs/UnrealGameSync/UnrealGameSync/Forms/FilterChangeWindow.cs (incoming size 21261 bytes, file system size 8842 bytes)\"}}",
				"{\"tagName\":\"complete\",\"data\":{\"status\":44,\"error\":{\"errorCode\":44,\"message\":\"Local modifications prevent synchronization\",\"traceLocations\":[]}}}");
			LoreCommandResult result = parser.GetResult("sync", 1, TimeSpan.Zero);
			Assert.False(result.Succeeded);
			Assert.Equal(LoreException.LocalChangesErrorCode, result.Status);
			Assert.Equal("Engine/Source/Programs/UnrealGameSync/UnrealGameSync/Forms/FilterChangeWindow.cs", LoreLocalChangesException.TryParsePath(events[0].GetString("message")));
		}

		[Theory]
		[InlineData("File has local changes: Engine/Source/Foo.cs (incoming size 21261 bytes, file system size 8842 bytes)", "Engine/Source/Foo.cs")]
		[InlineData("File has local changes: Some Dir/a (b).txt (incoming size 1 bytes, file system size 2 bytes)", "Some Dir/a (b).txt")]
		[InlineData("Local modifications prevent synchronization", null)]
		public void LocalChangeMessagesAreParsed(string message, string? expected)
		{
			Assert.Equal(expected, LoreLocalChangesException.TryParsePath(message));
		}

		[Fact]
		public void DeletedDirectoryRefusalNamesItsFiles()
		{
			// Recorded (Lore 0.10.0): a sync deleting a plugin folder refuses over a file in it, listed under each folder it deletes
			LoreLocalChangeCollector collector = new LoreLocalChangeCollector();
			foreach (string message in new[]
			{
				"Verifying 25867 changes with local file system",
				"Deleted directory has modified files in file system: Engine/Plugins/Verse/VerseInput/Source",
				"  V Engine/Plugins/Verse/VerseInput/Source/VerseInput/VerseInput.Build.cs : size 1174 mtime 1789421188865",
				"  Revision state   : mode 0 size 1174 hash cd1bb7f79e3836b5cf46d43f27ea605e612ee127d8e4aa37d0e2ebd84c8e6e8e",
				"Deleted directory has modified files in file system: Engine/Plugins/Verse/VerseInput",
				"  V Engine/Plugins/Verse/VerseInput/Source/VerseInput/VerseInput.Build.cs : size 1174 mtime 1789421188865",
				"  Revision state   : mode 0 size 1174 hash cd1bb7f79e3836b5cf46d43f27ea605e612ee127d8e4aa37d0e2ebd84c8e6e8e",
				"File has local changes: Engine/Source/Foo.cs (incoming size 2 bytes, file system size 3 bytes)",
				"  V Engine/Source/NotListed.cs : size 1 mtime 1",
			})
			{
				collector.Add(message);
			}
			Assert.Equal(new[] { "Engine/Plugins/Verse/VerseInput/Source/VerseInput/VerseInput.Build.cs", "Engine/Source/Foo.cs" }, collector.Paths);
		}

		static LoreCodeChangeFinder CreateCodeChangeFinder(LoreCodeChangeFinder.DeltaReader readDelta, params string[] codeRules)
		{
			return new LoreCodeChangeFinder(readDelta, new[] { "/*", "/Engine/...", "/MyGame/..." }, "//Depot/Main", codeRules, null, "test", NullLogger.Instance);
		}

		[Fact]
		public void CodeChangesTouchTheSyncPathsAndContainCode()
		{
			LoreCodeChangeFinder finder = CreateCodeChangeFinder((sig, ct) => Task.FromResult<IReadOnlyList<string>>(Array.Empty<string>()));
			Assert.True(finder.IsCodeChange(new[] { "Engine/Source/Runtime/Core/Private/Foo.cpp" }));
			Assert.True(finder.IsCodeChange(new[] { "MyGame/Plugins/Bar/Bar.uplugin" }));
			Assert.False(finder.IsCodeChange(new[] { "MyGame/Content/Foo.uasset" }));

			// As with p4 changes over the sync paths plus p4 describe: the change has to touch a sync path, but the code file can be anywhere
			Assert.False(finder.IsCodeChange(new[] { "Samples/Games/Other/Source/Foo.cpp" }));
			Assert.True(finder.IsCodeChange(new[] { "Samples/Games/Other/Source/Foo.cpp", "MyGame/Content/Foo.uasset" }));

			// "/*" is the root's own files only
			Assert.True(finder.IsCodeChange(new[] { "Default.uprojectdirs", "Samples/Foo.cs" }));
			Assert.False(finder.IsCodeChange(new[] { "Samples/Foo.cs", "Samples/Foo.uasset" }));

			// Code filter rules apply to depot paths, as in Perforce mode
			LoreCodeChangeFinder filtered = CreateCodeChangeFinder((sig, ct) => Task.FromResult<IReadOnlyList<string>>(Array.Empty<string>()), "-.../Engine/Extras/...");
			Assert.False(filtered.IsCodeChange(new[] { "Engine/Extras/Tool/Tool.cs" }));
			Assert.True(filtered.IsCodeChange(new[] { "Engine/Source/Tool.cs" }));
		}

		[Fact]
		public async Task LastCodeChangeWalksBackAndCachesAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 16, InitialDepth = 60 };
			await index.RefreshAsync(CancellationToken.None);

			// Every third revision changes code
			int reads = 0;
			Task<IReadOnlyList<string>> ReadDelta(string signature, CancellationToken cancellationToken)
			{
				reads++;
				int number = Int32.Parse(signature.Substring(3), System.Globalization.CultureInfo.InvariantCulture);
				IReadOnlyList<string> files = (number % 3 == 0) ? new[] { "Engine/Source/Foo.cpp" } : new[] { "MyGame/Content/Foo.uasset" };
				return Task.FromResult(files);
			}

			EpicGames.Core.DirectoryReference cacheDir = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-code-{Guid.NewGuid():N}"));
			LoreCodeChangeFinder finder = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), cacheDir, "test", NullLogger.Instance);

			// Revision 100 (CL 2000) is content only; revision 99 (CL 1990) changes code
			Assert.Equal(1990, await finder.FindAsync(index, 2000, null, CancellationToken.None));
			Assert.Equal(2, reads);

			// A changelist between mirrored revisions starts from the revision below it
			Assert.Equal(1990, await finder.FindAsync(index, 1995, null, CancellationToken.None));
			Assert.Equal(2, reads);

			// Classifications persist across finders (the cache file is per configuration)
			LoreCodeChangeFinder second = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), cacheDir, "test", NullLogger.Instance);
			Assert.Equal(1990, await second.FindAsync(index, 2000, null, CancellationToken.None));
			Assert.Equal(2, reads);
			Assert.Equal(0, second.DeltasRead);

			// A known code change bounds the search: it's not read again, and nothing below it is
			Assert.Equal(1960, await finder.FindAsync(index, 1980, 1960, CancellationToken.None));
			Assert.Equal(3, reads);
		}

		[Fact]
		public async Task LastCodeChangeBelowTheOldestIndexedRevisionIsNotNewerThanTheTargetAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 16, InitialDepth = 10 };
			await index.RefreshAsync(CancellationToken.None);

			// Every third revision changes code: revision 99 (CL 1990), 96 (CL 1960)... The index only reaches CL 1910, so a target below
			// it is searched for in the older revisions read next; the first of them (CL 1900, a code change) is newer than the target
			Task<IReadOnlyList<string>> ReadDelta(string signature, CancellationToken cancellationToken)
			{
				int number = Int32.Parse(signature.Substring(3), System.Globalization.CultureInfo.InvariantCulture);
				IReadOnlyList<string> files = (number % 3 == 0) ? new[] { "Engine/Source/Foo.cpp" } : new[] { "MyGame/Content/Foo.uasset" };
				return Task.FromResult(files);
			}
			LoreCodeChangeFinder finder = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), null, "test", NullLogger.Instance);

			// CL 1850 is revision 85 (content only); revision 84 has no changelist, so revision 81 (CL 1810) is the last code change at or before it
			Assert.Equal(1810, await finder.FindAsync(index, 1850, null, CancellationToken.None));
		}

		[Fact]
		public async Task LastCodeChangeFromTheCacheAloneAnswersOnlyWhenEveryRevisionIsClassifiedAsync()
		{
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 16, InitialDepth = 60 };
			await index.RefreshAsync(CancellationToken.None);

			// Every third revision changes code: revision 99 (CL 1990), 96 (CL 1960)...
			int reads = 0;
			Task<IReadOnlyList<string>> ReadDelta(string signature, CancellationToken cancellationToken)
			{
				reads++;
				int number = Int32.Parse(signature.Substring(3), System.Globalization.CultureInfo.InvariantCulture);
				IReadOnlyList<string> files = (number % 3 == 0) ? new[] { "Engine/Source/Foo.cpp" } : new[] { "MyGame/Content/Foo.uasset" };
				return Task.FromResult(files);
			}
			LoreCodeChangeFinder finder = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), null, "test", NullLogger.Instance);

			// Cold: nothing classified, so no answer and nothing read
			Assert.Null(await finder.FindAsync(index, 2000, null, CancellationToken.None, cachedOnly: true));
			Assert.Equal(0, reads);

			// Warm after a full search: the same answer, nothing read
			Assert.Equal(1990, await finder.FindAsync(index, 2000, null, CancellationToken.None));
			int readsAfterFullSearch = reads;
			Assert.Equal(1990, await finder.FindAsync(index, 2000, null, CancellationToken.None, cachedOnly: true));
			Assert.Equal(readsAfterFullSearch, reads);

			// Partly warm: revisions 100 and 99 are classified, the ones below aren't (CL 1980 is revision 98)
			Assert.Null(await finder.FindAsync(index, 1980, null, CancellationToken.None, cachedOnly: true));
			Assert.Equal(readsAfterFullSearch, reads);

			// Once a full search classified 98 and 97, a known code change bounds a search from the cache alone
			Assert.Equal(1960, await finder.FindAsync(index, 1980, 1960, CancellationToken.None));
			int readsAfterBoundedSearch = reads;
			Assert.Equal(1960, await finder.FindAsync(index, 1980, 1960, CancellationToken.None, cachedOnly: true));
			Assert.Equal(readsAfterBoundedSearch, reads);
		}

		[Fact]
		public async Task LastCodeChangeExtendsTheIndexIntoOlderHistoryAsync()
		{
			// A new store's index starts at the takeover's changelist: here revisions 81-100 (CL 1810-2000)
			FakeHistory history = CreateHistory(100);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 8, InitialDepth = 20 };
			await index.RefreshAsync(CancellationToken.None);
			Assert.Equal(1810, index.Oldest!.Value.Change);

			// Only revision 50 (CL 1500) changes code, well below the index
			static Task<IReadOnlyList<string>> ReadDelta(string signature, CancellationToken cancellationToken)
			{
				IReadOnlyList<string> files = (signature == "sig50") ? new[] { "Engine/Source/Foo.cpp" } : new[] { "MyGame/Content/Foo.uasset" };
				return Task.FromResult(files);
			}
			LoreCodeChangeFinder finder = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), null, "test", NullLogger.Instance);

			// A backward sync to the oldest indexed changelist (no known code change bounds it) pages older history in until it finds it
			Assert.Equal(1500, await finder.FindAsync(index, 1810, null, CancellationToken.None));
			Assert.True(index.TryGetExact(1500, out _));
			Assert.True(index.Oldest!.Value.Change > 1000, "the index was extended further than the search needed");
		}

		[Fact]
		public async Task LastCodeChangeStopsAtTheStartOfHistoryAsync()
		{
			FakeHistory history = CreateHistory(30);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 4, InitialDepth = 6 };
			await index.RefreshAsync(CancellationToken.None);

			// No revision changes code: the search covers all of history, then leaves it to Perforce (whose history may go further back)
			LoreCodeChangeFinder finder = new LoreCodeChangeFinder((sig, ct) => Task.FromResult<IReadOnlyList<string>>(new[] { "MyGame/Content/Foo.uasset" }), new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), null, "test", NullLogger.Instance);
			Assert.Null(await finder.FindAsync(index, 1300, null, CancellationToken.None));
			Assert.False(index.HasOlderHistory);
			Assert.Equal(1010, index.Oldest!.Value.Change);
			Assert.Equal(26, finder.DeltasRead); // revisions 1-30 less the four without a changelist (7, 14, 21, 28)
		}

		[Fact]
		public async Task SharedIndexSavesDontFailEachOtherAsync()
		{
			string dir = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-index-{Guid.NewGuid():N}");
			EpicGames.Core.FileReference file = new EpicGames.Core.FileReference(System.IO.Path.Combine(dir, "index.json"));
			try
			{
				FakeHistory history = CreateHistory(30);
				LoreRevisionIndex first = new LoreRevisionIndex(history.ReadAsync, file, NullLogger.Instance) { PageSize = 4, InitialDepth = 6 };
				await first.RefreshAsync(CancellationToken.None);
				Assert.True(System.IO.File.Exists(file.FullName));

				// Another tab or the command line has the file open (here exclusively): saving is skipped, not an error, and leaves no temp files
				LoreRevisionIndex second = new LoreRevisionIndex(history.ReadAsync, file, NullLogger.Instance) { PageSize = 4, InitialDepth = 6 };
				using (System.IO.FileStream held = new System.IO.FileStream(file.FullName, System.IO.FileMode.Open, System.IO.FileAccess.Read, System.IO.FileShare.None))
				{
					await second.RefreshAsync(CancellationToken.None);
					await second.ExtendAsync(0, 8, CancellationToken.None);
				}
				Assert.Equal(new[] { "index.json" }, System.IO.Directory.GetFiles(dir).Select(System.IO.Path.GetFileName));

				// Saves at the same time from two indexes both succeed or skip, and the file stays readable
				await Task.WhenAll(Enumerable.Range(0, 8).Select(idx => ((idx % 2 == 0) ? first : second).ExtendAsync(0, 4, CancellationToken.None)));
				LoreRevisionIndex reloaded = new LoreRevisionIndex(history.ReadAsync, file, NullLogger.Instance);
				await reloaded.RefreshAsync(CancellationToken.None);
				Assert.NotNull(reloaded.Newest);
			}
			finally
			{
				if (System.IO.Directory.Exists(dir))
				{
					System.IO.Directory.Delete(dir, true);
				}
			}
		}

		[Fact]
		public async Task LastCodeChangeSearchIsCappedAsync()
		{
			FakeHistory history = CreateHistory(30);
			LoreRevisionIndex index = new LoreRevisionIndex(history.ReadAsync, null, NullLogger.Instance) { PageSize = 4, InitialDepth = 6 };
			await index.RefreshAsync(CancellationToken.None);

			// Only revision 2 changes code: a search capped at 10 deltas gives up before it gets there, and leaves it to Perforce
			static Task<IReadOnlyList<string>> ReadDelta(string signature, CancellationToken cancellationToken)
			{
				IReadOnlyList<string> files = (signature == "sig2") ? new[] { "Engine/Source/Foo.cpp" } : new[] { "MyGame/Content/Foo.uasset" };
				return Task.FromResult(files);
			}
			string cacheDir = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-codecap-{Guid.NewGuid():N}");
			try
			{
				LoreCodeChangeFinder finder = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), new EpicGames.Core.DirectoryReference(cacheDir), "test", NullLogger.Instance) { MaxDeltasRead = 10 };
				Assert.Null(await finder.FindAsync(index, 1300, null, CancellationToken.None));
				Assert.Equal(10, finder.DeltasRead);

				// Revisions it classified are cached, so the next search carries on below them, and gets there
				LoreCodeChangeFinder next = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), new EpicGames.Core.DirectoryReference(cacheDir), "test", NullLogger.Instance) { MaxDeltasRead = 20 };
				Assert.Equal(1020, await next.FindAsync(index, 1300, null, CancellationToken.None));
				Assert.True(next.DeltasRead < 20);

				// A search with no time left gives up at the first revision it would have to read
				LoreCodeChangeFinder hurried = new LoreCodeChangeFinder(ReadDelta, new[] { "/Engine/...", "/MyGame/..." }, "//Depot/Main", Array.Empty<string>(), null, "test", NullLogger.Instance) { MaxSearchTime = TimeSpan.Zero };
				Assert.Null(await hurried.FindAsync(index, 1300, null, CancellationToken.None));
			}
			finally
			{
				if (System.IO.Directory.Exists(cacheDir))
				{
					System.IO.Directory.Delete(cacheDir, true);
				}
			}
		}

		static byte[] Ascii(string text) => System.Text.Encoding.ASCII.GetBytes(text);

		static byte[] Utf16(string text) => new byte[] { 0xFF, 0xFE }.Concat(System.Text.Encoding.Unicode.GetBytes(text)).ToArray();

		[Fact]
		public void CrlfTextConvertsToLfAndBack()
		{
			Assert.Equal(Ascii("a\nb\n"), LoreLineEndings.TryConvertCrlfToLf(Ascii("a\r\nb\r\n")));
			Assert.Equal(Ascii("a\r\nb\r\n"), LoreLineEndings.TryConvertLfToCrlf(Ascii("a\nb\n")));

			// A file stored with CRLF in the depot is written \r\r\n by a CRLF client; converting gives back the stored bytes, as the mirror has them
			Assert.Equal(Ascii("a\r\nb\r\n"), LoreLineEndings.TryConvertCrlfToLf(Ascii("a\r\r\nb\r\r\n")));

			// UTF-16 (Perforce's utf16 type, with a byte order mark) converts code units, not bytes
			Assert.Equal(Utf16("a\nb\n"), LoreLineEndings.TryConvertCrlfToLf(Utf16("a\r\nb\r\n")));
			Assert.Equal(Utf16("a\r\nb\r\n"), LoreLineEndings.TryConvertLfToCrlf(Utf16("a\nb\n")));
		}

		[Fact]
		public void LineEndingConversionLeavesOtherFilesAlone()
		{
			// Nothing to convert
			Assert.Null(LoreLineEndings.TryConvertCrlfToLf(Ascii("a\nb\n")));
			Assert.Null(LoreLineEndings.TryConvertLfToCrlf(Ascii("a\r\nb\r\n")));
			Assert.Null(LoreLineEndings.TryConvertCrlfToLf(Ascii("no line breaks")));
			Assert.Null(LoreLineEndings.TryConvertCrlfToLf(Utf16("a\nb\n")));

			// Mixed line endings: not what a Perforce client writes, so left for Lore to decide
			Assert.Null(LoreLineEndings.TryConvertCrlfToLf(Ascii("a\r\nb\nc\r\n")));
			Assert.Null(LoreLineEndings.TryConvertLfToCrlf(Ascii("a\nb\r\nc\n")));
			Assert.Null(LoreLineEndings.TryConvertCrlfToLf(Utf16("a\r\nb\n")));

			// Binary content (NUL bytes) without a UTF-16 byte order mark
			Assert.Null(LoreLineEndings.TryConvertCrlfToLf(new byte[] { 1, 0, 13, 10, 2 }));
			Assert.Null(LoreLineEndings.TryConvertLfToCrlf(new byte[] { 1, 0, 10, 2 }));

			Assert.True(LoreLineEndings.IsBatchFile(@"D:\ws\Engine\Build\BatchFiles\Build.bat"));
			Assert.True(LoreLineEndings.IsBatchFile("Engine/Build/BatchFiles/RunUAT.CMD"));
			Assert.False(LoreLineEndings.IsBatchFile("Engine/Source/Runtime/Core/Public/Core.h"));
		}

		[Fact]
		public void ConvertingAFileKeepsItsTimestampAndReadOnlyAttribute()
		{
			string dir = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-lineend-{Guid.NewGuid():N}");
			System.IO.Directory.CreateDirectory(dir);
			try
			{
				string file = System.IO.Path.Combine(dir, "Test.h");
				System.IO.File.WriteAllBytes(file, Ascii("// a\r\n// b\r\n"));
				DateTime written = new DateTime(2026, 8, 24, 21, 28, 37, DateTimeKind.Utc);
				System.IO.File.SetLastWriteTimeUtc(file, written);
				System.IO.File.SetAttributes(file, System.IO.FileAttributes.ReadOnly);

				Assert.True(LoreLineEndings.ConvertFile(new EpicGames.Core.FileReference(file), LoreLineEndings.TryConvertCrlfToLf));
				Assert.Equal(Ascii("// a\n// b\n"), System.IO.File.ReadAllBytes(file));
				Assert.Equal(written, System.IO.File.GetLastWriteTimeUtc(file));
				Assert.True(System.IO.File.GetAttributes(file).HasFlag(System.IO.FileAttributes.ReadOnly));
				Assert.Single(System.IO.Directory.GetFiles(dir));

				// Already LF: untouched
				Assert.False(LoreLineEndings.ConvertFile(new EpicGames.Core.FileReference(file), LoreLineEndings.TryConvertCrlfToLf));
				System.IO.File.SetAttributes(file, System.IO.FileAttributes.Normal);
			}
			finally
			{
				System.IO.Directory.Delete(dir, true);
			}
		}

		[Fact]
		public void BatchFilesConvertedToCrlfAreRecordedUntilTheyChange()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-batch-{Guid.NewGuid():N}"));
			System.IO.Directory.CreateDirectory(System.IO.Path.Combine(root.FullName, "Build"));
			try
			{
				string Full(string path) => System.IO.Path.Combine(root.FullName, path);
				System.IO.File.WriteAllBytes(Full("Build/Lf.bat"), Ascii("@echo off\n:label\n"));
				System.IO.File.WriteAllBytes(Full("Build/Crlf.cmd"), Ascii("@echo off\r\n"));
				System.IO.File.WriteAllBytes(Full("Build/Lf.sh"), Ascii("echo\n"));
				DateTime written = new DateTime(2026, 10, 27, 10, 0, 0, DateTimeKind.Utc);
				System.IO.File.SetLastWriteTimeUtc(Full("Build/Lf.bat"), written);
				System.IO.File.SetAttributes(Full("Build/Lf.bat"), System.IO.FileAttributes.ReadOnly);
				string[] paths = { "Build/Lf.bat", "Build/Crlf.cmd", "Build/Lf.sh", "Build/Missing.bat" };

				// Only LF batch files are converted (timestamp and attribute kept) and recorded
				Assert.Equal(1, LoreLineEndings.ConvertBatchFilesToCrlf(root, paths, NullLogger.Instance, CancellationToken.None));
				Assert.Equal(Ascii("@echo off\r\n:label\r\n"), System.IO.File.ReadAllBytes(Full("Build/Lf.bat")));
				Assert.Equal(written, System.IO.File.GetLastWriteTimeUtc(Full("Build/Lf.bat")));
				Assert.True(System.IO.File.GetAttributes(Full("Build/Lf.bat")).HasFlag(System.IO.FileAttributes.ReadOnly));
				Assert.Equal(Ascii("echo\n"), System.IO.File.ReadAllBytes(Full("Build/Lf.sh")));
				Assert.Equal(new[] { "Build/Lf.bat" }, LoreLineEndings.GetUnchangedCrlfBatchFiles(root, paths));
				Assert.Single(LoreLineEndings.GetUnchangedCrlfBatchFiles(root, new[] { "BUILD/LF.BAT" }));

				// Rewritten (eg. a revert on share writes LF): no longer recorded as unchanged
				System.IO.File.SetAttributes(Full("Build/Lf.bat"), System.IO.FileAttributes.Normal);
				System.IO.File.WriteAllBytes(Full("Build/Lf.bat"), Ascii("@echo off\n:label\n"));
				Assert.Empty(LoreLineEndings.GetUnchangedCrlfBatchFiles(root, paths));

				// Converted again: recorded again; forgotten for a new instance
				Assert.Equal(1, LoreLineEndings.ConvertBatchFilesToCrlf(root, paths, NullLogger.Instance, CancellationToken.None));
				Assert.Single(LoreLineEndings.GetUnchangedCrlfBatchFiles(root, paths));
				LoreLineEndings.ForgetCrlfBatchFiles(root);
				Assert.Empty(LoreLineEndings.GetUnchangedCrlfBatchFiles(root, paths));
			}
			finally
			{
				System.IO.Directory.Delete(root.FullName, true);
			}
		}

		[Theory]
		[InlineData(746928, 780316, 792850, true)] // Perforce's files are at a revision between the workspace's and the target
		[InlineData(746928, 746928, 792850, false)] // the files are at the workspace's own revision: nothing to go through
		[InlineData(746928, 792850, 792850, false)] // at the target: the sync itself goes there
		[InlineData(746928, 800000, 792850, false)] // past the target (a backward sync): no
		[InlineData(780000, 770000, 792850, false)] // before the workspace's revision: no
		[InlineData(792850, 780316, 746928, false)] // a backward sync from a newer revision: no
		public void SyncGoesThroughPerforcesChangelistOnlyWhenBetween(long instance, long candidate, long target, bool expected)
		{
			Assert.Equal(expected, LoreSync.ShouldHop(instance, candidate, target));
		}

		[Fact]
		public void BatchFilesToResetWithASyncIncludeThePlannedConvertedOnes()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-batch-{Guid.NewGuid():N}"));
			System.IO.Directory.CreateDirectory(System.IO.Path.Combine(root.FullName, "Build"));
			try
			{
				string Full(string path) => System.IO.Path.Combine(root.FullName, path);
				List<string> converted = new List<string>();
				for (int idx = 0; idx < 30; idx++)
				{
					converted.Add($"Build/File{idx}.bat");
					System.IO.File.WriteAllBytes(Full(converted[idx]), Ascii("@echo off\n"));
				}
				System.IO.File.WriteAllBytes(Full("Build/Edited.bat"), Ascii("@echo off\n"));
				System.IO.File.WriteAllBytes(Full("Build/Open.bat"), Ascii("@echo off\n"));
				System.IO.File.WriteAllBytes(Full("Build/Unplanned.bat"), Ascii("@echo off\n"));
				string[] all = converted.Concat(new[] { "Build/Edited.bat", "Build/Open.bat", "Build/Unplanned.bat" }).ToArray();
				Assert.Equal(33, LoreLineEndings.ConvertBatchFilesToCrlf(root, all, NullLogger.Instance, CancellationToken.None));
				System.IO.File.WriteAllBytes(Full("Build/Edited.bat"), Ascii("@echo on\r\n"));

				// Lore named three of them; the sync changes the 30, the edited one and the open one
				string[] named = { "Build/File0.bat", "Build/File1.bat", "Build/Edited.bat" };
				List<string> planned = converted.Concat(new[] { "Build/Edited.bat", "Build/Open.bat" }).ToList();
				HashSet<string> keep = new HashSet<string>(new[] { "Build/Open.bat" }, StringComparer.OrdinalIgnoreCase);
				HashSet<string> reset = LoreLineEndings.GetBatchFilesToReset(root, named, planned, keep);
				Assert.Equal(converted.OrderBy(x => x), reset.OrderBy(x => x));
			}
			finally
			{
				System.IO.Directory.Delete(root.FullName, true);
			}
		}

		[Fact]
		public void RewrittenLfBatchFilesAreOnlyReadOnlyRecordedOnes()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-batch-{Guid.NewGuid():N}"));
			System.IO.Directory.CreateDirectory(System.IO.Path.Combine(root.FullName, "Build"));
			try
			{
				string Full(string path) => System.IO.Path.Combine(root.FullName, path);
				void Write(string path, string text, bool readOnly)
				{
					if (System.IO.File.Exists(Full(path)))
					{
						System.IO.File.SetAttributes(Full(path), System.IO.FileAttributes.Normal);
					}
					System.IO.File.WriteAllBytes(Full(path), Ascii(text));
					System.IO.File.SetAttributes(Full(path), readOnly ? System.IO.FileAttributes.ReadOnly : System.IO.FileAttributes.Normal);
				}
				string[] paths = { "Build/Reverted.bat", "Build/Edited.bat", "Build/Crlf.cmd", "Build/Unchanged.bat" };
				foreach (string path in paths)
				{
					Write(path, "@echo off\n", true);
				}
				Assert.Equal(4, LoreLineEndings.ConvertBatchFilesToCrlf(root, paths, NullLogger.Instance, CancellationToken.None));
				Write("Build/Unrecorded.bat", "@echo off\n", true);
				Assert.Equal(paths.OrderBy(x => x), LoreLineEndings.GetRecordedCrlfBatchFiles(root).OrderBy(x => x));
				Assert.Empty(LoreLineEndings.GetRewrittenLfBatchFiles(root));

				// Reverted (read-only, LF): found; checked out (writable), rewritten with CRLF, or unrecorded: not
				Write("Build/Reverted.bat", "@echo off\n", true);
				Write("Build/Edited.bat", "@echo off\n", false);
				Write("Build/Crlf.cmd", "@echo on\r\n", true);
				Assert.Equal(new[] { "Build/Reverted.bat" }, LoreLineEndings.GetRewrittenLfBatchFiles(root));
			}
			finally
			{
				foreach (string file in System.IO.Directory.EnumerateFiles(root.FullName, "*", System.IO.SearchOption.AllDirectories))
				{
					System.IO.File.SetAttributes(file, System.IO.FileAttributes.Normal);
				}
				System.IO.Directory.Delete(root.FullName, true);
			}
		}

		[Fact]
		public void PendingHaveRevisionsKeepProvisionalEntries()
		{
			EpicGames.Core.DirectoryReference dataFolder = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-pending-{Guid.NewGuid():N}"));
			try
			{
				// Recorded before the files change, at the changelist they go back to
				LoreHavePending.RecordProvisional(dataFolder, new[] { "Engine/Source/Runtime/Core/Public/Core.h", "MyGame/Config/DefaultEngine.ini" }, 1000);
				LoreHavePending pending = LoreHavePending.Load(dataFolder);
				Assert.Equal(1000, pending.Changes["engine/source/runtime/core/public/core.h"]);
				Assert.Contains("MYGAME/CONFIG/DEFAULTENGINE.INI", pending.Provisional);

				// A failed put-back forgets the provisional entries of the files it didn't put back, and only provisional entries
				string pendingFile = System.IO.Path.Combine(dataFolder.FullName, "lore-have-pending.json");
				System.IO.File.WriteAllText(pendingFile, "{\"Changes\":{\"A.h\":5,\"B.h\":5,\"C.h\":6},\"Provisional\":[\"A.h\",\"B.h\"]}");
				LoreHavePending.RemoveProvisional(dataFolder, new[] { "a.h", "C.h" });
				pending = LoreHavePending.Load(dataFolder);
				Assert.Equal(new[] { "B.h", "C.h" }, pending.Changes.Keys.OrderBy(x => x));
				Assert.Equal(new[] { "B.h" }, pending.Provisional);
				LoreHavePending.RemoveProvisional(dataFolder, new[] { "B.h" });
				Assert.Equal(new[] { "C.h" }, LoreHavePending.Load(dataFolder).Changes.Keys);

				// A record from an earlier build has no provisional entries; provisional entries without a change are dropped
				string file = System.IO.Path.Combine(dataFolder.FullName, "lore-have-pending.json");
				System.IO.File.WriteAllText(file, "{\"Changes\":{\"A.h\":5}}");
				Assert.Empty(LoreHavePending.Load(dataFolder).Provisional);
				System.IO.File.WriteAllText(file, "{\"Changes\":{\"A.h\":5},\"Provisional\":[\"A.h\",\"B.h\"]}");
				Assert.Equal(new[] { "A.h" }, LoreHavePending.Load(dataFolder).Provisional);

				// Saving an empty record removes the file
				new LoreHavePending().Save(dataFolder);
				Assert.False(System.IO.File.Exists(file));
			}
			finally
			{
				if (System.IO.Directory.Exists(dataFolder.FullName))
				{
					System.IO.Directory.Delete(dataFolder.FullName, true);
				}
			}
		}

		[Theory]
		[InlineData(EpicGames.Perforce.PerforceSeverityCode.Warning, "File(s) not opened on this client.", false)]
		[InlineData(EpicGames.Perforce.PerforceSeverityCode.Warning, "D:\\ws\\Foo.txt - file(s) not on client.", false)]
		[InlineData(EpicGames.Perforce.PerforceSeverityCode.Failed, "Your session has expired, please login again.", true)]
		[InlineData(EpicGames.Perforce.PerforceSeverityCode.Failed, "Too many rows scanned (over 10000000); see 'p4 help maxscanrows'.", true)]
		[InlineData(EpicGames.Perforce.PerforceSeverityCode.Fatal, "Connect to server failed; check $P4PORT.", true)]
		public void TakeoverStopsWhenPerforceCantAnswer(EpicGames.Perforce.PerforceSeverityCode severity, string message, bool stops)
		{
			// Warnings are answers ("nothing open", "not tracked"); anything worse leaves the answer incomplete, so the takeover refuses rather than guess
			EpicGames.Perforce.PerforceError error = (EpicGames.Perforce.PerforceError)Activator.CreateInstance(typeof(EpicGames.Perforce.PerforceError), nonPublic: true)!;
			error.Severity = severity;
			error.Data = message;
			EpicGames.Perforce.PerforceResponse<EpicGames.Perforce.OpenedRecord> response = new EpicGames.Perforce.PerforceResponse<EpicGames.Perforce.OpenedRecord>(error);
			if (stops)
			{
				LoreTakeoverException ex = Assert.Throws<LoreTakeoverException>(() => LoreTakeover.ThrowIfFailed(response, "which files are open", "Nothing was changed"));
				Assert.Contains(message, ex.Message, StringComparison.Ordinal);
			}
			else
			{
				LoreTakeover.ThrowIfFailed(response, "which files are open", "Nothing was changed");
			}
		}

		[Fact]
		public void QuickChecksKeepRunningThroughASlowOne()
		{
			DateTime now = new DateTime(2026, 10, 18, 2, 0, 0, DateTimeKind.Utc);
			LoreCheckState State(double seconds, int files) => new LoreCheckState { LastCheckUtc = now.AddMinutes(-5), LastSeconds = seconds, Files = files };

			// Never checked, or quick: every sync
			Assert.True(LoreCheck.IsDue(null, now));
			Assert.True(LoreCheck.IsDue(State(2.3, 0), now));

			// A small workspace (16,000 files) keeps them through one slow check (a busy disk, files to repair), not through a slow machine
			Assert.True(LoreCheck.IsDue(State(6.0, 16000), now));
			Assert.True(LoreCheck.IsDue(State(14.0, 16000), now));
			Assert.False(LoreCheck.IsDue(State(16.0, 16000), now));

			// A large workspace (4.9M files), or one whose size isn't known (taken over by an earlier build): only quick checks, or the timer
			Assert.False(LoreCheck.IsDue(State(6.0, 4900000), now));
			Assert.False(LoreCheck.IsDue(State(6.0, 0), now));
			Assert.True(LoreCheck.IsDue(State(60.0, 4900000), now.AddHours(2), intervalHours: 1));
		}

		[Fact]
		public void MakeWritableCoversTheSyncPathsAndPutsTheAttributesBack()
		{
			string root = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-writable-{Guid.NewGuid():N}");
			List<string> readOnly = new List<string>();
			List<string> writable = new List<string>();
			void Make(string relativePath, bool isReadOnly)
			{
				string file = System.IO.Path.Combine(root, relativePath.Replace('/', System.IO.Path.DirectorySeparatorChar));
				System.IO.Directory.CreateDirectory(System.IO.Path.GetDirectoryName(file)!);
				System.IO.File.WriteAllText(file, "x");
				if (isReadOnly)
				{
					System.IO.File.SetAttributes(file, System.IO.FileAttributes.ReadOnly);
					readOnly.Add(file);
				}
				else
				{
					writable.Add(file);
				}
			}
			try
			{
				// Uneven folders, as in a workspace (one deep folder with most files), a top-level file, and files outside the sync paths
				for (int idx = 0; idx < 300; idx++)
				{
					Make($"Game/Content/Deep/A{idx % 7}/B{idx % 3}/File{idx}.uasset", idx % 10 != 0);
				}
				Make("Engine/Build/Build.version", true);
				Make("Engine/Source/Core.h", true);
				Make("Root.txt", true);
				Make("Top/Match.txt", true);
				string notMatched = System.IO.Path.Combine(root, "Top", "Other.ini");
				string outside = System.IO.Path.Combine(root, "Outside", "File.txt");
				foreach (string file in new[] { notMatched, outside })
				{
					System.IO.Directory.CreateDirectory(System.IO.Path.GetDirectoryName(file)!);
					System.IO.File.WriteAllText(file, "x");
					System.IO.File.SetAttributes(file, System.IO.FileAttributes.ReadOnly);
				}

				(List<string> madeWritable, List<string> alreadyWritable) = LoreSync.MakeWritable(new EpicGames.Core.DirectoryReference(root), new[] { "/Engine/", "/Game/" }, NullLogger.Instance, new[] { "/Top/*.txt" });
				Assert.Equal(readOnly.OrderBy(x => x, StringComparer.OrdinalIgnoreCase), madeWritable.OrderBy(x => x, StringComparer.OrdinalIgnoreCase));
				Assert.Equal(writable.OrderBy(x => x, StringComparer.OrdinalIgnoreCase), alreadyWritable.OrderBy(x => x, StringComparer.OrdinalIgnoreCase));
				Assert.All(madeWritable, x => Assert.False(System.IO.File.GetAttributes(x).HasFlag(System.IO.FileAttributes.ReadOnly)));
				Assert.True(System.IO.File.GetAttributes(notMatched).HasFlag(System.IO.FileAttributes.ReadOnly) && System.IO.File.GetAttributes(outside).HasFlag(System.IO.FileAttributes.ReadOnly));

				LoreSync.RestoreReadOnly(madeWritable);
				Assert.All(madeWritable, x => Assert.True(System.IO.File.GetAttributes(x).HasFlag(System.IO.FileAttributes.ReadOnly)));
			}
			finally
			{
				foreach (string file in System.IO.Directory.EnumerateFiles(root, "*", System.IO.SearchOption.AllDirectories))
				{
					System.IO.File.SetAttributes(file, System.IO.FileAttributes.Normal);
				}
				System.IO.Directory.Delete(root, true);
			}
		}

		[Fact]
		public void ListByReadOnlyLeavesTheAttributesAndFindWritableFindsTheReplacedFiles()
		{
			string root = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-list-{Guid.NewGuid():N}");
			List<string> readOnly = new List<string>();
			List<string> writable = new List<string>();
			for (int idx = 0; idx < 200; idx++)
			{
				string file = System.IO.Path.Combine(root, "Game", $"A{idx % 5}", $"File{idx}.txt");
				System.IO.Directory.CreateDirectory(System.IO.Path.GetDirectoryName(file)!);
				System.IO.File.WriteAllText(file, "x");
				if (idx % 10 != 0)
				{
					System.IO.File.SetAttributes(file, System.IO.FileAttributes.ReadOnly);
					readOnly.Add(file);
				}
				else
				{
					writable.Add(file);
				}
			}
			try
			{
				(List<string> listedReadOnly, List<string> listedWritable) = LoreSync.ListByReadOnly(new EpicGames.Core.DirectoryReference(root), new[] { "/Game/" }, NullLogger.Instance);
				Assert.Equal(readOnly.OrderBy(x => x, StringComparer.OrdinalIgnoreCase), listedReadOnly.OrderBy(x => x, StringComparer.OrdinalIgnoreCase));
				Assert.Equal(writable.OrderBy(x => x, StringComparer.OrdinalIgnoreCase), listedWritable.OrderBy(x => x, StringComparer.OrdinalIgnoreCase));
				Assert.All(readOnly, x => Assert.True(System.IO.File.GetAttributes(x).HasFlag(System.IO.FileAttributes.ReadOnly)));

				// As Lore leaves a file it replaced (writable), and one deleted since
				System.IO.File.SetAttributes(readOnly[3], System.IO.FileAttributes.Normal);
				System.IO.File.SetAttributes(readOnly[7], System.IO.FileAttributes.Normal);
				System.IO.File.Delete(readOnly[7]);
				Assert.Equal(new[] { readOnly[3] }, LoreSync.FindWritable(listedReadOnly));
			}
			finally
			{
				foreach (string file in System.IO.Directory.EnumerateFiles(root, "*", System.IO.SearchOption.AllDirectories))
				{
					System.IO.File.SetAttributes(file, System.IO.FileAttributes.Normal);
				}
				System.IO.Directory.Delete(root, true);
			}
		}

		[Theory]
		[InlineData("//ws/Engine/Source/Core.h", "Engine/Source/Core.h")]
		[InlineData("//ws/Engine/Content/Slate/Icon%402x.png", "Engine/Content/Slate/Icon@2x.png")]
		[InlineData("//ws/Docs/C%23 notes %2A draft.txt", "Docs/C# notes * draft.txt")]
		[InlineData("//ws/Docs/100%25 done%2540.txt", "Docs/100% done%40.txt")]
		public void PerforceClientPathsMapToLorePaths(string clientFile, string relativePath)
		{
			// Perforce escapes '@', '#', '*' and '%' in client paths; Lore names files as they are on disk
			Assert.Equal(relativePath, LorePerforceSync.GetRelativePath(clientFile));
		}

		[Theory]
		[InlineData("//Depot/Main", "main", "Depot")]
		[InlineData("//Depot/Release-1.0", "Release-1.0", "Depot")]
		[InlineData("//Depot/Dev-Feature/", "Dev-Feature", "Depot")]
		public void StreamsMapToMirrorBranches(string stream, string branch, string depot)
		{
			Assert.Equal(branch, LoreWorkspace.GetMirrorBranch(stream));
			Assert.Equal(depot, LoreWorkspace.GetDepotName(stream));
		}

		[Fact]
		public void ConfigFilesAreFoundInPerforceOrder()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-config-{Guid.NewGuid():N}"));
			string[] files =
			{
				"Engine/Programs/UnrealGameSync/UnrealGameSync.ini",
				"Engine/Programs/UnrealGameSync/ExtensionA/UnrealGameSync.ini",
				"Engine/Platforms/PlatformE/Programs/UnrealGameSync/UnrealGameSync.ini",
				"Engine/Platforms/PlatformA/Programs/UnrealGameSync/UnrealGameSync.ini",
				"Engine/Restricted/ExtensionB/Programs/UnrealGameSync/UnrealGameSync.ini",
				"MyGame/Build/UnrealGameSync.ini",
				"MyGame/Platforms/PlatformB/Build/UnrealGameSync.ini",
				"MyGame/Content/UnrealGameSync.ini", // not a config location
			};
			foreach (string file in files)
			{
				EpicGames.Core.FileReference path = EpicGames.Core.FileReference.Combine(root, file);
				EpicGames.Core.DirectoryReference.CreateDirectory(path.Directory);
				EpicGames.Core.FileReference.WriteAllText(path, "[Options]");
			}

			List<string> found = LoreConfigFiles.FindFiles(root, "/MyGame/MyGame.uproject");
			Assert.Equal(new[]
			{
				"Engine/Programs/UnrealGameSync/UnrealGameSync.ini",
				"Engine/Programs/UnrealGameSync/ExtensionA/UnrealGameSync.ini",
				"Engine/Platforms/PlatformA/Programs/UnrealGameSync/UnrealGameSync.ini",
				"Engine/Platforms/PlatformE/Programs/UnrealGameSync/UnrealGameSync.ini",
				"Engine/Restricted/ExtensionB/Programs/UnrealGameSync/UnrealGameSync.ini",
				"MyGame/Build/UnrealGameSync.ini",
				"MyGame/Platforms/PlatformB/Build/UnrealGameSync.ini",
			}, found);

			// The config instance's view holds just those locations
			LoreViewMatcher view = new LoreViewMatcher(LoreConfigFiles.GetView("/MyGame/MyGame.uproject"));
			Assert.True(view.Matches("Engine/Platforms/PlatformA/Programs/UnrealGameSync/UnrealGameSync.ini"));
			Assert.True(view.Matches("MyGame/Build/UnrealGameSync.ini"));
			Assert.False(view.Matches("MyGame/Content/UnrealGameSync.ini"));
			Assert.False(view.Matches("Engine/Source/Runtime/Core/Core.Build.cs"));
		}

		[Theory]
		[InlineData("/Engine/Platforms/PlatformD/**", "Engine/Platforms/PlatformD")]
		[InlineData("!/MyGame/Plugins/**/Content/**", "MyGame/Plugins")]
		[InlineData("/Engine/Binaries/Win64/UnrealEditor*.pdb", "Engine/Binaries/Win64")]
		[InlineData("/Odd/\\[Name\\]\\?.txt", "Odd")]
		[InlineData("/*/", "")]
		[InlineData("**/Mac/**", null)]
		public void ViewLinesHaveLiteralPrefixes(string line, string? expected)
		{
			Assert.Equal(expected, LoreSync.GetViewLinePrefix(line));
		}

		[Fact]
		public void ViewChangesAreScopedToFolders()
		{
			List<string> main = new List<string> { "**", "!/*", "/*/", "!/Engine/**", "/Engine/Platforms/PlatformA/**", "/Engine/Platforms/PlatformD/**" };
			List<string> release = new List<string> { "**", "!/*", "/*/", "!/Engine/**", "/Engine/Platforms/PlatformA/**" };
			Assert.Equal(new[] { "Engine/Platforms/PlatformD" }, LoreSync.GetAffectedFolders(main, release));
			Assert.Empty(LoreSync.GetAffectedFolders(main, main)!);

			// A line that matches at any depth could change anything
			Assert.Null(LoreSync.GetAffectedFolders(main, main.Append("*.pdb").ToList()));

			// Reordering exclusions next to each other (eg. paths moved between sync categories) changes nothing
			List<string> reordered = new List<string>(main);
			(reordered[4], reordered[5]) = (reordered[5], reordered[4]);
			Assert.Empty(LoreSync.GetAffectedFolders(main, reordered)!);
			Assert.True(MatchSame(main, reordered));

			// Moving a line past one of the other kind changes which rule wins, also alongside a changed line
			List<string> crossed = new List<string>(main);
			(crossed[3], crossed[4]) = (crossed[4], crossed[3]);
			Assert.Null(LoreSync.GetAffectedFolders(main, crossed));
			Assert.False(MatchSame(main, crossed));
			Assert.Null(LoreSync.GetAffectedFolders(main, crossed.Take(5).ToList()));
		}

		static bool MatchSame(List<string> first, List<string> second)
		{
			LoreViewMatcher firstMatcher = new LoreViewMatcher(first);
			LoreViewMatcher secondMatcher = new LoreViewMatcher(second);
			string[] paths = { "Engine/Platforms/PlatformA/a.txt", "Engine/Platforms/PlatformD/d.txt", "Engine/Source/s.cpp", "MyGame/g.uproject", "root.txt" };
			return paths.All(x => firstMatcher.Matches(x) == secondMatcher.Matches(x));
		}

		[Fact]
		public void KeptFilesKeepTheirOriginalBase()
		{
			EpicGames.Core.DirectoryReference dataFolder = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-kept-{Guid.NewGuid():N}"));
			Assert.Empty(LoreKeptFiles.Load(dataFolder).BaseChanges);

			LoreKeptFiles kept = new LoreKeptFiles();
			kept.Add("Engine/Source/Foo.cpp", 768492);
			kept.Add("engine/source/foo.cpp", 781768); // kept again by a later sync: still based on the first changelist
			kept.Save(dataFolder);

			LoreKeptFiles loaded = LoreKeptFiles.Load(dataFolder);
			Assert.Single(loaded.BaseChanges);
			Assert.Equal(768492, loaded.BaseChanges["ENGINE/Source/Foo.cpp"]);
		}

		[Fact]
		public void ScanStatusEventsAreDecoded()
		{
			LoreOutputParser parser = new LoreOutputParser();
			List<LoreEvent> events = Parse(parser,
				"{\"tagName\":\"repositoryStatusFile\",\"data\":{\"path\":\"Engine/Source/Runtime/Core/Public/Misc/AES.h\",\"size\":4097,\"action\":\"keep\",\"type\":\"file\",\"flagStaged\":false,\"flagDirty\":true,\"fromPath\":\"\"}}",
				"{\"tagName\":\"repositoryStatusFile\",\"data\":{\"path\":\"Engine/Source/Runtime/Core/Public/Misc/Base64.h\",\"size\":0,\"action\":\"delete\",\"type\":\"file\",\"flagStaged\":false,\"flagDirty\":true,\"fromPath\":\"\"}}",
				"{\"tagName\":\"repositoryStatusFile\",\"data\":{\"path\":\"MyGame/Content/Characters/M_Hero_Samplename\",\"size\":0,\"action\":\"move\",\"type\":\"directory\",\"flagStaged\":false,\"flagDirty\":false,\"fromPath\":\"MyGame/Content/Characters/M_Hero_SampleName\"}}");
			List<LoreStatusEntry> entries = events.Select(LoreStatusEntry.FromEvent).ToList();
			Assert.Equal(new LoreStatusEntry("Engine/Source/Runtime/Core/Public/Misc/AES.h", LoreStatusEntry.Modified, true), entries[0]);
			Assert.Equal(LoreStatusEntry.Missing, entries[1].Action);
			Assert.False(entries[2].IsFile);
		}

		[Fact]
		public void ScanPathsFollowTheViewsIncludes()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-scan-{Guid.NewGuid():N}"));
			foreach (string file in new[] { "a.txt", "B.bat", "Engine/Source/X.h", "MyGame/Config/DefaultEngine.ini", "MyGame/Content/Big.uasset" })
			{
				EpicGames.Core.FileReference path = EpicGames.Core.FileReference.Combine(root, file);
				EpicGames.Core.DirectoryReference.CreateDirectory(path.Directory);
				EpicGames.Core.FileReference.WriteAllText(path, "x");
			}
			try
			{
				string[] view =
				{
					"# Generated by UnrealGameSync",
					"**",
					"/*/",
					"/Engine/Restricted/Foo/**",
					"!/*",
					"!/Engine/**",
					"!/Engine/Source/**",
					"!/MyGame/Config/**",
					"!/MyGame/MyGame.uproject",
					"!/Samples/Games/Lyra/**",
				};
				Assert.Equal(new[] { "a.txt", "B.bat", "Engine", "MyGame/Config" }, LoreCheck.GetScanPaths(root, view));

				// Lines that can match anywhere, or any folder at the root, need the whole instance
				Assert.Null(LoreCheck.GetScanPaths(root, view.Append("!**/Config/**")));
				Assert.Null(LoreCheck.GetScanPaths(root, view.Append("!/*/Content/**")));
			}
			finally
			{
				EpicGames.Core.DirectoryReference.Delete(root, true);
			}
		}

		[Fact]
		public void ChecksRunEverySyncWhenQuickAndOnlyOnATimerIfSetOtherwise()
		{
			DateTime now = new DateTime(2026, 10, 2, 12, 0, 0, DateTimeKind.Utc);
			Assert.True(LoreCheck.IsDue(null, now));
			Assert.True(LoreCheck.IsDue(new LoreCheckState { LastCheckUtc = now.AddMinutes(-1), LastSeconds = 0.8 }, now));
			Assert.False(LoreCheck.IsDue(new LoreCheckState { LastCheckUtc = now.AddHours(-2), LastSeconds = 66 }, now));
			Assert.False(LoreCheck.IsDue(new LoreCheckState { LastCheckUtc = now.AddDays(-30), LastSeconds = 66 }, now));
			Assert.False(LoreCheck.IsDue(new LoreCheckState { LastCheckUtc = now.AddHours(-2), LastSeconds = 66 }, now, 24));
			Assert.True(LoreCheck.IsDue(new LoreCheckState { LastCheckUtc = now.AddDays(-1), LastSeconds = 66 }, now, 24));
		}

		[Fact]
		public void CheckTimeEstimatesSplitSmallAndLargeWorkspaces()
		{
			Assert.True(TimeSpan.FromSeconds(LoreCheck.EstimateSeconds(15886)) < LoreCheck.QuickCheckTime);
			Assert.True(TimeSpan.FromSeconds(LoreCheck.EstimateSeconds(4760000)) > TimeSpan.FromSeconds(45));
		}

		[Fact]
		public void DriftedFilesFindWhatChangedSinceTheySeenLast()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-drifted-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference dataFolder = EpicGames.Core.DirectoryReference.Combine(root, ".ugs");
			try
			{
				EpicGames.Core.DirectoryReference.CreateDirectory(EpicGames.Core.DirectoryReference.Combine(root, "Engine", "Source"));
				void Write(string path, string text, DateTime time)
				{
					string file = System.IO.Path.Combine(root.FullName, path);
					System.IO.File.WriteAllText(file, text);
					System.IO.File.SetLastWriteTimeUtc(file, time);
				}
				DateTime time = new DateTime(2026, 10, 2, 12, 0, 0, DateTimeKind.Utc);
				Write("Engine/Source/A.h", "a", time);
				Write("Engine/Source/B.h", "b", time);

				// A sync wrote A.h and B.h and deleted C.h
				LoreDriftedFiles drifted = LoreDriftedFiles.Load(dataFolder);
				Assert.Equal(0, drifted.Count);
				drifted.Update(root, new[] { "Engine/Source/A.h", "Engine/Source/B.h", "Engine/Source/C.h" }, new HashSet<string>(new[] { "Engine/Source/C.h" }, StringComparer.OrdinalIgnoreCase));
				drifted.Save(dataFolder);

				// Nothing changed since
				drifted = LoreDriftedFiles.Load(dataFolder);
				Assert.Equal(3, drifted.Count);
				Assert.Empty(drifted.FindChanged(root, new HashSet<string>()));

				// A revert rewrites A.h with the same size, later; 'p4 clean' puts back C.h; the next sync writes B.h again
				Write("Engine/Source/A.h", "x", time.AddMinutes(5));
				Write("Engine/Source/C.h", "c", time.AddMinutes(5));
				Write("Engine/Source/B.h", "bb", time.AddMinutes(5));
				List<string> changed = drifted.FindChanged(root, new HashSet<string>(new[] { "engine/source/b.h" }, StringComparer.OrdinalIgnoreCase));
				Assert.Equal(new[] { "Engine/Source/A.h", "Engine/Source/C.h" }, changed.OrderBy(x => x, StringComparer.Ordinal));
				Assert.Equal(new[] { "Engine/Source/C.h" }, drifted.GetDeletedBySync(changed));

				// Once put back (C.h deleted again), they're recorded as they are, and C.h is still one a sync deleted
				System.IO.File.Delete(System.IO.Path.Combine(root.FullName, "Engine/Source/C.h"));
				drifted.Refresh(root, changed);
				drifted.Update(root, new[] { "Engine/Source/B.h" }, new HashSet<string>());
				drifted.Save(dataFolder);
				drifted = LoreDriftedFiles.Load(dataFolder);
				Assert.Empty(drifted.FindChanged(root, new HashSet<string>()));
				Write("Engine/Source/C.h", "c", time.AddMinutes(10));
				Assert.Equal(new[] { "Engine/Source/C.h" }, drifted.GetDeletedBySync(drifted.FindChanged(root, new HashSet<string>())));

				// Cleared once Perforce's have table describes the workspace again
				LoreDriftedFiles.Clear(dataFolder);
				Assert.Equal(0, LoreDriftedFiles.Load(dataFolder).Count);
			}
			finally
			{
				EpicGames.Core.FileUtils.ForceDeleteDirectory(root);
			}
		}

		[Fact]
		public void FilterChangesAreRecordedUntilDone()
		{
			EpicGames.Core.DirectoryReference dataFolder = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-viewchange-{Guid.NewGuid():N}"));
			try
			{
				Assert.Null(LoreViewChange.Load(dataFolder));
				List<string> before = new List<string> { "**", "!/Engine/Source/**" };
				List<string> after = new List<string> { "**", "!/Engine/Source/**", "/Engine/Source/Runtime/Core/Public/Misc/**" };
				new LoreViewChange { PreviousViews = new List<List<string>> { before }, NewView = after }.Save(dataFolder);
				LoreViewChange? change = LoreViewChange.Load(dataFolder);
				Assert.NotNull(change);
				Assert.Equal(before, Assert.Single(change!.PreviousViews));
				Assert.Equal(after, change.NewView);
				Assert.Equal(new[] { "Engine/Source/Runtime/Core/Public/Misc" }, LoreSync.GetAffectedFolders(before, after));
				LoreViewChange.Delete(dataFolder);
				Assert.Null(LoreViewChange.Load(dataFolder));
			}
			finally
			{
				EpicGames.Core.FileUtils.ForceDeleteDirectory(dataFolder);
			}
		}

		[Fact]
		public void MovedHaveRevisionsRecordTheirChangelist()
		{
			EpicGames.Core.DirectoryReference dataFolder = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-moved-{Guid.NewGuid():N}"));
			try
			{
				LoreDriftedFiles.AddHaveMoved(dataFolder, new[] { "Engine/A.h", "Engine/B.h" }, 781768);
				LoreDriftedFiles.AddHaveMoved(dataFolder, new[] { "Engine/B.h" }, 768492);
				Dictionary<string, int> moved = LoreDriftedFiles.LoadHaveMovedChanges(dataFolder);
				Assert.Equal(781768, moved["engine/a.h"]);
				Assert.Equal(768492, moved["Engine/B.h"]);
				Assert.Equal(2, LoreDriftedFiles.LoadHaveMoved(dataFolder).Count);

				// A filter change took B.h out of the have table: it's forgotten
				LoreDriftedFiles.RemoveHaveMoved(dataFolder, new[] { "engine/b.h" });
				Assert.Equal(new[] { "Engine/A.h" }, LoreDriftedFiles.LoadHaveMovedChanges(dataFolder).Keys);

				// A record from an earlier build lists paths only: the changelist is unknown, so the next sync records them at its own
				System.IO.File.WriteAllLines(System.IO.Path.Combine(dataFolder.FullName, "lore-have-moved.txt"), new[] { "Engine/Old.h", "" });
				moved = LoreDriftedFiles.LoadHaveMovedChanges(dataFolder);
				Assert.Single(moved);
				Assert.Equal(0, moved["Engine/Old.h"]);
			}
			finally
			{
				EpicGames.Core.FileUtils.ForceDeleteDirectory(dataFolder);
			}
		}

		[Fact]
		public void DriftedFilesAreCutBackToWhatDiffers()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-prune-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference dataFolder = EpicGames.Core.DirectoryReference.Combine(root, ".ugs");
			try
			{
				LoreDriftedFiles drifted = LoreDriftedFiles.Load(dataFolder);
				drifted.Update(root, Enumerable.Range(0, 100).Select(x => $"Engine/F{x}.h"), new HashSet<string>());
				Assert.True(drifted.ShouldPrune(50));
				Assert.False(drifted.ShouldPrune(100));
				LoreDriftedFiles.AddHaveMoved(dataFolder, new[] { "Engine/F7.h" }, 781768);
				HashSet<string> keep = LoreDriftedFiles.LoadHaveMoved(dataFolder);
				keep.UnionWith(new[] { "Engine/F1.h", "Engine/F2.h", "Engine/F3.h", "Engine/F4.h", "Engine/F5.h", "Engine/F6.h", "Engine/F8.h", "Engine/F9.h", "Engine/F10.h", "Engine/F11.h", "Engine/F12.h", "Engine/F13.h", "Engine/F14.h", "Engine/F15.h", "Engine/F16.h", "Engine/F17.h", "Engine/F18.h", "Engine/F19.h", "Engine/F20.h" });
				drifted.RetainOnly(keep);
				Assert.Equal(20, drifted.Count);
				drifted.NoteChange(781768);
				drifted.NoteChange(768492);
				drifted.Save(dataFolder);
				Assert.Equal(781768, LoreDriftedFiles.LoadNewestChange(dataFolder));

				// Remembered, so the next cut needs the record to triple first
				drifted = LoreDriftedFiles.Load(dataFolder);
				Assert.Equal(20, drifted.Count);
				Assert.Equal(20, drifted.PrunedCount);
				drifted.Update(root, Enumerable.Range(100, 30).Select(x => $"Engine/F{x}.h"), new HashSet<string>());
				Assert.False(drifted.ShouldPrune(10));
				drifted.Update(root, Enumerable.Range(130, 20).Select(x => $"Engine/F{x}.h"), new HashSet<string>());
				Assert.True(drifted.ShouldPrune(10));
				Assert.Contains("engine/f7.h", LoreDriftedFiles.LoadHaveMoved(dataFolder));
				LoreDriftedFiles.Clear(dataFolder);
				Assert.Empty(LoreDriftedFiles.LoadHaveMoved(dataFolder));
			}
			finally
			{
				EpicGames.Core.FileUtils.ForceDeleteDirectory(root);
			}
		}

		[Fact]
		public void ChangeJournalFindsTheFilesChangedBetweenTwoPoints()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-journal-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference.CreateDirectory(EpicGames.Core.DirectoryReference.Combine(root, "Engine", "Source"));
			try
			{
				System.IO.File.WriteAllText(System.IO.Path.Combine(root.FullName, "Engine", "Source", "Before.h"), "before");
				LoreJournalPosition? from = LoreChangeJournal.GetPosition(root);
				if (from == null)
				{
					return;     // the volume has no change journal
				}
				System.IO.File.WriteAllText(System.IO.Path.Combine(root.FullName, "Engine", "Source", "Changed.h"), "changed");
				LoreJournalPosition? to = LoreChangeJournal.GetPosition(root);
				System.IO.File.WriteAllText(System.IO.Path.Combine(root.FullName, "Engine", "Source", "After.h"), "after");
				HashSet<string>? changed = LoreChangeJournal.FindChanged(root, from.Value, to!.Value);
				Assert.NotNull(changed);
				Assert.Contains("Engine/Source/Changed.h", changed!);
				Assert.DoesNotContain("Engine/Source/Before.h", changed);
				Assert.DoesNotContain("Engine/Source/After.h", changed);
				Assert.Null(LoreChangeJournal.FindChanged(root, new LoreJournalPosition(from.Value.JournalId + 1, from.Value.Usn), to.Value));
			}
			finally
			{
				EpicGames.Core.FileUtils.ForceDeleteDirectory(root);
			}
		}

		[Fact]
		public void FilesOpenAtTheLastSyncAreRemembered()
		{
			EpicGames.Core.DirectoryReference dataFolder = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-opened-{Guid.NewGuid():N}"));
			try
			{
				Assert.Empty(LorePerforceSync.LoadOpenedAtLastSync(dataFolder));
				LorePerforceSync.SaveOpenedAtLastSync(dataFolder, new[] { "Engine/Source/A.h", "MyGame/B.cpp" });
				HashSet<string> opened = LorePerforceSync.LoadOpenedAtLastSync(dataFolder);
				Assert.Equal(2, opened.Count);
				Assert.Contains("engine/source/a.h", opened);
				LorePerforceSync.ClearOpenedAtLastSync(dataFolder);
				Assert.Empty(LorePerforceSync.LoadOpenedAtLastSync(dataFolder));
			}
			finally
			{
				EpicGames.Core.FileUtils.ForceDeleteDirectory(dataFolder);
			}
		}

		[Fact]
		public void KeptJournalsKnowWhetherTheirSyncIsRunning()
		{
			EpicGames.Core.DirectoryReference dir = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-journal-{Guid.NewGuid():N}"));
			try
			{
				EpicGames.Core.FileReference file = EpicGames.Core.FileReference.Combine(dir, LoreKeptJournal.FileName);
				LoreKeptJournal journal = LoreKeptJournal.ForCurrentProcess();
				journal.Files["Engine/Source/Runtime/Core/Public/Core.h"] = "Engine\\Source\\Runtime\\Core\\Public\\Core.h";
				journal.Files["Engine/Source/Deleted.h"] = null;
				journal.Save(file);

				LoreKeptJournal loaded = LoreKeptJournal.Load(file)!;
				Assert.True(loaded.IsOwnerRunning());
				Assert.Equal(2, loaded.Files.Count);
				Assert.Null(loaded.Files["ENGINE/Source/Deleted.h"]);

				// Same process id, different start time: a reused id, so the sync that wrote it is gone
				loaded.ProcessStartUtc = loaded.ProcessStartUtc.AddMinutes(-5);
				Assert.False(loaded.IsOwnerRunning());
				Assert.Null(LoreKeptJournal.Load(EpicGames.Core.FileReference.Combine(dir, "missing.json")));
			}
			finally
			{
				EpicGames.Core.DirectoryReference.Delete(dir, true);
			}
		}

		[Fact]
		public void PendingHaveRevisionsRoundTripAndVanishWhenEmpty()
		{
			EpicGames.Core.DirectoryReference dataFolder = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-pending-{Guid.NewGuid():N}"));
			try
			{
				LoreHavePending pending = new LoreHavePending();
				pending.Changes["Engine/Source/Runtime/Core/Public/Misc/Optional.h"] = 781768;
				pending.Save(dataFolder);
				Assert.Equal(781768, LoreHavePending.Load(dataFolder).Changes["engine/source/runtime/core/public/misc/optional.h"]);

				pending.Changes.Clear();
				pending.Save(dataFolder);
				Assert.False(EpicGames.Core.FileReference.Exists(EpicGames.Core.FileReference.Combine(dataFolder, "lore-have-pending.json")));
				Assert.Empty(LoreHavePending.Load(dataFolder).Changes);
			}
			finally
			{
				if (EpicGames.Core.DirectoryReference.Exists(dataFolder))
				{
					EpicGames.Core.DirectoryReference.Delete(dataFolder, true);
				}
			}
		}

		[Fact]
		public void FilesHeldOpenAreFound()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-inuse-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference.CreateDirectory(root);
			try
			{
				EpicGames.Core.FileReference.WriteAllText(EpicGames.Core.FileReference.Combine(root, "held.txt"), "x");
				EpicGames.Core.FileReference.WriteAllText(EpicGames.Core.FileReference.Combine(root, "free.txt"), "x");
				using (System.IO.FileStream held = new System.IO.FileStream(EpicGames.Core.FileReference.Combine(root, "held.txt").FullName, System.IO.FileMode.Open, System.IO.FileAccess.Read, System.IO.FileShare.Read))
				{
					Assert.Equal(new[] { "held.txt" }, LoreSync.FindFilesInUse(root, new[] { "held.txt", "free.txt", "missing.txt" }));
				}
				Assert.Empty(LoreSync.FindFilesInUse(root, new[] { "held.txt", "free.txt" }));
			}
			finally
			{
				EpicGames.Core.DirectoryReference.Delete(root, true);
			}
		}

		[Fact]
		public void KeptRecordFallsBackToTheCopyWithTheInstance()
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-keptcopy-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference dataFolder = EpicGames.Core.DirectoryReference.Combine(root, ".ugs");
			EpicGames.Core.DirectoryReference.CreateDirectory(EpicGames.Core.DirectoryReference.Combine(root, ".lore"));
			try
			{
				LoreKeptFiles kept = new LoreKeptFiles();
				kept.Add("Engine/Source/Runtime/Core/Public/Core.h", 781768);
				kept.Save(dataFolder);
				EpicGames.Core.FileReference.Delete(EpicGames.Core.FileReference.Combine(dataFolder, "lore-kept.json"));
				Assert.Equal(781768, LoreKeptFiles.Load(dataFolder).BaseChanges["Engine/Source/Runtime/Core/Public/Core.h"]);
			}
			finally
			{
				EpicGames.Core.DirectoryReference.Delete(root, true);
			}
		}

		[Fact]
		public void StreamMismatchIsKnownAfterALoreStreamSwitch()
		{
			Assert.False(new LoreWorkspaceSettings { Stream = "//Depot/Main", ClientStream = "//Depot/Main" }.IsOnOtherStreamThanClient);
			Assert.True(new LoreWorkspaceSettings { Stream = "//Depot/Release-1.0", ClientStream = "//Depot/Main" }.IsOnOtherStreamThanClient);
			Assert.False(new LoreWorkspaceSettings { Stream = "//Depot/Release-1.0" }.IsOnOtherStreamThanClient);
		}

		[Fact]
		public void AlwaysWritableTypesAreRecognised()
		{
			Assert.True(LorePerforceSync.IsAlwaysWritableType("binary+w"));
			Assert.True(LorePerforceSync.IsAlwaysWritableType("text+wx"));
			Assert.True(LorePerforceSync.IsAlwaysWritableType("binary+S2w"));
			Assert.False(LorePerforceSync.IsAlwaysWritableType("binary+l"));
			Assert.False(LorePerforceSync.IsAlwaysWritableType("text"));
			Assert.False(LorePerforceSync.IsAlwaysWritableType(null));
		}

		[Theory]
		[InlineData("//Depot/Main", null, "main")]
		[InlineData("//Depot/Release-1.0", null, "Release-1.0")]
		[InlineData("//Depot/Release-1.0", "main", "main")]
		public void TakeoverBranchFollowsTheClientsStream(string clientStream, string? explicitBranch, string expected)
		{
			// Settings left from an earlier time in Lore mode on another stream don't count: the files on disk are the client stream's
			Assert.Equal(expected, LoreBackendSwitch.GetTakeoverBranch(clientStream, explicitBranch));
		}

		[Fact]
		public void FilteredOutSpecsFollowTheSyncFilter()
		{
			static string[] Specs(string syncPath, string line) => LoreBackendSwitch.GetFilteredOutSpecs(new[] { "/*", syncPath }, new[] { line }).ToArray();

			// Perforce's "..." between slashes needs a directory, the filter's doesn't
			Assert.Equal(new[] { "Engine/PlatformC/...", "Engine/.../PlatformC/..." }, Specs("/Engine/...", "-.../PlatformC/..."));
			Assert.Equal(new[] { "Engine/Source/ThirdParty/Mac/...", "Engine/Source/ThirdParty/.../Mac/..." }, Specs("/Engine/...", "-/Engine/Source/ThirdParty/.../Mac/..."));
			Assert.Empty(Specs("/EngineTest/...", "-/Engine/Source/..."));
			Assert.Equal(new[] { "Engine/*.uasset", "Engine/.../*.uasset" }, Specs("/Engine/...", "-*.uasset"));
			Assert.Equal(new[] { "Engine/*/Binaries/Mac/...", "Engine/.../*/Binaries/Mac/...", "Engine/Binaries/Mac/..." }, Specs("/Engine/...", "-*/Binaries/Mac/"));

			// An unanchored pattern applies at any depth, the root's too; "..." inside a name is a component of its own
			Assert.Equal(new[] { "Engine/Engine/Extras/...", "Engine/.../Engine/Extras/...", "Engine/Extras/..." }, Specs("/Engine/...", "-Engine/Extras/"));
			Assert.Equal(new[] { "Engine/Plat*/Foo/...", "Engine/Plat*/.../Foo/..." }, Specs("/Engine/...", "-/Engine/Plat.../Foo/"));

			// What a file spec can't say is left out, and so are inclusions
			Assert.Empty(Specs("/Engine/...", "-/Engine/File?.txt"));
			Assert.Empty(Specs("/Engine/...", "-/Engine/NoExtension."));
			Assert.Empty(Specs("/Engine/...", "+/Engine/Plugins/..."));

			// The whole stream, and a sync path deeper than the pattern's first directory
			Assert.Equal(new[] { "PlatformC/...", ".../PlatformC/...", "MyGame/Content/..." }, LoreBackendSwitch.GetFilteredOutSpecs(new[] { "/..." }, new[] { "-.../PlatformC/...", "-/MyGame/Content/..." }));
			Assert.Equal(new[] { "MyGame/Plugins/Foo/Content/...", "MyGame/Plugins/Foo/.../Content/..." }, LoreBackendSwitch.GetFilteredOutSpecs(new[] { "/MyGame/Plugins/Foo/..." }, new[] { "-/MyGame/.../Content/...", "-/MyGame/Plugins/Bar/..." }));

			// The last rule that matches a file wins: an exclusion a later line may include again isn't counted
			Assert.Empty(LoreBackendSwitch.GetFilteredOutSpecs(new[] { "/*", "/Engine/Source/Runtime/Core/...", "/Samples/Games/Lyra/..." }, new[] { "-/...", "/*", "/Engine/Source/Runtime/Core/...", "/Samples/Games/Lyra/..." }));
			Assert.Empty(LoreBackendSwitch.GetFilteredOutSpecs(new[] { "/Engine/..." }, new[] { "-/Engine/Source/...", "/Engine/Source/Runtime/Core/..." }));
			Assert.Equal(new[] { "Engine/PlatformC/...", "Engine/.../PlatformC/..." }, LoreBackendSwitch.GetFilteredOutSpecs(new[] { "/Engine/..." }, new[] { "-.../PlatformC/...", "/Samples/Games/Lyra/..." }));
		}

		[Fact]
		public void LoreModeIsOfferedOnlyWhenTheProjectsConfigurationNamesAMirror()
		{
			ConfigFile none = new ConfigFile();
			none.Parse(new[] { "[Options]", "UseFastModularVersioning=true" });
			ConfigFile named = new ConfigFile();
			named.Parse(new[] { "[Lore]", "Remote= lore.example.com/Other " });
			ConfigFile empty = new ConfigFile();
			empty.Parse(new[] { "[Lore]", "Remote=" });

			Assert.Null(LoreWorkspace.GetConfiguredRemote("//Other/Main", none, null));
			Assert.Null(LoreWorkspace.GetConfiguredRemote("//Other/Main", empty, null));
			Assert.Null(LoreWorkspace.GetConfiguredRemote("//Other/Main", null, null));
			Assert.Equal("lore.example.com/Other", LoreWorkspace.GetConfiguredRemote("//Other/Main", named, null));

			Assert.False(LoreWorkspace.IsLoreAvailable("//Other/Main", none, null));
			Assert.True(LoreWorkspace.IsLoreAvailable("//Other/Main", named, null));
			Assert.False(LoreWorkspace.IsLoreAvailable("//Depot/Main", none, null));
			Assert.False(LoreWorkspace.IsLoreAvailable(null, empty, null));
		}

		[Fact]
		public void TheUsersLoreMirrorsComeBeforeTheProjectsAndMatchByDepot()
		{
			ConfigFile named = new ConfigFile();
			named.Parse(new[] { "[Lore]", "Remote=lore.example.com/FromProject" });
			LoreMirrorSettings[] mirrors =
			{
				new LoreMirrorSettings { Depot = "", Remote = "lore.example.com/NoDepot" },
				new LoreMirrorSettings { Depot = "Other", Remote = " " },
				new LoreMirrorSettings { Depot = " //other ", Remote = " lore.example.com/Other " },
				new LoreMirrorSettings { Depot = "Third", Remote = "lore.example.com/Third" },
			};

			Assert.Equal("lore.example.com/Other", LoreWorkspace.GetConfiguredRemote("//Other/Main", named, mirrors));
			Assert.Equal("lore.example.com/Other", LoreWorkspace.GetConfiguredRemote("//Other/Release-2.0", null, mirrors));
			Assert.Equal("lore.example.com/FromProject", LoreWorkspace.GetConfiguredRemote("//Lyra/Main", named, mirrors));
			Assert.Null(LoreWorkspace.GetConfiguredRemote("//Lyra/Main", null, mirrors));
			Assert.True(LoreWorkspace.IsLoreAvailable("//Third/Main", null, mirrors));
			Assert.False(LoreWorkspace.IsLoreAvailable("//Lyra/Main", null, mirrors));
		}

		[Fact]
		public void AStreamMirroredInARepositoryOfItsOwnGetsItsOwnMirror()
		{
			// As //Game/Main's UnrealGameSync.ini, which every Game stream gets a copy of
			ConfigFile project = new ConfigFile();
			project.Parse(new[]
			{
				"[Lore]",
				"Remote=lore.example.com/Game",
				"+StreamRemote=(Stream=\"//Game/Dev-Secure\", Remote=\"lore.example.com/secure/dev-secure\")",
				"+StreamRemote=(Stream=\"//Game/Dev-Empty\", Remote=\"\")",
				"+StreamRemote=(Remote=\"lore.example.com/NoStream\")",
			});

			Assert.Equal("lore.example.com/secure/dev-secure", LoreWorkspace.GetConfiguredRemote("//Game/Dev-Secure", project, null));
			Assert.Equal("lore.example.com/secure/dev-secure", LoreWorkspace.GetConfiguredRemote("//game/dev-secure/", project, null));
			Assert.Equal("lore.example.com/Game", LoreWorkspace.GetConfiguredRemote("//Game/Main", project, null));
			Assert.Equal("lore.example.com/Game", LoreWorkspace.GetConfiguredRemote("//Game/Dev-Secure-Staging", project, null));
			Assert.Equal("lore.example.com/Game", LoreWorkspace.GetConfiguredRemote("//Game/Dev-Empty", project, null));

			// The Lore branch is still the stream's name
			Assert.Equal("Dev-Secure", LoreWorkspace.GetMirrorBranch("//Game/Dev-Secure"));

			// The project's mirror for the stream wins over the user's for the depot (eg. one left over from an earlier setup)...
			LoreMirrorSettings[] depotMirror = { new LoreMirrorSettings { Depot = "Game", Remote = "lore.example.com/UserGame" } };
			Assert.Equal("lore.example.com/secure/dev-secure", LoreWorkspace.GetConfiguredRemote("//Game/Dev-Secure", project, depotMirror));
			Assert.Equal("lore.example.com/UserGame", LoreWorkspace.GetConfiguredRemote("//Game/Main", project, depotMirror));

			// ...and the user's for the stream wins over both; a stream entry doesn't match other streams or count as a depot entry
			LoreMirrorSettings[] streamMirrors =
			{
				new LoreMirrorSettings { Depot = "//Game/Dev-Secure", Remote = " lore.example.com/MySecure " },
				new LoreMirrorSettings { Depot = "//Lyra/Dev-Thing", Remote = "lore.example.com/LyraThing" },
				new LoreMirrorSettings { Depot = "//Game/Dev-Blank", Remote = " " },
				new LoreMirrorSettings { Depot = "Game", Remote = "lore.example.com/UserGame" },
			};
			Assert.Equal("lore.example.com/MySecure", LoreWorkspace.GetConfiguredRemote("//Game/Dev-Secure", project, streamMirrors));
			Assert.Equal("lore.example.com/UserGame", LoreWorkspace.GetConfiguredRemote("//Game/Dev-Blank", project, streamMirrors));
			Assert.Equal("lore.example.com/LyraThing", LoreWorkspace.GetConfiguredRemote("//Lyra/Dev-Thing", null, streamMirrors));
			Assert.Null(LoreWorkspace.GetConfiguredRemote("//Lyra/Main", null, streamMirrors));
			Assert.False(LoreWorkspace.IsLoreAvailable("//Lyra/Main", null, streamMirrors));

			// A workspace switched to Lore mode keeps the mirror it was switched with (eg. one passed as -Remote=), over every configured one
			UserWorkspaceSettings switched = new UserWorkspaceSettings { Lore = new LoreWorkspaceSettings { Remote = "lore.example.com/switched-with" } };
			Assert.Equal("lore.example.com/switched-with", LoreWorkspace.GetRemote(switched, "//Game/Dev-Secure", project, depotMirror));
			Assert.Equal("lore.example.com/switched-with", LoreWorkspace.GetRemote(switched, "//Game/Main", project, streamMirrors));
		}

		[Fact]
		public void ALoreStreamSwitchIsRefusedOnlyIntoOrOutOfAStreamWithAMirrorOfItsOwn()
		{
			ConfigFile project = new ConfigFile();
			project.Parse(new[]
			{
				"[Lore]",
				"Remote=lore.example.com/Game",
				"+StreamRemote=(Stream=\"//Game/Dev-Secure\", Remote=\"lore.example.com/secure/dev-secure\")",
			});
			const string game = "https://lore.example.com/Game/";
			const string secure = "lore.example.com/secure/dev-secure";

			// Out of and into the stream with a mirror of its own: refused, naming the stream's mirror
			string? outOf = LoreWorkspace.GetStreamSwitchMirrorConflict("//Game/Dev-Secure", "//Game/Main", secure, project, null);
			Assert.NotNull(outOf);
			Assert.Contains("lore.example.com/Game", outOf, StringComparison.Ordinal);
			string? into = LoreWorkspace.GetStreamSwitchMirrorConflict("//Game/Main", "//Game/Dev-Secure", game, project, null);
			Assert.NotNull(into);
			Assert.Contains(secure, into, StringComparison.Ordinal);

			// Between the depot's other streams: as before, even with a mirror URL that doesn't match the configured one (eg. passed as -Remote=)
			Assert.Null(LoreWorkspace.GetStreamSwitchMirrorConflict("//Game/Main", "//Game/Release-1.0", game, project, null));
			Assert.Null(LoreWorkspace.GetStreamSwitchMirrorConflict("//Game/Main", "//Game/Release-1.0", "lore-alias.example.com/Game", project, null));

			// The user's mirror for a stream counts as one of its own too
			LoreMirrorSettings[] mirrors = { new LoreMirrorSettings { Depot = "//Game/Dev-Mine", Remote = "lore.example.com/mine" } };
			Assert.NotNull(LoreWorkspace.GetStreamSwitchMirrorConflict("//Game/Main", "//Game/Dev-Mine", game, project, mirrors));
			Assert.Null(LoreWorkspace.GetStreamSwitchMirrorConflict("//Game/Main", "//Game/Dev-Mine", "lore.example.com/mine", project, mirrors));
		}

		[Fact]
		public void MirrorUrlsMatchIgnoringCaseSchemeAndTrailingSlash()
		{
			Assert.True(LoreWorkspace.IsSameRemote("lore.example.com/Game", "https://LORE.example.com/game/"));
			Assert.True(LoreWorkspace.IsSameRemote(" lore.example.com/Game ", "lore.example.com/Game"));
			Assert.False(LoreWorkspace.IsSameRemote("lore.example.com/Game", "lore.example.com/secure/dev-secure"));

			// Unknown on either side doesn't block (eg. a stream with no mirror configured), as before
			Assert.True(LoreWorkspace.IsSameRemote(null, "lore.example.com/Game"));
			Assert.True(LoreWorkspace.IsSameRemote("lore.example.com/Game", ""));
		}

		[Fact]
		public void LoreSettingsDroppedWhileTheGuiHasTheWorkspaceOpenStay()
		{
			EpicGames.Core.DirectoryReference root = CreateLoreModeWorkspace(781768);
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? gui));

			// A UGS without Lore mode saves the file without the fields it doesn't know
			EpicGames.Core.FileReference file = UserWorkspaceSettings.GetConfigFile(root);
			System.Text.Json.Nodes.JsonObject json = System.Text.Json.Nodes.JsonNode.Parse(EpicGames.Core.FileReference.ReadAllText(file))!.AsObject();
			json.Remove("Backend");
			json.Remove("Lore");
			EpicGames.Core.FileReference.WriteAllText(file, json.ToJsonString());

			// Then the GUI saves a change of its own: Lore mode stays, in the file and in the GUI
			gui!.Filter.View.Add("-/Foo/...");
			gui.Save(NullLogger.Instance);
			Assert.Equal(WorkspaceBackend.Lore, gui.Backend);
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? saved));
			Assert.Equal(WorkspaceBackend.Lore, saved!.Backend);
			Assert.Equal(781768, saved.Lore!.TakeoverChange);
			Assert.Equal(new[] { "-/Foo/..." }, saved.Filter.View);
		}

		static EpicGames.Core.DirectoryReference CreateLoreModeWorkspace(int change)
		{
			EpicGames.Core.DirectoryReference root = new EpicGames.Core.DirectoryReference(System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"ugs-lore-reset-{Guid.NewGuid():N}"));
			EpicGames.Core.DirectoryReference.CreateDirectory(EpicGames.Core.DirectoryReference.Combine(root, ".lore"));
			UserWorkspaceSettings settings = new UserWorkspaceSettings { RootDir = root, ClientName = "LoreTestClient", Backend = WorkspaceBackend.Lore, Lore = new LoreWorkspaceSettings { Stream = "//Depot/Main", TakeoverChange = 781768, TakeoverRevision = RevA } };
			settings.Save(NullLogger.Instance);
			EpicGames.Core.FileReference.WriteAllText(EpicGames.Core.FileReference.Combine(root, ".ugs", "state.json"), $"{{ \"ClientName\": \"LoreTestClient\", \"CurrentChangeNumber\": {change} }}");
			LoreWorkspaceBackup.Save(root, NullLogger.Instance);
			return root;
		}

		// What a UGS that doesn't know Lore mode leaves when it saves the workspace's settings: the fields it knows
		static void SaveWithoutLoreSettings(EpicGames.Core.DirectoryReference root)
		{
			EpicGames.Core.FileReference.WriteAllText(UserWorkspaceSettings.GetConfigFile(root), "{ \"ClientName\": \"LoreTestClient\", \"ProjectPath\": \"/MyGame/MyGame.uproject\" }");
		}

		[Fact]
		public void LoreSettingsDroppedByAnotherUgsAreRestored()
		{
			EpicGames.Core.DirectoryReference root = CreateLoreModeWorkspace(800000);
			SaveWithoutLoreSettings(root);

			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? loaded));
			Assert.Equal(LoreSettingsRecovery.Restored, loaded!.LoreRecovery);
			Assert.Equal(WorkspaceBackend.Lore, loaded.Backend);
			Assert.Equal(RevA, loaded.Lore!.TakeoverRevision);
			Assert.Equal("/MyGame/MyGame.uproject", loaded.ProjectPath);

			// Put back in the file too, so it's recovered once
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? again));
			Assert.Equal(LoreSettingsRecovery.None, again!.LoreRecovery);
			Assert.Equal(WorkspaceBackend.Lore, again.Backend);
		}

		[Fact]
		public void LoreSettingsAreRestoredAfterAnotherUgsSynced()
		{
			EpicGames.Core.DirectoryReference root = CreateLoreModeWorkspace(800000);
			new LoreCheckState { LastCheckUtc = DateTime.UtcNow, LastSeconds = 60 }.Save(EpicGames.Core.DirectoryReference.Combine(root, ".ugs"));
			SaveWithoutLoreSettings(root);
			EpicGames.Core.FileReference stateFile = EpicGames.Core.FileReference.Combine(root, ".ugs", "state.json");
			EpicGames.Core.FileReference.WriteAllText(stateFile, "{ \"ClientName\": \"LoreTestClient\", \"CurrentChangeNumber\": 800123, \"LastSyncChangeNumber\": 800123 }");

			// The other UGS synced through Perforce: Lore mode comes back (it holds what Perforce's have table describes), the workspace isn't
			// at a single changelist any more, and the next sync checks every file
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? loaded));
			Assert.Equal(LoreSettingsRecovery.RestoredAfterSync, loaded!.LoreRecovery);
			Assert.Equal(WorkspaceBackend.Lore, loaded.Backend);
			Assert.Equal(RevA, loaded.Lore!.TakeoverRevision);
			using (System.Text.Json.JsonDocument state = System.Text.Json.JsonDocument.Parse(EpicGames.Core.FileReference.ReadAllBytes(stateFile)))
			{
				Assert.Equal(-1, state.RootElement.GetProperty("CurrentChangeNumber").GetInt32());
				Assert.Equal(800123, state.RootElement.GetProperty("LastSyncChangeNumber").GetInt32());
			}
			Assert.Null(LoreCheckState.Load(EpicGames.Core.DirectoryReference.Combine(root, ".ugs")));

			// Recovered once
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? again));
			Assert.Equal(LoreSettingsRecovery.None, again!.LoreRecovery);
			Assert.Equal(WorkspaceBackend.Lore, again.Backend);
		}

		[Fact]
		public void SwitchingToPerforceModeIsntTakenForAReset()
		{
			EpicGames.Core.DirectoryReference root = CreateLoreModeWorkspace(800000);

			// As 'ugs backend perforce' leaves it: Perforce mode, Lore settings kept, the copy refreshed
			UserWorkspaceSettings settings = new UserWorkspaceSettings { RootDir = root, ClientName = "LoreTestClient", Backend = WorkspaceBackend.Perforce, Lore = new LoreWorkspaceSettings { TakeoverRevision = RevA } };
			settings.Save(NullLogger.Instance);
			LoreWorkspaceBackup.Save(root, NullLogger.Instance);
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? loaded));
			Assert.Equal(LoreSettingsRecovery.None, loaded!.LoreRecovery);
			Assert.Equal(WorkspaceBackend.Perforce, loaded.Backend);

			// ...and then saved by another UGS: the copy says Perforce mode, so nothing is restored either
			SaveWithoutLoreSettings(root);
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? reset));
			Assert.Equal(LoreSettingsRecovery.None, reset!.LoreRecovery);
			Assert.Equal(WorkspaceBackend.Perforce, reset.Backend);
		}

		[Fact]
		public void AnotherClientsLoreSettingsArentRestored()
		{
			EpicGames.Core.DirectoryReference root = CreateLoreModeWorkspace(800000);
			EpicGames.Core.FileReference.WriteAllText(UserWorkspaceSettings.GetConfigFile(root), "{ \"ClientName\": \"SomeoneElse\" }");
			Assert.True(UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? loaded));
			Assert.Equal(LoreSettingsRecovery.None, loaded!.LoreRecovery);
			Assert.Equal(WorkspaceBackend.Perforce, loaded.Backend);
		}

		[Fact]
		public void TextIsReadAsFromPerforce()
		{
			byte[] data = new byte[] { 0xEF, 0xBB, 0xBF }.Concat(System.Text.Encoding.UTF8.GetBytes("{\n\t\"A\": 1\n}\n")).ToArray();
			string text = LoreWorkspace.DecodeText(data);
			Assert.Equal("{\n\t\"A\": 1\n}\n", text);
			Assert.Equal(new[] { "{", "\t\"A\": 1", "}" }, LoreWorkspace.SplitLines(text));
			Assert.Equal(new[] { "a", "b" }, LoreWorkspace.SplitLines("a\r\nb"));
		}
	}
}
