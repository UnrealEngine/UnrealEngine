// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;

namespace EpicGames.Perforce;

/// <summary>
/// Server-side performance numbers for a single command, parsed from the text that a Perforce server returns when
/// 'p4 -Ztrack' is in effect.
///
/// The numbers describe what the server (the edge, commit or replica that serviced the command) spent on the command;
/// they are not a measurement of the client. The server only emits them when the command has finished, so they are
/// retrospective.
///
/// The text format is line oriented and is not versioned, so parsing is tolerant: every recognised line fills a typed
/// property, anything else is preserved in <see cref="UnparsedLines"/> and the original text is always available in
/// <see cref="RawText"/>. A section a command did not report is null / absent, never zero.
/// </summary>
public sealed class PerforceTrack
{
	/// <summary>
	/// The original track text, exactly as the server returned it
	/// </summary>
	public string RawText { get; }

	/// <summary>
	/// The p4 command that produced this data, such as "sync" or "changes", when the connection knows it. Only the command
	/// name is recorded; arguments (which can contain paths and names) are deliberately not kept. Null when the text was
	/// parsed on its own with <see cref="TryParse"/>.
	/// </summary>
	public string? Command { get; internal set; }

	/// <summary>
	/// Wall clock time the server spent on the command ("lapse")
	/// </summary>
	public TimeSpan? Lapse { get; private set; }

	/// <summary>
	/// CPU, disk and network usage of the server process ("usage")
	/// </summary>
	public PerforceTrackUsage? Usage { get; private set; }

	/// <summary>
	/// Server memory use ("memory")
	/// </summary>
	public PerforceTrackMemory? Memory { get; private set; }

	/// <summary>
	/// Messages, bytes and time spent sending and receiving over the connection to the client ("rpc")
	/// </summary>
	public PerforceTrackRpc? Rpc { get; private set; }

	/// <summary>
	/// Files and bytes sent to or received from the client by the server ("filetotals"). If the server reports more than one scope
	/// this is the first one; see <see cref="FileTotalsByScope"/> for all of them.
	/// </summary>
	public PerforceTrackFileTotals? FileTotals { get; private set; }

	/// <summary>
	/// Every "filetotals" line the server reported, by scope (for example "svr"). Each scope also has its own entries in <see cref="Fields"/>,
	/// such as "filetotals.svr.send_files" (a line without a scope is stored under the empty key and as "filetotals.unscoped.send_files").
	/// </summary>
	public IReadOnlyDictionary<string, PerforceTrackFileTotals> FileTotalsByScope => _fileTotals;

	/// <summary>
	/// Per database table statistics, keyed by table name including its prefix (for example "db.rev")
	/// </summary>
	public IReadOnlyDictionary<string, PerforceTrackTable> Tables => _tables;

	/// <summary>
	/// Per librarian statistics, keyed by the name given after "lbr" (for example "Compress")
	/// </summary>
	public IReadOnlyDictionary<string, PerforceTrackLibrary> Libraries => _libraries;

	/// <summary>
	/// Triggers that ran as part of the command, with how long each took. A trigger that rejects the command shows up
	/// here as well as in the error response, which carries the trigger's own output.
	/// </summary>
	public IReadOnlyList<PerforceTrackTrigger> Triggers => _triggers;

	/// <summary>
	/// Lines that were present but not understood. Kept so new server versions never lose data silently.
	/// </summary>
	public IReadOnlyList<string> UnparsedLines => _unparsedLines;

	/// <summary>
	/// All numeric values as a flat map, for code that wants to look a value up by name instead of walking the object
	/// model. Keys are dot separated, for example "lapse.seconds", "usage.user_cpu_ms", "rpc.size_out_mb" or
	/// "db.rev.rows_scanned". The leading part is the table name in lower case; librarian and trigger names keep the case the
	/// server used ("lbr.Compress.readbytes", "trigger.&lt;name&gt;.lapse_seconds"), and counter names the server reports are lower case.
	/// Time values are in the unit named in the key; only values the server reported are present. If a table, librarian or
	/// trigger appears more than once in the same output, values from the later occurrence replace those from the earlier one. A trigger that ran more than once is the exception: its time adds up, so "trigger.&lt;name&gt;.lapse_seconds" agrees with "triggers.total_lapse_seconds".
	/// </summary>
	public IReadOnlyDictionary<string, double> Fields => _fields;

