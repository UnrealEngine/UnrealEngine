// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Reflection;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Perforce.Tests;

[TestClass]
public class PerforceTrackTests
{
	// A hand-picked block covering every kind of line seen so far
	const string Sample =
		"--- lapse .041s\n" +
		"--- usage 34+5us 0+0io 0+0net 23036k 0pf \n" +
		"--- memory cmd/proc 23mb/23mb\n" +
		"--- rpc msgs/size in+out 2+3/0mb+0mb himarks 64835/64836 snd/rcv .000s/.002s\n" +
		"--- filetotals (svr) send/recv files+bytes 0+0mb/0+0mb\n" +
		"--- db.group\n" +
		"---   pages in+out+cached 132+0+96\n" +
		"---   locks read/write 1/0 rows get+pos+scan put+del 0+240+480 0+0\n" +
		"---   total lock wait+held read/write 0ms+3ms/0ms+0ms\n" +
		"---   peek count 1 wait+held total/max 0ms+0ms/0ms+0ms\n" +
		"--- db.rev\n" +
		"---   pages in+out+cached 9+0+8\n" +
		"---   locks read/write 0/0 rows get+pos+scan put+del 0+1+2 0+0\n" +
		"--- lbr Compress\n" +
		"---   opens+closes+checkins+exists 1+1+0+0\n" +
		"---   reads+readbytes+writes+writebytes 2+15.9K+0+0\n";

	// The fixtures are copied next to the test assembly (see the project file)
	static string FixtureDirectory() => Path.Combine(AppContext.BaseDirectory, "TrackFixtures");

	[TestMethod]
	public void ParsesTopLevelLines()
	{
		Assert.IsTrue(PerforceTrack.TryParse(Sample, out PerforceTrack track));

		Assert.AreEqual(TimeSpan.FromSeconds(0.041), track.Lapse);

		Assert.IsNotNull(track.Usage);
		Assert.AreEqual(34, track.Usage.UserCpuMs);
		Assert.AreEqual(5, track.Usage.SystemCpuMs);
		Assert.AreEqual(39, track.Usage.TotalCpuMs);
		Assert.AreEqual(23036, track.Usage.MaxRssKb); // 'k' here is a unit, not a magnitude suffix
		Assert.IsFalse(track.Usage.TouchedDisk);

		Assert.AreEqual(23, track.Memory?.CommandMb);
		Assert.AreEqual(23, track.Memory?.ProcessMb);

		Assert.IsNotNull(track.Rpc);
		Assert.AreEqual(2, track.Rpc.MessagesIn);
		Assert.AreEqual(3, track.Rpc.MessagesOut);
		Assert.AreEqual(0, track.Rpc.SizeOutMb);
		Assert.AreEqual(64835, track.Rpc.HimarkForward);
		Assert.AreEqual(0.002, track.Rpc.ReceiveSeconds, 1e-9);

		Assert.AreEqual("svr", track.FileTotals?.Scope);
		Assert.AreEqual(0, track.FileTotals?.SendFiles);
	}

	[TestMethod]
	public void ParsesTablesAndLibraries()
	{
		Assert.IsTrue(PerforceTrack.TryParse(Sample, out PerforceTrack track));

		Assert.AreEqual(2, track.Tables.Count);
		PerforceTrackTable group = track.Tables["db.group"];
		Assert.AreEqual(132, group.PagesIn);
		Assert.AreEqual(96, group.PagesCached);
		Assert.AreEqual(1, group.ReadLocks);
		Assert.AreEqual(240, group.RowsPosition);
		Assert.AreEqual(480, group.RowsScanned);
		Assert.AreEqual(3, group.ReadHeldMs);
		Assert.AreEqual(1, group.PeekCount);

		PerforceTrackTable rev = track.Tables["db.rev"];
		Assert.AreEqual(2, rev.RowsScanned);
		Assert.IsNull(rev.PeekCount, "a line the server did not report must be null, not zero");

		Assert.AreEqual(482, track.TotalRowsScanned);
		Assert.AreEqual(141, track.TotalPagesIn);

		PerforceTrackLibrary compress = track.Libraries["Compress"];
		Assert.AreEqual(1, compress.GetCounterOrDefault("opens"));
		Assert.AreEqual(2, compress.GetCounterOrDefault("reads"));
		Assert.AreEqual(15.9 * 1024, compress.GetCounterOrDefault("readbytes"), 1e-6);
		Assert.AreEqual(0, compress.GetCounterOrDefault("digests"), "a counter this server did not report falls back to the default");
		Assert.IsFalse(compress.Counters.ContainsKey("digests"));
	}

