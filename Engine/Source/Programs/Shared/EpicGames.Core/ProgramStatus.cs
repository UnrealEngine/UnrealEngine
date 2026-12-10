// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;
using System.Text.Unicode;

namespace EpicGames.Core;

/// <summary>
/// State sent in a program status report.
/// </summary>
public enum ProgramStatusState
{
	/// <summary>
	/// Waiting with nothing to do, also reported after a cancel.
	/// </summary>
	Idle,

	/// <summary>
	/// Running, with optional progress.
	/// </summary>
	Working,

	/// <summary>
	/// Finished successfully.
	/// </summary>
	Done,

	/// <summary>
	/// Waiting for the user.
	/// </summary>
	Blocked,

	/// <summary>
	/// Finished with a failure.
	/// </summary>
	Error,

	/// <summary>
	/// Removes the record.
	/// </summary>
	Clear,
}

/// <summary>
/// Reports program state to the terminal with the Program Status Protocol (OSC 7501), see https://www.superlogical.com/rex/docs/build/program-status.
/// Reports are only written when stdout is an interactive terminal, so they never reach redirected output or log files.
/// </summary>
public sealed class ProgramStatus
{
	// Set to 0 to turn reporting off
	const string EnvVarName = "UE_PROGRAM_STATUS";

	// OSC 7501 introducer and the ESC \ string terminator
	const string ReportStart = "\u001b]7501;state=";
	const string ReportEnd = "\u001b\\";

	// Limits from the protocol spec; an identifier is the app or one id segment
	const int MaxIdentifierLength = 32;
	const int MaxIdLength = 128;
	const int MaxIdDepth = 8;
	const int MaxTitleBytes = 192;
	const int MaxMessageBytes = 2048;
	const int MaxReportLength = 4096;

	// STD_OUTPUT_HANDLE and ENABLE_VIRTUAL_TERMINAL_PROCESSING from the Windows console API
	const int StdOutputHandle = -11;
	const uint EnableVirtualTerminalProcessing = 0x0004;

	static readonly Lazy<bool> s_isEnabled = new(DetectEnabled);

	static readonly Lazy<string?> s_defaultApp = new(() => SanitizeIdentifier(Assembly.GetEntryAssembly()?.GetName().Name));

	/// <summary>
	/// Whether reports are written to the terminal.
	/// </summary>
	public static bool IsEnabled => s_isEnabled.Value;

	/// <summary>
	/// Stable program identifier sent with every report.
	/// </summary>
	public string? App { get; }

	/// <summary>
	/// Record id sent with every report, with child records below a parent separated by '/'. Null for the root record.
	/// </summary>
	public string? Id { get; }

	/// <summary>
	/// Short label sent with every report.
	/// </summary>
	public string? Title { get; set; }

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="app">Program identifier such as "UnrealBuildTool", or null for the entry assembly name. Characters other than letters, digits and _.+- are removed.</param>
	/// <param name="id">Record id such as "ubt/UnrealEditor", or null for the root record. Each segment is cleaned up like the app.</param>
	public ProgramStatus(string? app = null, string? id = null)
	{
		App = app == null ? s_defaultApp.Value : SanitizeIdentifier(app);
		Id = SanitizeId(id);
	}

	/// <summary>
	/// Writes a report to the terminal. Does nothing when reporting is disabled.
	/// </summary>
	/// <param name="state">New state</param>
	/// <param name="progress">Percentage from 0 to 100, only sent with the working and blocked states; null for indeterminate</param>
	/// <param name="message">One line describing the state</param>
	public void Report(ProgramStatusState state, int? progress = null, string? message = null)
	{
		if (!IsEnabled)
		{
			return;
		}

		Span<char> buffer = stackalloc char[MaxReportLength];
		StackStringBuilder builder = new(buffer);
		try
		{
			FormatReport(ref builder, state, App, Id, Title, progress, message);

			// Written straight to the console rather than through a logger, so reports never reach log files
			Console.Out.Write(builder.AsSpan());
			Console.Out.Flush();
		}
		catch (IOException)
		{
		}
		finally
		{
			builder.Dispose();
		}
	}