	/// <summary>
	/// Total rows scanned across every table. A large value relative to the rows returned usually means the command
	/// made the server do a lot of filtering work.
	/// </summary>
	public long TotalRowsScanned
	{
		get
		{
			long total = 0;
			foreach (PerforceTrackTable table in _tables.Values)
			{
				total += table.RowsScanned ?? 0;
			}
			return total;
		}
	}

	/// <summary>
	/// Total pages read from disk across every table
	/// </summary>
	public long TotalPagesIn
	{
		get
		{
			long total = 0;
			foreach (PerforceTrackTable table in _tables.Values)
			{
				total += table.PagesIn ?? 0;
			}
			return total;
		}
	}

	readonly Dictionary<string, PerforceTrackFileTotals> _fileTotals = new(StringComparer.Ordinal);
	readonly Dictionary<string, PerforceTrackTable> _tables = new(StringComparer.Ordinal);
	readonly Dictionary<string, PerforceTrackLibrary> _libraries = new(StringComparer.Ordinal);
	readonly List<string> _unparsedLines = [];
	readonly List<PerforceTrackTrigger> _triggers = [];
	double _triggerTotalSeconds;
	readonly Dictionary<string, double> _fields = new(StringComparer.Ordinal);

	PerforceTrack(string rawText)
	{
		RawText = rawText;
	}

	/// <summary>
	/// Looks up a value in <see cref="Fields"/>
	/// </summary>
	/// <param name="key">Key to look up, such as "rpc.size_out_mb"</param>
	/// <param name="value">Receives the value on success</param>
	/// <returns>True if the server reported the value</returns>
	public bool TryGetField(string key, out double value) => _fields.TryGetValue(key, out value);

	/// <summary>
	/// Looks up a value in <see cref="Fields"/>, returning a default when the server did not report it. Server versions
	/// and server roles (commit, edge, replica) report different sets of values, so absence is normal; use
	/// <see cref="TryGetField"/> when the difference between zero and not-reported matters.
	/// </summary>
	/// <param name="key">Key to look up, such as "rpc.size_out_mb"</param>
	/// <param name="defaultValue">Value to return when the key is absent</param>
	/// <returns>The reported value, or the default</returns>
	public double GetFieldOrDefault(string key, double defaultValue = 0.0) => _fields.TryGetValue(key, out double value) ? value : defaultValue;

	/// <summary>
	/// Returns true if this text looks like track output, without parsing it: the performance block, whose lines start with
	/// "--- ", or a trigger timing line ("Trigger &lt;name&gt; &lt;lapse&gt;").
	/// </summary>
	/// <param name="text">Text to check</param>
	/// <returns>True if the text starts like track output</returns>
	public static bool LooksLikeTrack(string text) => text.StartsWith("--- ", StringComparison.Ordinal) || text.StartsWith("Trigger ", StringComparison.Ordinal);

	/// <summary>
	/// Parses a block of track text. Never throws for unexpected content.
	/// </summary>
	/// <param name="text">The text returned by the server, with or without the leading "--- " on each line</param>
	/// <param name="track">Receives the parsed result. Always set; <see cref="RawText"/> is populated even on failure.</param>
	/// <returns>True if at least one line was understood</returns>
	public static bool TryParse(string text, out PerforceTrack track)
	{
		track = new PerforceTrack(text);
		return track.Parse();
	}

	bool Parse()
	{
		bool any = false;
		object? section = null;

		foreach (string rawLine in RawText.Split('\n'))
		{
			string line = rawLine.TrimEnd('\r');
			if (line.Length == 0)
			{
				continue;
			}

			// Strip the "--- " marker; what is left is indented by two spaces for lines belonging to a section
			if (line.StartsWith("--- ", StringComparison.Ordinal))
			{
				line = line.Substring(4);
			}
			else if (line.StartsWith("---", StringComparison.Ordinal))
			{
				line = line.Substring(3);
			}

			bool indented = line.StartsWith(' ');
			string[] tokens = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
			if (tokens.Length == 0)
			{
				continue;
			}

			bool understood;
			if (indented && section != null)
			{
				understood = section switch
				{
					PerforceTrackTable table => ParseTableLine(table, tokens),
					PerforceTrackLibrary library => ParseLibraryLine(library, tokens),
					_ => false,
				};
			}
			else if (indented)
			{
				// A child of a section this parser does not know. Read as a top-level line it could be mistaken for a real value.
				understood = false;
			}
			else
			{
				section = null;
				understood = ParseTopLevelLine(tokens, ref section);
			}

			if (understood)
			{
				any = true;
			}
			else
			{
				_unparsedLines.Add(line.TrimEnd());
			}
		}
		return any;
	}