	[TestMethod]
	public void FlatFieldMapExposesTheSameValues()
	{
		Assert.IsTrue(PerforceTrack.TryParse(Sample, out PerforceTrack track));

		Assert.IsTrue(track.TryGetField("lapse.seconds", out double lapse));
		Assert.AreEqual(0.041, lapse, 1e-9);
		Assert.IsTrue(track.TryGetField("usage.user_cpu_ms", out double user));
		Assert.AreEqual(34, user);
		Assert.IsTrue(track.TryGetField("rpc.size_out_mb", out double sizeOut));
		Assert.AreEqual(0, sizeOut);
		Assert.IsTrue(track.TryGetField("db.group.rows_scanned", out double scanned));
		Assert.AreEqual(480, scanned);
		Assert.IsTrue(track.TryGetField("lbr.Compress.reads", out double reads));
		Assert.AreEqual(2, reads);

		Assert.IsFalse(track.TryGetField("db.rev.peek_count", out _), "unreported values are absent from the map");
		Assert.IsFalse(track.TryGetField("no.such.key", out _));
	}

	[TestMethod]
	public void ParsesTriggerLines()
	{
		string text = String.Join('\n', "Trigger example-trigger .014s", "Trigger second-trigger 1.5s", Sample);
		Assert.IsTrue(PerforceTrack.TryParse(text, out PerforceTrack track));

		Assert.AreEqual(2, track.Triggers.Count);
		Assert.AreEqual("example-trigger", track.Triggers[0].Name);
		Assert.AreEqual(TimeSpan.FromSeconds(0.014), track.Triggers[0].Lapse);
		Assert.AreEqual("second-trigger", track.Triggers[1].Name);

		Assert.AreEqual(2, track.GetFieldOrDefault("triggers.count"));
		Assert.AreEqual(1.514, track.GetFieldOrDefault("triggers.total_lapse_seconds"), 1e-9);
		Assert.AreEqual(0.014, track.GetFieldOrDefault("trigger.example-trigger.lapse_seconds"), 1e-9);
		Assert.AreEqual(0, track.UnparsedLines.Count);
	}

	[TestMethod]
	public void NoTriggersMeansAnEmptyListNotAnError()
	{
		Assert.IsTrue(PerforceTrack.TryParse(Sample, out PerforceTrack track));
		Assert.AreEqual(0, track.Triggers.Count);
		Assert.AreEqual(0, track.GetFieldOrDefault("triggers.count"));
	}

	[TestMethod]
	public void LibraryLinesNewerServersAddAreCapturedGenerically()
	{
		// An edge reports an extra librarian line that the replica sample does not have
		string text = String.Join('\n', Sample, "---   digests+filesizes+modtimes+copies 0+4+0+1", "---   brandnew+counter 3+9");
		Assert.IsTrue(PerforceTrack.TryParse(text, out PerforceTrack track));

		PerforceTrackLibrary compress = track.Libraries["Compress"];
		Assert.AreEqual(4, compress.GetCounterOrDefault("filesizes"));
		Assert.AreEqual(1, compress.GetCounterOrDefault("copies"));
		Assert.AreEqual(9, compress.GetCounterOrDefault("counter"));
		Assert.AreEqual(9, track.GetFieldOrDefault("lbr.Compress.counter"));
		Assert.AreEqual(0, track.UnparsedLines.Count);
	}

