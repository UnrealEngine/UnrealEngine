// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using System.Text.RegularExpressions;

namespace UnrealGameSync.P4X;

/// <summary>
/// Splits what p4x writes into the lines of its log and its status. p4x writes a log line as "\r&lt;text&gt;ESC[K\n" and rewrites
/// its status line as "\r&lt;text&gt;ESC[K", with no line feed: text ended by a line feed is a log line, and text ended by a
/// carriage return is a status. Its standard output is in text mode, so a pipe gets each line feed as "\r\n", which still ends
/// a log line. Terminal escape sequences are removed from both.
/// </summary>
public sealed partial class P4XOutputParser
{
	/// <summary>
	/// The text received since the last line feed or carriage return
	/// </summary>
	readonly StringBuilder _pending = new StringBuilder();

	/// <summary>
	/// Whether the last character was a carriage return, which ends a status unless a line feed follows it
	/// </summary>
	bool _carriageReturn;

	/// <summary>
	/// Called with each log line
	/// </summary>
	readonly Action<string> _onLine;

	/// <summary>
	/// Called with each status
	/// </summary>
	readonly Action<string> _onStatus;

	/// <summary>
	/// Creates a parser
	/// </summary>
	/// <param name="onLine">Called with each log line</param>
	/// <param name="onStatus">Called with each status</param>
	public P4XOutputParser(Action<string> onLine, Action<string> onStatus)
	{
		_onLine = onLine;
		_onStatus = onStatus;
	}

	/// <summary>
	/// Adds text that p4x wrote
	/// </summary>
	/// <param name="text">The text, in any pieces</param>
	public void Append(ReadOnlySpan<char> text)
	{
		foreach (char character in text)
		{
			if (character == '\n')
			{
				_carriageReturn = false;
				Emit(_onLine);
				continue;
			}
			if (_carriageReturn)
			{
				_carriageReturn = false;
				Emit(_onStatus);
			}
			if (character == '\r')
			{
				_carriageReturn = true;
			}
			else
			{
				_pending.Append(character);
			}
		}
	}

	/// <summary>
	/// Ends the output: text after the last line feed is a log line
	/// </summary>
	public void Flush()
	{
		_carriageReturn = false;
		Emit(_onLine);
	}

	/// <summary>
	/// Hands the pending text, without escape sequences, to a handler when anything is left of it
	/// </summary>
	/// <param name="handler">The handler</param>
	void Emit(Action<string> handler)
	{
		string text = EscapeSequence().Replace(_pending.ToString(), String.Empty).TrimEnd();
		_pending.Clear();
		if (text.Length > 0)
		{
			handler(text);
		}
	}

	/// <summary>
	/// A terminal control sequence (CSI): ESC [, parameters, and a final letter
	/// </summary>
	/// <returns>The regular expression</returns>
	[GeneratedRegex(@"\x1B\[[0-9;?]*[A-Za-z]")]
	private static partial Regex EscapeSequence();
}