	bool ParseTopLevelLine(string[] tokens, ref object? section)
	{
		switch (tokens[0])
		{
			case "lapse" when tokens.Length >= 2 && TryParseSeconds(tokens[1], out double lapse) && TryGetTimeSpan(lapse, out TimeSpan lapseSpan):
				Lapse = lapseSpan;
				_fields["lapse.seconds"] = lapse;
				return true;

			case "usage" when tokens.Length >= 6:
				return ParseUsage(tokens);

			case "memory" when tokens.Length >= 3:
				return ParseMemory(tokens);

			case "rpc" when tokens.Length >= 8:
				return ParseRpc(tokens);

			case "filetotals" when tokens.Length >= 3:
				return ParseFileTotals(tokens);

			case "Trigger" when tokens.Length >= 3 && TryParseSeconds(tokens[^1], out double triggerSeconds) && TryGetTimeSpan(triggerSeconds, out TimeSpan triggerLapse):
				// "Trigger <name> <lapse>" is sent as plain text ahead of the command result, without the "--- " marker
				string triggerName = String.Join(" ", tokens, 1, tokens.Length - 2);
				_triggers.Add(new PerforceTrackTrigger(triggerName, triggerLapse));
				string triggerKey = $"trigger.{triggerName}.lapse_seconds";
				_fields[triggerKey] = _fields.GetValueOrDefault(triggerKey) + triggerSeconds;
				_fields["triggers.count"] = _triggers.Count;
				_triggerTotalSeconds += triggerSeconds;
				_fields["triggers.total_lapse_seconds"] = _triggerTotalSeconds;
				return true;

			case "lbr" when tokens.Length >= 2:
				PerforceTrackLibrary library = new(tokens[1]);
				if (_libraries.ContainsKey(library.Name))
				{
					RemoveFields("lbr." + library.Name + ".");
				}
				_libraries[library.Name] = library;
				section = library;
				return true;

			default:
				if (tokens.Length == 1 && IsTableName(tokens[0]))
				{
					PerforceTrackTable table = new(tokens[0]);
					if (_tables.ContainsKey(table.Name))
					{
						RemoveFields(CultureInfo.InvariantCulture.TextInfo.ToLower(table.Name) + ".");
					}
					_tables[table.Name] = table;
					section = table;
					return true;
				}
				return false;
		}
	}

	void RemoveFields(string prefix)
	{
		foreach (string key in _fields.Keys.Where(x => x.StartsWith(prefix, StringComparison.Ordinal)).ToList())
		{
			_fields.Remove(key);
		}
	}

	static bool IsTableName(string token) => token.StartsWith("db.", StringComparison.Ordinal) || token.StartsWith("rdb.", StringComparison.Ordinal);

	// usage 34+5us 0+0io 0+0net 23036k 0pf
	bool ParseUsage(string[] tokens)
	{
		if (!TryParsePair(tokens[1], "us", out double userMs, out double systemMs)
			|| !TryParsePair(tokens[2], "io", out double ioIn, out double ioOut)
			|| !TryParsePair(tokens[3], "net", out double netIn, out double netOut)
			|| !TryParseNumber(StripSuffix(tokens[4], "k"), out double rssKb)
			|| !TryParseNumber(StripSuffix(tokens[5], "pf"), out double pageFaults))
		{
			return false;
		}

		Usage = new PerforceTrackUsage((long)userMs, (long)systemMs, (long)ioIn, (long)ioOut, (long)netIn, (long)netOut, (long)rssKb, (long)pageFaults);
		_fields["usage.user_cpu_ms"] = userMs;
		_fields["usage.system_cpu_ms"] = systemMs;
		_fields["usage.disk_in"] = ioIn;
		_fields["usage.disk_out"] = ioOut;
		_fields["usage.net_in"] = netIn;
		_fields["usage.net_out"] = netOut;
		_fields["usage.max_rss_kb"] = rssKb;
		_fields["usage.page_faults"] = pageFaults;
		return true;
	}