	[TestMethod]
	public void UnknownLinesAreKeptNotLost()
	{
		string text = Sample + "--- somenewsection 1 2 3\n" + "---   unexpected detail line\n";
		Assert.IsTrue(PerforceTrack.TryParse(text, out PerforceTrack track));

		Assert.AreEqual(TimeSpan.FromSeconds(0.041), track.Lapse, "known lines still parse");
		CollectionAssert.Contains(track.UnparsedLines.ToList(), "somenewsection 1 2 3");
		Assert.AreEqual(text, track.RawText);
	}

	[TestMethod]
	public void ToleratesMissingPrefixAndWindowsLineEndings()
	{
		string text = "lapse 1.5s\r\nusage 10+20us 1+2io 3+4net 100k 7pf\r\n";
		Assert.IsTrue(PerforceTrack.TryParse(text, out PerforceTrack track));
		Assert.AreEqual(TimeSpan.FromSeconds(1.5), track.Lapse);
		Assert.AreEqual(7, track.Usage?.PageFaults);
		Assert.IsTrue(track.Usage?.TouchedDisk);
	}

	[TestMethod]
	public void EmptyOrUnrelatedTextDoesNotThrow()
	{
		Assert.IsFalse(PerforceTrack.TryParse("", out PerforceTrack empty));
		Assert.AreEqual("", empty.RawText);
		Assert.IsNull(empty.Lapse);

		Assert.IsFalse(PerforceTrack.TryParse("not track output at all", out PerforceTrack other));
		Assert.AreEqual(1, other.UnparsedLines.Count);
	}

	[TestMethod]
	public void MalformedNumbersFallBackToUnparsed()
	{
		Assert.IsFalse(PerforceTrack.TryParse("--- usage x+ys 0+0io 0+0net 1k 0pf\n", out PerforceTrack track));
		Assert.IsNull(track.Usage);
		Assert.AreEqual(1, track.UnparsedLines.Count);
	}

	[TestMethod]
	public void LooksLikeTrackChecksThePrefix()
	{
		Assert.IsTrue(PerforceTrack.LooksLikeTrack("--- lapse .1s"));
		Assert.IsTrue(PerforceTrack.LooksLikeTrack("Trigger example .014s"));
		Assert.IsFalse(PerforceTrack.LooksLikeTrack("lapse .1s"));
		Assert.IsFalse(PerforceTrack.LooksLikeTrack(""));
	}

	sealed class CapturingLogger : Microsoft.Extensions.Logging.ILogger
	{
		public System.Collections.Generic.List<string> Messages { get; } = [];
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(Microsoft.Extensions.Logging.LogLevel logLevel) => true;
		public void Log<TState>(Microsoft.Extensions.Logging.LogLevel logLevel, Microsoft.Extensions.Logging.EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
			=> Messages.Add(formatter(state, exception));
	}

	[TestMethod]
	public void DroppedTextThatIsNotTrackOutputIsLoggedOnce()
	{
		MethodInfo? create = typeof(PerforceTrackCollector).GetMethod("CreateDiscard", BindingFlags.NonPublic | BindingFlags.Static);
		Assert.IsNotNull(create, "CreateDiscard was renamed or its signature changed; update this test");

		CapturingLogger logger = new();
		IPerforceTrackSink sink = (IPerforceTrackSink)create.Invoke(null, ["edit", logger])!;

		sink.AddTrackText("--- lapse .1s");
		sink.AddTrackText("Trigger example .01s");
		Assert.AreEqual(0, logger.Messages.Count, "track output is dropped quietly");

		sink.AddTrackText("some text the command printed");
		sink.AddTrackText("more of it");
		Assert.AreEqual(1, logger.Messages.Count, "other text is reported, once per command");
		StringAssert.Contains(logger.Messages[0], "'edit'", StringComparison.Ordinal);
	}

