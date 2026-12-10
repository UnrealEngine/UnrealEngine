// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using Microsoft.Extensions.Logging;

namespace EpicGames.Perforce;

/// <summary>
/// Implemented by settings objects that can ask for 'p4 -Ztrack' performance output. Kept separate from
/// <see cref="IPerforceSettings"/> so that existing implementations of that interface are unaffected; a settings object
/// that does not implement this simply never requests track output.
/// </summary>
public interface IPerforceTrackSettings
{
	/// <summary>
	/// Handler to call with the server's performance data after each command completes, or null (the default) to not
	/// request it. Both the p4 child process and the native client honour this.
	/// <para>
	/// The handler is called for a fixed set of query commands whose results are structured records (see
	/// <see cref="PerforceTrackCollector.SupportsTracking"/>: for example files, fstat, changes, filelog, sync, opened, have, where,
	/// sizes, 'describe -s', 'diff -s&lt;flag&gt;' and 'print -o'). Commands that change server data, such as edit, add or submit, are not
	/// tracked, and neither are spec commands such as client or stream: they are cheap and not worth measuring. 'sync' is tracked on purpose: it is
	/// the command whose cost is most often worth explaining, and the only server data a sync writes is the workspace's list of files it
	/// has. The handler runs only once a response has been read to the end: a caller that stops reading early, or a read
	/// that fails, does not get a call for that command. Exceptions thrown by the handler are logged and otherwise ignored.
	/// </para>
	/// <para>
	/// Settings copies (including <c>MergeWith</c>) keep the handler, like every other setting. The native client reads the
	/// handler once, when the connection is created. It then asks the server for track output on every command of that
	/// connection, so commands whose output is plain text (such as 'print' to standard output, 'diff' or 'describe' without
	/// -s) cannot run on a native connection that has a handler and throw <see cref="NotSupportedException"/>; run them on a
	/// connection created from settings without one.
	/// </para>
	/// </summary>
	Action<PerforceTrack>? TrackHandler { get; }
}

/// <summary>
/// Implemented by an <see cref="IPerforceOutput"/> that can receive the track text records the server interleaves with
/// a command's results. The response readers only accept those records from an output that reports
/// <see cref="IsTracking"/>; from any other output they are still treated as an unknown record, as before.
/// </summary>
public interface IPerforceTrackSink
{
	/// <summary>
	/// True if track output was requested for the command that produced this output
	/// </summary>
	bool IsTracking { get; }

	/// <summary>
	/// Called for each track text record, in the order the server sent them. Trigger lines arrive before the command's
	/// results and the performance block arrives after them.
	/// </summary>
	/// <param name="text">The record text</param>
	void AddTrackText(string text);

	/// <summary>
	/// Called once when the whole response has been read
	/// </summary>
	void CompleteTrack();
}

/// <summary>
/// Collects the track text records for one command and hands the parsed result to a handler when the response ends.
/// </summary>
public sealed class PerforceTrackCollector : IPerforceTrackSink
{
	// Commands whose results come back only as structured records. Track text is the only 'text' record these produce, so
	// the readers can divert every 'text' record to the collector. Commands that return plain text as their output (print to
	// standard output, diff, help and so on) must not be tracked: their own text records would be taken as track text.
	// Commands that are not listed here are not tracked either, which leaves them exactly as they were before.
	static readonly HashSet<string> s_recordCommands = new(StringComparer.Ordinal)
	{
		"changes", "clients", "counters", "cstat", "depots", "dirs", "filelog", "files", "fixes", "fstat", "groups", "have", "info",
		"integrated", "interchanges", "istat", "jobs", "opened", "reviews", "sizes", "streams", "sync", "users", "where",
	};

	readonly Action<PerforceTrack> _handler;
	readonly string? _command;
	readonly ILogger? _logger;
	readonly List<string> _chunks = [];
	bool _completed;

	/// <inheritdoc/>
	public bool IsTracking => true;

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="handler">Handler to call with the result</param>
	/// <param name="command">Name of the command being tracked, copied to <see cref="PerforceTrack.Command"/></param>
	/// <param name="logger">Logger for problems with the track output or the handler</param>
	public PerforceTrackCollector(Action<PerforceTrack> handler, string? command = null, ILogger? logger = null)
	{
		_handler = handler;
		_command = command;
		_logger = logger;
	}

	/// <summary>
	/// Whether track output can be collected for a command. Only commands whose results are structured records qualify,
	/// because the server's track text arrives as 'text' records that would be indistinguishable from a command's own
	/// text output. 'describe' qualifies with -s (no diffs), 'diff' with -s&lt;flag&gt; (only which files differ) and 'print' with -o
	/// (content goes to a file).
	/// </summary>
	/// <param name="command">Name of the command</param>
	/// <param name="arguments">Arguments of the command</param>
	public static bool SupportsTracking(string command, IReadOnlyList<string> arguments)
	{
		if (s_recordCommands.Contains(command))
		{
			return true;
		}
		if (String.Equals(command, "describe", StringComparison.Ordinal))
		{
			return HasDescribeSummaryFlag(arguments);
		}
		if (String.Equals(command, "print", StringComparison.Ordinal))
		{
			return HasPrintToFileFlag(arguments);
		}
		if (String.Equals(command, "diff", StringComparison.Ordinal))
		{
			return HasDiffSummaryFlag(arguments);
		}
		return false;
	}