	// memory cmd/proc 23mb/23mb
	bool ParseMemory(string[] tokens)
	{
		string[] parts = tokens[2].Split('/');
		if (parts.Length != 2 || !TryParseNumber(StripSuffix(parts[0], "mb"), out double cmd) || !TryParseNumber(StripSuffix(parts[1], "mb"), out double proc))
		{
			return false;
		}

		Memory = new PerforceTrackMemory((long)cmd, (long)proc);
		_fields["memory.command_mb"] = cmd;
		_fields["memory.process_mb"] = proc;
		return true;
	}

	// rpc msgs/size in+out 2+3/0mb+0mb himarks 64835/64836 snd/rcv .000s/.002s
	bool ParseRpc(string[] tokens)
	{
		string[] msgs = tokens[3].Split('/');
		string[] himarks = tokens[5].Split('/');
		string[] times = tokens[7].Split('/');
		if (msgs.Length != 2 || himarks.Length != 2 || times.Length != 2
			|| !TryParsePair(msgs[0], "", out double msgsIn, out double msgsOut)
			|| !TryParsePair(msgs[1], "mb", out double sizeIn, out double sizeOut, true)
			|| !TryParseNumber(himarks[0], out double himarkFwd)
			|| !TryParseNumber(himarks[1], out double himarkRev)
			|| !TryParseSeconds(times[0], out double send)
			|| !TryParseSeconds(times[1], out double receive))
		{
			return false;
		}

		Rpc = new PerforceTrackRpc((long)msgsIn, (long)msgsOut, (long)sizeIn, (long)sizeOut, (long)himarkFwd, (long)himarkRev, send, receive);
		_fields["rpc.msgs_in"] = msgsIn;
		_fields["rpc.msgs_out"] = msgsOut;
		_fields["rpc.size_in_mb"] = sizeIn;
		_fields["rpc.size_out_mb"] = sizeOut;
		_fields["rpc.himark_fwd"] = himarkFwd;
		_fields["rpc.himark_rev"] = himarkRev;
		_fields["rpc.send_seconds"] = send;
		_fields["rpc.receive_seconds"] = receive;
		return true;
	}

	// filetotals (svr) send/recv files+bytes 0+0mb/0+0mb
	bool ParseFileTotals(string[] tokens)
	{
		string scope = tokens[1].StartsWith('(') ? tokens[1].Trim('(', ')') : String.Empty;
		string values = tokens[^1];
		string[] halves = values.Split('/');
		if (halves.Length != 2
			|| !TryParsePair(halves[0], "mb", out double sendFiles, out double sendMb, true)
			|| !TryParsePair(halves[1], "mb", out double receiveFiles, out double receiveMb, true))
		{
			return false;
		}

		PerforceTrackFileTotals totals = new(scope, (long)sendFiles, (long)sendMb, (long)receiveFiles, (long)receiveMb);
		_fileTotals[scope] = totals;

		// Every scope gets its own entries, and the first one is also what the unscoped entries and FileTotals describe
		SetFileTotalsFields("filetotals." + (scope.Length > 0 ? scope : "unscoped"), sendFiles, sendMb, receiveFiles, receiveMb);
		if (FileTotals == null || FileTotals.Scope == scope)
		{
			FileTotals = totals;
			SetFileTotalsFields("filetotals", sendFiles, sendMb, receiveFiles, receiveMb);
		}
		return true;
	}

	void SetFileTotalsFields(string prefix, double sendFiles, double sendMb, double receiveFiles, double receiveMb)
	{
		_fields[prefix + ".send_files"] = sendFiles;
		_fields[prefix + ".send_mb"] = sendMb;
		_fields[prefix + ".receive_files"] = receiveFiles;
		_fields[prefix + ".receive_mb"] = receiveMb;
	}