	/// <summary>
	/// Every captured server response (see TrackFixtures) must parse completely: no line may be left over. If a future
	/// server adds a line this fails and shows the line, which is the cue to extend the parser.
	/// </summary>
	[TestMethod]
	public void CapturedServerOutputParsesCompletely()
	{
		string[] files = Directory.GetFiles(FixtureDirectory(), "*.txt");
		Assert.IsTrue(files.Length > 0, "no fixtures found in " + FixtureDirectory());

		foreach (string file in files)
		{
			Assert.IsTrue(PerforceTrack.TryParse(File.ReadAllText(file), out PerforceTrack track), file);
			Assert.IsNotNull(track.Lapse, file);
			Assert.AreEqual(0, track.UnparsedLines.Count, $"{Path.GetFileName(file)} left lines: {String.Join(" | ", track.UnparsedLines)}");
		}
	}

	[TestMethod]
	[DataRow("--- lapse NaN\n")]
	[DataRow("--- lapse Infinity\n")]
	[DataRow("--- lapse 1e300s\n")]
	[DataRow("Trigger example NaNs\n--- lapse .1s\n")]
	[DataRow("Trigger example 1e300s\n--- lapse .1s\n")]
	public void ImplausibleNumbersAreLeftUnparsedInsteadOfThrowing(string text)
	{
		// Text from a server must never make the parser throw, however odd the numbers are
		bool parsed = PerforceTrack.TryParse(text, out PerforceTrack track);
		Assert.IsTrue(parsed || track.UnparsedLines.Count > 0, "text that is not understood is reported, not dropped");

		Assert.AreEqual(0, track.Triggers.Count);
		if (!text.Contains(".1s", StringComparison.Ordinal))
		{
			Assert.IsNull(track.Lapse);
		}
	}

	[TestMethod]
	public void ARepeatedSectionReplacesTheEarlierOneInFieldsToo()
	{
		const string Text =
			"--- db.rev\n" +
			"---   pages in+out+cached 9+0+8\n" +
			"--- db.rev\n" +
			"---   locks read/write 0/0 rows get+pos+scan put+del 0+1+2 0+0\n";

		Assert.IsTrue(PerforceTrack.TryParse(Text, out PerforceTrack track));

		Assert.IsNull(track.Tables["db.rev"].PagesIn, "the later section has no page counts");
		Assert.IsFalse(track.Fields.ContainsKey("db.rev.pages_in"), "values only the earlier section reported must not survive in Fields");
		Assert.AreEqual(2.0, track.Fields["db.rev.rows_scanned"]);
	}

	[TestMethod]
	public void CountersTooLargeToBeRealAreLeftUnparsed()
	{
		const string Text =
			"--- db.rev\n" +
			"---   pages in+out+cached 99999999999999999999+0+0\n";

		Assert.IsTrue(PerforceTrack.TryParse(Text, out PerforceTrack track));

		Assert.IsNull(track.Tables["db.rev"].PagesIn);
		Assert.IsFalse(track.Fields.ContainsKey("db.rev.pages_in"), "typed values and Fields must agree");
		Assert.AreEqual(1, track.UnparsedLines.Count);
	}

	[TestMethod]
	public void AnnotateIsNotTreatedAsAPlainTextCommand()
	{
		// annotate returns structured records, so it must not be refused on a native connection that has a track handler
		MethodInfo? method = typeof(PerforceTrackCollector).GetMethod("ReturnsPlainText", BindingFlags.NonPublic | BindingFlags.Static);
		Assert.IsNotNull(method, "ReturnsPlainText was renamed or its signature changed; update this test");

		Assert.IsFalse((bool)method.Invoke(null, ["annotate", Array.Empty<string>()])!);
		Assert.IsFalse((bool)method.Invoke(null, ["diff2", Array.Empty<string>()])!, "diff2 returns one record per file pair, tagged");
		Assert.IsTrue((bool)method.Invoke(null, ["diff", Array.Empty<string>()])!);
	}

	[TestMethod]
	public void IndentedLinesOfAnUnknownSectionAreNotReadAsTopLevelValues()
	{
		const string Text =
			"--- somenewsection 1 2 3\n" +
			"---   lapse 99s\n" +
			"--- lapse .1s\n";

		Assert.IsTrue(PerforceTrack.TryParse(Text, out PerforceTrack track));

		Assert.AreEqual(TimeSpan.FromSeconds(0.1), track.Lapse, "the child line must not overwrite the real value");
		CollectionAssert.Contains(track.UnparsedLines.Select(x => x.Trim()).ToList(), "lapse 99s");
	}