	/// <summary>
	/// Writes the final report for a run: done on success, idle on cancel, error otherwise.
	/// </summary>
	/// <param name="result">Result of the run</param>
	public void ReportResult(CompilationResult result)
	{
		if (result.Succeeded())
		{
			Report(ProgramStatusState.Done, message: $"{result}");
		}
		else if (result == CompilationResult.Canceled)
		{
			Report(ProgramStatusState.Idle, message: $"{result}");
		}
		else
		{
			Report(ProgramStatusState.Error, message: $"Failed ({result})");
		}
	}

	/// <summary>
	/// Formats a report as an OSC 7501 escape sequence.
	/// </summary>
	/// <param name="builder">Receives the escape sequence</param>
	/// <param name="state">New state</param>
	/// <param name="app">Program identifier, or null to omit</param>
	/// <param name="id">Record id, or null to omit</param>
	/// <param name="title">Short label, or null to omit</param>
	/// <param name="progress">Percentage from 0 to 100, or null to omit</param>
	/// <param name="message">One line describing the state, or null to omit</param>
	internal static void FormatReport(ref StackStringBuilder builder, ProgramStatusState state, string? app, string? id, string? title, int? progress, string? message)
	{
		builder.Append(ReportStart);
		builder.Append(GetStateName(state));
		if (id != null)
		{
			builder.Append(":id=");
			builder.Append(id);
		}
		if (app != null)
		{
			builder.Append(":app=");
			builder.Append(app);
		}
		if (progress != null && state is ProgramStatusState.Working or ProgramStatusState.Blocked)
		{
			Span<char> digits = stackalloc char[3];
			Math.Clamp(progress.Value, 0, 100).TryFormat(digits, out int digitCount, provider: CultureInfo.InvariantCulture);
			builder.Append(":progress=");
			foreach (char digit in digits[..digitCount])
			{
				builder.Append(digit);
			}
		}
		AppendText(ref builder, "title", title, MaxTitleBytes);
		AppendText(ref builder, "msg", message, MaxMessageBytes);
		builder.Append(ReportEnd);
	}

	/// <summary>
	/// Gets the protocol name of a state.
	/// </summary>
	/// <param name="state">State to name</param>
	/// <returns>Lowercase state name</returns>
	static string GetStateName(ProgramStatusState state)
	{
		return state switch
		{
			ProgramStatusState.Idle => "idle",
			ProgramStatusState.Working => "working",
			ProgramStatusState.Done => "done",
			ProgramStatusState.Blocked => "blocked",
			ProgramStatusState.Error => "error",
			ProgramStatusState.Clear => "clear",
			_ => throw new ArgumentOutOfRangeException(nameof(state), state, null),
		};
	}

	/// <summary>
	/// Appends a base64 text pair, with control characters replaced by spaces and the UTF-8 length capped without splitting a character.
	/// </summary>
	/// <param name="builder">Report being built</param>
	/// <param name="key">Pair key</param>
	/// <param name="text">Text to encode, or null to omit</param>
	/// <param name="maxBytes">Maximum UTF-8 length of the text</param>
	static void AppendText(ref StackStringBuilder builder, string key, string? text, int maxBytes)
	{
		if (text == null)
		{
			return;
		}

		ReadOnlySpan<char> trimmed = text.AsSpan();
		while (trimmed.Length > 0 && IsBlank(trimmed[0]))
		{
			trimmed = trimmed[1..];
		}
		while (trimmed.Length > 0 && IsBlank(trimmed[^1]))
		{
			trimmed = trimmed[..^1];
		}

		// Every character is at least one UTF-8 byte, so maxBytes characters always fill the byte limit
		int length = Math.Min(trimmed.Length, maxBytes);
		if (length < trimmed.Length && length > 0 && Char.IsHighSurrogate(trimmed[length - 1]))
		{
			length--;
		}
		Span<char> characters = stackalloc char[length];
		for (int index = 0; index < length; index++)
		{
			characters[index] = Char.IsControl(trimmed[index]) ? ' ' : trimmed[index];
		}

		// Stops at the last whole character that fits
		Span<byte> bytes = stackalloc byte[maxBytes];
		Utf8.FromUtf16(characters, bytes, out _, out int byteCount);
		if (byteCount == 0)
		{
			return;
		}

		Span<char> encoded = stackalloc char[(maxBytes + 2) / 3 * 4];
		Convert.TryToBase64Chars(bytes[..byteCount], encoded, out int encodedLength);
		builder.Append(':');
		builder.Append(key);
		builder.Append('=');
		foreach (char character in encoded[..encodedLength])
		{
			builder.Append(character);
		}
	}