	bool ParseTableLine(PerforceTrackTable table, string[] tokens)
	{
		string prefix = CultureInfo.InvariantCulture.TextInfo.ToLower(table.Name);
		switch (tokens[0])
		{
			// pages in+out+cached 3+0+2
			case "pages" when tokens.Length >= 3 && TryParseTriple(tokens[2], out double pagesIn, out double pagesOut, out double pagesCached):
				table.PagesIn = (long)pagesIn;
				table.PagesOut = (long)pagesOut;
				table.PagesCached = (long)pagesCached;
				_fields[$"{prefix}.pages_in"] = pagesIn;
				_fields[$"{prefix}.pages_out"] = pagesOut;
				_fields[$"{prefix}.pages_cached"] = pagesCached;
				return true;

			// locks read/write 1/0 rows get+pos+scan put+del 0+2419+4840 0+0
			case "locks" when tokens.Length >= 8:
				string[] locks = tokens[2].Split('/');
				if (locks.Length == 2
					&& TryParseNumber(locks[0], out double readLocks)
					&& TryParseNumber(locks[1], out double writeLocks)
					&& TryParseTriple(tokens[6], out double get, out double pos, out double scan)
					&& TryParsePair(tokens[7], "", out double put, out double del))
				{
					table.ReadLocks = (long)readLocks;
					table.WriteLocks = (long)writeLocks;
					table.RowsGet = (long)get;
					table.RowsPosition = (long)pos;
					table.RowsScanned = (long)scan;
					table.RowsPut = (long)put;
					table.RowsDeleted = (long)del;
					_fields[$"{prefix}.read_locks"] = readLocks;
					_fields[$"{prefix}.write_locks"] = writeLocks;
					_fields[$"{prefix}.rows_get"] = get;
					_fields[$"{prefix}.rows_position"] = pos;
					_fields[$"{prefix}.rows_scanned"] = scan;
					_fields[$"{prefix}.rows_put"] = put;
					_fields[$"{prefix}.rows_deleted"] = del;
					return true;
				}
				return false;

			// peek count 1 wait+held total/max 0ms+0ms/0ms+0ms
			case "peek" when tokens.Length >= 6 && TryParseNumber(tokens[2], out double peekCount) && TryParseLockTimes(tokens[5], out double totalWait, out double totalHeld, out double maxWait, out double maxHeld):
				table.PeekCount = (long)peekCount;
				table.PeekTotalWaitMs = (long)totalWait;
				table.PeekTotalHeldMs = (long)totalHeld;
				table.PeekMaxWaitMs = (long)maxWait;
				table.PeekMaxHeldMs = (long)maxHeld;
				_fields[$"{prefix}.peek_count"] = peekCount;
				_fields[$"{prefix}.peek_total_wait_ms"] = totalWait;
				_fields[$"{prefix}.peek_total_held_ms"] = totalHeld;
				_fields[$"{prefix}.peek_max_wait_ms"] = maxWait;
				_fields[$"{prefix}.peek_max_held_ms"] = maxHeld;
				return true;

			// total lock wait+held read/write 0ms+3ms/0ms+0ms
			case "total" when tokens.Length >= 5 && tokens[1] == "lock" && TryParseLockTimes(tokens[4], out double readWait, out double readHeld, out double writeWait, out double writeHeld):
				table.ReadWaitMs = (long)readWait;
				table.ReadHeldMs = (long)readHeld;
				table.WriteWaitMs = (long)writeWait;
				table.WriteHeldMs = (long)writeHeld;
				_fields[$"{prefix}.read_wait_ms"] = readWait;
				_fields[$"{prefix}.read_held_ms"] = readHeld;
				_fields[$"{prefix}.write_wait_ms"] = writeWait;
				_fields[$"{prefix}.write_held_ms"] = writeHeld;
				return true;

			// max lock wait+held read/write 0ms+3ms/0ms+0ms
			case "max" when tokens.Length >= 5 && tokens[1] == "lock" && TryParseLockTimes(tokens[4], out double maxReadWait, out double maxReadHeld, out double maxWriteWait, out double maxWriteHeld):
				table.MaxReadWaitMs = (long)maxReadWait;
				table.MaxReadHeldMs = (long)maxReadHeld;
				table.MaxWriteWaitMs = (long)maxWriteWait;
				table.MaxWriteHeldMs = (long)maxWriteHeld;
				_fields[$"{prefix}.max_read_wait_ms"] = maxReadWait;
				_fields[$"{prefix}.max_read_held_ms"] = maxReadHeld;
				_fields[$"{prefix}.max_write_wait_ms"] = maxWriteWait;
				_fields[$"{prefix}.max_write_held_ms"] = maxWriteHeld;
				return true;

			default:
				return TryParseCounters(tokens, prefix, table.CountersInternal);
		}
	}

	// Librarian lines are "<a+b+c> <1+2+3>" pairs, and the set of names differs between server versions and roles
	// (an edge reports more than a replica), so they are read generically rather than into fixed properties.
	bool ParseLibraryLine(PerforceTrackLibrary library, string[] tokens) => TryParseCounters(tokens, "lbr." + library.Name, library.CountersInternal);