	[TestMethod]
	public void AFileTotalsLineWithoutAScopeStillGetsFieldsEntries()
	{
		const string Text =
			"--- filetotals (svr) send/recv files+bytes 1+2mb/3+4mb\n" +
			"--- filetotals send/recv files+bytes 5+6mb/7+8mb\n";

		Assert.IsTrue(PerforceTrack.TryParse(Text, out PerforceTrack track));

		Assert.AreEqual(5, track.FileTotalsByScope[String.Empty].SendFiles);
		Assert.AreEqual(5.0, track.Fields["filetotals.unscoped.send_files"], "Fields agrees with the typed values for every scope");
		Assert.AreEqual(1.0, track.Fields["filetotals.send_files"], "the unscoped entries still describe the first scope");
	}

	[TestMethod]
	public void EveryFileTotalsScopeIsKept()
	{
		const string Text =
			"--- filetotals (svr) send/recv files+bytes 1+2mb/3+4mb\n" +
			"--- filetotals (client) send/recv files+bytes 5+6mb/7+8mb\n";

		Assert.IsTrue(PerforceTrack.TryParse(Text, out PerforceTrack track));

		Assert.AreEqual("svr", track.FileTotals?.Scope, "the first scope is the unscoped view");
		Assert.AreEqual(2, track.FileTotalsByScope.Count);
		Assert.AreEqual(5, track.FileTotalsByScope["client"].SendFiles);
		Assert.AreEqual(1.0, track.Fields["filetotals.send_files"], "unscoped entries describe the first scope");
		Assert.AreEqual(1.0, track.Fields["filetotals.svr.send_files"]);
		Assert.AreEqual(5.0, track.Fields["filetotals.client.send_files"]);
	}

	[TestMethod]
	public void ATriggerThatRanTwiceAddsUp()
	{
		const string Text =
			"Trigger example .5s\n" +
			"Trigger example .25s\n" +
			"--- lapse 1s\n";

		Assert.IsTrue(PerforceTrack.TryParse(Text, out PerforceTrack track));

		Assert.AreEqual(2, track.Triggers.Count);
		Assert.AreEqual(0.75, track.Fields["trigger.example.lapse_seconds"]);
		Assert.AreEqual(track.Fields["trigger.example.lapse_seconds"], track.Fields["triggers.total_lapse_seconds"], "per-trigger values agree with the total");
	}

	[TestMethod]
	public void MaximumLockTimesAreParsed()
	{
		const string Text =
			"--- db.rev\n" +
			"---   total lock wait+held read/write 0ms+3ms/0ms+0ms\n" +
			"---   max lock wait+held read/write 1ms+7ms/2ms+9ms\n";

		Assert.IsTrue(PerforceTrack.TryParse(Text, out PerforceTrack track));

		PerforceTrackTable table = track.Tables["db.rev"];
		Assert.AreEqual(3, table.ReadHeldMs);
		Assert.AreEqual(1, table.MaxReadWaitMs);
		Assert.AreEqual(7, table.MaxReadHeldMs);
		Assert.AreEqual(2, table.MaxWriteWaitMs);
		Assert.AreEqual(9, table.MaxWriteHeldMs);
		Assert.AreEqual(9.0, track.Fields["db.rev.max_write_held_ms"]);
		Assert.AreEqual(0, track.UnparsedLines.Count, "the line is understood, not left over");
	}

	[TestMethod]
	public void ATotalLineThatIsNotTheLockTotalsIsLeftUnparsed()
	{
		const string Text =
			"--- db.rev\n" +
			"---   total foo wait+held read/write 5ms+6ms/7ms+8ms\n";

		Assert.IsTrue(PerforceTrack.TryParse(Text, out PerforceTrack track));

		Assert.IsNull(track.Tables["db.rev"].ReadWaitMs, "it must not be read as the lock totals");
		Assert.AreEqual(1, track.UnparsedLines.Count);
	}
}