	/// <summary>
	/// Checks for a character that is trimmed from the ends of text.
	/// </summary>
	/// <param name="character">Character to check</param>
	/// <returns>True for control and whitespace characters</returns>
	static bool IsBlank(char character)
	{
		return Char.IsControl(character) || Char.IsWhiteSpace(character);
	}

	/// <summary>
	/// Removes characters the protocol does not allow in an identifier and caps its length.
	/// </summary>
	/// <param name="text">Identifier to clean up</param>
	/// <returns>The cleaned identifier, or null if nothing is left</returns>
	static string? SanitizeIdentifier(string? text)
	{
		if (text == null)
		{
			return null;
		}

		Span<char> characters = stackalloc char[MaxIdentifierLength];
		int length = 0;
		foreach (char character in text)
		{
			if (Char.IsAsciiLetterOrDigit(character) || character is '_' or '.' or '+' or '-')
			{
				characters[length++] = character;
				if (length == MaxIdentifierLength)
				{
					break;
				}
			}
		}
		return length > 0 ? new string(characters[..length]) : null;
	}

	/// <summary>
	/// Cleans up each segment of a record id, dropping empty segments and any beyond the depth and length limits.
	/// </summary>
	/// <param name="id">Record id to clean up</param>
	/// <returns>The cleaned id, or null if nothing is left</returns>
	static string? SanitizeId(string? id)
	{
		if (id == null)
		{
			return null;
		}

		List<string> segments = [];
		int length = 0;
		foreach (string part in id.Split('/'))
		{
			string? segment = SanitizeIdentifier(part);
			if (segment == null)
			{
				continue;
			}
			int newLength = length + (segments.Count > 0 ? 1 : 0) + segment.Length;
			if (segments.Count == MaxIdDepth || newLength > MaxIdLength)
			{
				break;
			}
			segments.Add(segment);
			length = newLength;
		}
		return segments.Count > 0 ? String.Join('/', segments) : null;
	}

	/// <summary>
	/// Decides whether stdout is a terminal that can receive reports.
	/// </summary>
	/// <returns>True if reports should be written</returns>
	static bool DetectEnabled()
	{
		if (String.Equals(Environment.GetEnvironmentVariable(EnvVarName), "0", StringComparison.Ordinal) || Console.IsOutputRedirected)
		{
			return false;
		}
		return OperatingSystem.IsWindows() ? IsVirtualTerminalProcessingEnabled() : IsEscapeCapableTerminal();
	}

	/// <summary>
	/// Checks TERM for a terminal that parses escape sequences.
	/// </summary>
	/// <returns>True unless TERM is unset or "dumb"</returns>
	static bool IsEscapeCapableTerminal()
	{
		string? term = Environment.GetEnvironmentVariable("TERM");
		return !String.IsNullOrEmpty(term) && !String.Equals(term, "dumb", StringComparison.Ordinal);
	}

	/// <summary>
	/// Checks whether the stdout console already processes escape sequences.
	/// </summary>
	/// <returns>True if virtual terminal processing is on</returns>
	[SupportedOSPlatform("windows")]
	static bool IsVirtualTerminalProcessingEnabled()
	{
		return GetConsoleMode(GetStdHandle(StdOutputHandle), out uint mode) && (mode & EnableVirtualTerminalProcessing) != 0;
	}

	[SupportedOSPlatform("windows")]
	[DllImport("kernel32.dll", SetLastError = true)]
	static extern IntPtr GetStdHandle(int nStdHandle);

	[SupportedOSPlatform("windows")]
	[DllImport("kernel32.dll", SetLastError = true)]
	[return: MarshalAs(UnmanagedType.Bool)]
	static extern bool GetConsoleMode(IntPtr hConsoleHandle, out uint lpMode);
}