	/// <summary>
	/// Reads a line of the form "name1+name2+name3 1+2+3" into named counters. Used for sections whose set of values
	/// is not fixed, so that a value a newer server adds is captured instead of dropped.
	/// </summary>
	bool TryParseCounters(string[] tokens, string prefix, Dictionary<string, double> counters)
	{
		if (tokens.Length != 2)
		{
			return false;
		}

		string[] names = tokens[0].Split('+');
		string[] values = tokens[1].Split('+');
		if (names.Length != values.Length || names.Length < 2)
		{
			return false;
		}

		double[] parsed = new double[values.Length];
		for (int idx = 0; idx < names.Length; idx++)
		{
			if (names[idx].Length == 0 || !names[idx].All(c => Char.IsLetter(c) || c == '_') || !TryParseNumber(TrimUnit(values[idx]), out parsed[idx]))
			{
				return false;
			}
		}

		for (int idx = 0; idx < names.Length; idx++)
		{
			string name = CultureInfo.InvariantCulture.TextInfo.ToLower(names[idx]);
			counters[name] = parsed[idx];
			_fields[$"{prefix}.{name}"] = parsed[idx];
		}
		return true;
	}

	#region Number parsing

	// Drops a trailing lower case unit such as "ms" or "mb", leaving K/M/G magnitude suffixes alone
	static string TrimUnit(string text)
	{
		int end = text.Length;
		while (end > 0 && Char.IsLower(text[end - 1]))
		{
			end--;
		}
		return text.Substring(0, end);
	}

	static string StripSuffix(string text, string suffix) => text.EndsWith(suffix, StringComparison.Ordinal) ? text.Substring(0, text.Length - suffix.Length) : text;

	// 2^53, the largest range in which a double holds whole numbers exactly and a few of them can be added in a long without wrapping
	const double MaxCounterValue = 9007199254740992.0;

	/// <summary>
	/// Parses a number with an optional K/M/G magnitude suffix. Perforce rounds these for display, so values like
	/// "15.9K" are approximate; the multiplier is 1024.
	/// </summary>
	static bool TryParseNumber(string text, out double value)
	{
		value = 0.0;
		if (text.Length == 0)
		{
			return false;
		}

		double scale = 1.0;
		char last = text[^1];
		if (last == 'K')
		{
			scale = 1024.0;
		}
		else if (last == 'M')
		{
			scale = 1024.0 * 1024.0;
		}
		else if (last == 'G')
		{
			scale = 1024.0 * 1024.0 * 1024.0;
		}

		if (scale != 1.0)
		{
			text = text.Substring(0, text.Length - 1);
		}

		if (Double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out value) && Double.IsFinite(value))
		{
			value *= scale;
			return Math.Abs(value) <= MaxCounterValue;
		}
		return false;
	}

	static bool TryParseSeconds(string text, out double seconds) => TryParseNumber(StripSuffix(text, "s"), out seconds);

	// TimeSpan.FromSeconds throws for NaN and for values outside its range, which text from a server must never cause
	static bool TryGetTimeSpan(double seconds, out TimeSpan value)
	{
		if (Double.IsFinite(seconds) && Math.Abs(seconds) < TimeSpan.MaxValue.TotalSeconds)
		{
			value = TimeSpan.FromSeconds(seconds);
			return true;
		}
		value = TimeSpan.Zero;
		return false;
	}

	// "34+5us": two numbers joined by '+', with the unit suffix only on the second
	static bool TryParsePair(string text, string suffix, out double first, out double second, bool suffixOnFirstToo = false)
	{
		first = 0.0;
		second = 0.0;
		string[] parts = StripSuffix(text, suffix).Split('+');
		if (parts.Length != 2)
		{
			return false;
		}
		string firstText = suffixOnFirstToo ? StripSuffix(parts[0], suffix) : parts[0];
		return TryParseNumber(firstText, out first) && TryParseNumber(parts[1], out second);
	}

	static bool TryParseTriple(string text, out double first, out double second, out double third)
	{
		first = second = third = 0.0;
		string[] parts = text.Split('+');
		return parts.Length == 3 && TryParseNumber(parts[0], out first) && TryParseNumber(parts[1], out second) && TryParseNumber(parts[2], out third);
	}

	// "0ms+3ms/0ms+0ms": four millisecond values, in two groups
	static bool TryParseLockTimes(string text, out double a, out double b, out double c, out double d)
	{
		a = b = c = d = 0.0;
		string[] halves = text.Split('/');
		return halves.Length == 2
			&& TryParseMillis(halves[0], out a, out b)
			&& TryParseMillis(halves[1], out c, out d);
	}

	static bool TryParseMillis(string text, out double first, out double second)
	{
		first = second = 0.0;
		string[] parts = text.Split('+');
		return parts.Length == 2 && TryParseNumber(StripSuffix(parts[0], "ms"), out first) && TryParseNumber(StripSuffix(parts[1], "ms"), out second);
	}

	#endregion
}