	/// <summary>
	/// Whether a command returns plain text as its output, which cannot be told apart from track text on a connection that asks
	/// the server for track output on every command
	/// </summary>
	internal static bool ReturnsPlainText(string command, IReadOnlyList<string> arguments)
	{
		return command switch
		{
			// diff2 is not listed: tagged, it returns one record per file pair in every form that was tried (default, -q, -u); the diff body is not sent
			"help" => true,
			"diff" => !HasDiffSummaryFlag(arguments),
			"describe" => !HasDescribeSummaryFlag(arguments),
			// print to standard output is refused here on purpose. With interceptIo the native client delivers the file content outside the
			// text records, so it could be tracked, but nothing in the library calls print that way (it always uses -o) and it has not been tested.
			"print" => !HasPrintToFileFlag(arguments),
			_ => false,
		};
	}

	// describe -s (no diffs). -d takes its diff options attached to the flag, so nothing after it in the same word is a flag.
	static bool HasDescribeSummaryFlag(IReadOnlyList<string> arguments) => HasFlag(arguments, 's', valueFlags: "m", attachedValueFlags: "d");

	// diff -s<flag> (-sa, -sd, -se, -sl, -sr): only reports which files differ, as records. -d takes its options attached; -m and -O take a value.
	static bool HasDiffSummaryFlag(IReadOnlyList<string> arguments) => HasFlag(arguments, 's', valueFlags: "m", attachedValueFlags: "dO");

	// print -o (content goes to a file). -m takes a value, attached or as the next argument.
	static bool HasPrintToFileFlag(IReadOnlyList<string> arguments) => HasFlag(arguments, 'o', valueFlags: "m", attachedValueFlags: "");

	/// <summary>
	/// Whether a single-letter flag is present, reading the arguments the way the command line client does: several flags can be
	/// combined in one word (-sS, -Ss), flags can come in any order, and a flag that takes a value uses the rest of its word as the
	/// value, or the next argument if the word ends there. Reading stops at the first argument that is not a flag word.
	/// </summary>
	/// <param name="arguments">Arguments of the command, without file arguments</param>
	/// <param name="flag">The flag to look for</param>
	/// <param name="valueFlags">Flags of the command that take a value, attached or as the next argument</param>
	/// <param name="attachedValueFlags">Flags of the command that take a value only when it is attached to the flag</param>
	internal static bool HasFlag(IReadOnlyList<string> arguments, char flag, string valueFlags, string attachedValueFlags)
	{
		bool skipNext = false;
		foreach (string argument in arguments)
		{
			if (skipNext)
			{
				skipNext = false;
				continue;
			}

			// The command line client reads flags only up to the first argument that is not a flag word; whatever follows is a file, a
			// change or a name, even if it looks like a flag
			if (argument.Length < 2 || argument[0] != '-' || argument[1] == '-')
			{
				return false;
			}

			for (int idx = 1; idx < argument.Length; idx++)
			{
				char c = argument[idx];
				if (c == flag)
				{
					return true;
				}
				if (attachedValueFlags.Contains(c, StringComparison.Ordinal))
				{
					break;
				}
				if (valueFlags.Contains(c, StringComparison.Ordinal))
				{
					skipNext = (idx == argument.Length - 1);
					break;
				}
			}
		}
		return false;
	}

	/// <summary>
	/// Creates a sink that drops the track output of a command that runs on a connection which asks for track output on every
	/// command, but is not itself tracked. Text that does not look like track output is the command's own, and is logged once.
	/// </summary>
	/// <param name="command">Name of the command</param>
	/// <param name="logger">Logger for text that was dropped but was not track output</param>
	internal static IPerforceTrackSink CreateDiscard(string command, ILogger? logger) => new DiscardSink(command, logger);

	sealed class DiscardSink(string command, ILogger? logger) : IPerforceTrackSink
	{
		bool _reported;

		public bool IsTracking => true;

		public void AddTrackText(string text)
		{
			if (!_reported && text.Length > 0 && !PerforceTrack.LooksLikeTrack(text))
			{
				_reported = true;
				logger?.LogDebug("'{Command}' returned text that is not track output; it was dropped because the connection has a track handler. Run it on a connection without one to see it.", command);
			}
		}

		public void CompleteTrack() { }
	}

	/// <inheritdoc/>
	public void AddTrackText(string text)
	{
		// A text record with no text carries nothing to measure
		if (text.Length > 0)
		{
			_chunks.Add(text);
		}
	}

	/// <inheritdoc/>
	public void CompleteTrack()
	{
		if (_completed)
		{
			return;
		}
		_completed = true;

		// A server that did not send any track output (an older version, or a command that has none) simply produces
		// no call, rather than an empty result that looks like a measurement.
		if (_chunks.Count == 0)
		{
			return;
		}

		// A false result means nothing was recognized. The object is still handed over, with the text it could not read in UnparsedLines.
		if (!PerforceTrack.TryParse(String.Join('\n', _chunks), out PerforceTrack track))
		{
			_logger?.LogDebug("No recognizable track output for '{Command}'.", _command);
		}
		track.Command = _command;
		try
		{
			_handler(track);
		}
		catch (Exception ex)
		{
			// Diagnostics must never turn a successful Perforce command into a failure
			_logger?.LogWarning(ex, "The track handler threw an exception for '{Command}'; it was ignored.", _command);
		}
	}
}

/// <summary>
/// A text record from the server. With -Ztrack in effect these carry trigger timings and the performance block.
/// </summary>
public sealed class PerforceTrackText
{
	/// <summary>
	/// The text
	/// </summary>
	[PerforceTag("data", Optional = true)]
	public string Data { get; set; }

	/// <summary>
	/// Private constructor for serialization
	/// </summary>
	private PerforceTrackText()
	{
		Data = String.Empty;
	}

	/// <inheritdoc/>
	public override string ToString() => Data;
}