/// <summary>
/// CPU, disk and network figures for the server process that ran the command ("usage")
/// </summary>
/// <param name="UserCpuMs">User mode CPU time, in milliseconds</param>
/// <param name="SystemCpuMs">Kernel mode CPU time, in milliseconds</param>
/// <param name="DiskIn">Disk blocks read</param>
/// <param name="DiskOut">Disk blocks written</param>
/// <param name="NetIn">Network blocks received</param>
/// <param name="NetOut">Network blocks sent</param>
/// <param name="MaxRssKb">Peak resident memory, in kilobytes</param>
/// <param name="PageFaults">Page faults</param>
public sealed record PerforceTrackUsage(long UserCpuMs, long SystemCpuMs, long DiskIn, long DiskOut, long NetIn, long NetOut, long MaxRssKb, long PageFaults)
{
	/// <summary>
	/// User plus system CPU time, in milliseconds
	/// </summary>
	public long TotalCpuMs => UserCpuMs + SystemCpuMs;

	/// <summary>
	/// True if the command needed to read or write disk blocks rather than being served entirely from memory
	/// </summary>
	public bool TouchedDisk => DiskIn > 0 || DiskOut > 0;
}

/// <summary>
/// Memory use of the server for the command ("memory"), in megabytes
/// </summary>
/// <param name="CommandMb">Memory attributed to the command</param>
/// <param name="ProcessMb">Memory of the server process</param>
public sealed record PerforceTrackMemory(long CommandMb, long ProcessMb);

/// <summary>
/// Traffic between the server and the client ("rpc"). Sizes are whole megabytes, so anything under a megabyte
/// appears as zero.
/// </summary>
/// <param name="MessagesIn">RPC messages received by the server</param>
/// <param name="MessagesOut">RPC messages sent by the server</param>
/// <param name="SizeInMb">Megabytes received by the server</param>
/// <param name="SizeOutMb">Megabytes sent by the server. This is the number to look at for how much data a command returned.</param>
/// <param name="HimarkForward">Peak forward buffer mark</param>
/// <param name="HimarkReverse">Peak reverse buffer mark</param>
/// <param name="SendSeconds">Time the server spent sending, in seconds. A large value usually means the client or the network was slow to take data.</param>
/// <param name="ReceiveSeconds">Time the server spent receiving, in seconds. A large value usually means the client was slow to send.</param>
public sealed record PerforceTrackRpc(long MessagesIn, long MessagesOut, long SizeInMb, long SizeOutMb, long HimarkForward, long HimarkReverse, double SendSeconds, double ReceiveSeconds);

/// <summary>
/// File transfer totals ("filetotals")
/// </summary>
/// <param name="Scope">The qualifier shown in brackets by the server, such as "svr", or empty</param>
/// <param name="SendFiles">Files sent</param>
/// <param name="SendMb">Megabytes sent</param>
/// <param name="ReceiveFiles">Files received</param>
/// <param name="ReceiveMb">Megabytes received</param>
public sealed record PerforceTrackFileTotals(string Scope, long SendFiles, long SendMb, long ReceiveFiles, long ReceiveMb);

/// <summary>
/// Statistics for one database table. Any property is null if the server did not report that line for the table.
/// </summary>
public sealed class PerforceTrackTable
{
	/// <summary>Table name including prefix, such as "db.rev"</summary>
	public string Name { get; }

	/// <summary>Pages read from disk</summary>
	public long? PagesIn { get; internal set; }

	/// <summary>Pages written</summary>
	public long? PagesOut { get; internal set; }

	/// <summary>Pages found in the cache</summary>
	public long? PagesCached { get; internal set; }

	/// <summary>Read locks taken</summary>
	public long? ReadLocks { get; internal set; }

	/// <summary>Write locks taken</summary>
	public long? WriteLocks { get; internal set; }

	/// <summary>Rows fetched</summary>
	public long? RowsGet { get; internal set; }

	/// <summary>Rows positioned on</summary>
	public long? RowsPosition { get; internal set; }

	/// <summary>Rows scanned</summary>
	public long? RowsScanned { get; internal set; }

	/// <summary>Rows inserted</summary>
	public long? RowsPut { get; internal set; }

	/// <summary>Rows deleted</summary>
	public long? RowsDeleted { get; internal set; }

	/// <summary>Time spent waiting for read locks, in milliseconds</summary>
	public long? ReadWaitMs { get; internal set; }

	/// <summary>Time read locks were held, in milliseconds</summary>
	public long? ReadHeldMs { get; internal set; }

	/// <summary>Time spent waiting for write locks, in milliseconds</summary>
	public long? WriteWaitMs { get; internal set; }

	/// <summary>Time write locks were held, in milliseconds</summary>
	public long? WriteHeldMs { get; internal set; }

	/// <summary>Longest single wait for a read lock, in milliseconds</summary>
	public long? MaxReadWaitMs { get; internal set; }

	/// <summary>Longest time a read lock was held, in milliseconds</summary>
	public long? MaxReadHeldMs { get; internal set; }

	/// <summary>Longest single wait for a write lock, in milliseconds</summary>
	public long? MaxWriteWaitMs { get; internal set; }

	/// <summary>Longest time a write lock was held, in milliseconds</summary>
	public long? MaxWriteHeldMs { get; internal set; }

	/// <summary>Number of peek (shared, non-blocking) accesses</summary>
	public long? PeekCount { get; internal set; }

	/// <summary>Total time spent waiting to peek, in milliseconds</summary>
	public long? PeekTotalWaitMs { get; internal set; }

	/// <summary>Total time peeks were held, in milliseconds</summary>
	public long? PeekTotalHeldMs { get; internal set; }

	/// <summary>Longest single wait to peek, in milliseconds</summary>
	public long? PeekMaxWaitMs { get; internal set; }

	/// <summary>Longest single peek hold, in milliseconds</summary>
	public long? PeekMaxHeldMs { get; internal set; }

	/// <summary>
	/// Any additional "name+name value+value" counters the server reported for this table that are not covered by the
	/// properties above, keyed by lower case name
	/// </summary>
	public IReadOnlyDictionary<string, double> Counters => CountersInternal;

	internal Dictionary<string, double> CountersInternal { get; } = new(StringComparer.Ordinal);

	internal PerforceTrackTable(string name)
	{
		Name = name;
	}
}

/// <summary>
/// Statistics for one file librarian ("lbr"). The values a librarian reports vary by server version and role, so they are
/// held as named counters ("opens", "closes", "reads", "readbytes", "digests", and so on, lower case). Byte counts are
/// approximate: Perforce prints them rounded with a K, M or G suffix, which is converted using a multiplier of 1024.
/// </summary>
public sealed class PerforceTrackLibrary
{
	/// <summary>Name given after "lbr", such as "Compress"</summary>
	public string Name { get; }

	/// <summary>The counters the server reported for this librarian, keyed by lower case name</summary>
	public IReadOnlyDictionary<string, double> Counters => CountersInternal;

	internal Dictionary<string, double> CountersInternal { get; } = new(StringComparer.Ordinal);

	/// <summary>
	/// Gets a counter, or a default if this server did not report it
	/// </summary>
	/// <param name="name">Lower case counter name, such as "readbytes"</param>
	/// <param name="defaultValue">Value to return when absent</param>
	/// <returns>The counter value or the default</returns>
	public double GetCounterOrDefault(string name, double defaultValue = 0.0) => CountersInternal.TryGetValue(name, out double value) ? value : defaultValue;

	internal PerforceTrackLibrary(string name)
	{
		Name = name;
	}
}

/// <summary>
/// A trigger that ran for the command, as reported in the track output
/// </summary>
/// <param name="Name">The trigger name from the trigger table</param>
/// <param name="Lapse">How long the trigger took</param>
public sealed record PerforceTrackTrigger(string Name, TimeSpan Lapse);
