// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Globalization;
using System.IO;
using System.Text.RegularExpressions;
using EpicGames.Core;

namespace UnrealGameSync
{
	/// <summary>
	/// A command that ugs://runcustomtool links may run without asking the user. See <see cref="DeploymentSettings.UriToolCommands"/>.
	/// </summary>
	public class UriToolCommandRule
	{
		/// <summary>
		/// Program the link may start. Either relative to the tool's folder, or an absolute path, which may use environment variables such as %SystemRoot%.
		/// Not case sensitive. Links split the program from its arguments at the first space, so the path cannot contain spaces.
		/// </summary>
		public string Program { get; set; } = String.Empty;

		/// <summary>
		/// Regular expression the whole argument string must match. If not set, any arguments are accepted, so only leave it unset for programs that
		/// cannot be made to do anything harmful through their arguments.
		/// </summary>
		public string? Arguments { get; set; }
	}

	/// <summary>
	/// A command from a ugs://runcustomtool link (or the automation port), checked before it runs.
	/// The link comes from outside UGS, so anyone who can get a user to click a link controls it.
	/// </summary>
	public sealed class UriToolCommand
	{
		/// <summary>
		/// Program to start
		/// </summary>
		public FileReference Executable { get; }

		/// <summary>
		/// Program as given in the link. For display.
		/// </summary>
		public string Program { get; }

		/// <summary>
		/// Arguments passed to the program
		/// </summary>
		public string Arguments { get; }

		/// <summary>
		/// Folder of the tool the command runs from
		/// </summary>
		public DirectoryReference ToolDir { get; }

		/// <summary>
		/// Whether the program is inside the tool's folder. Programs outside it may only run if they are allowlisted.
		/// </summary>
		public bool IsInsideToolDir => Executable.IsUnderDirectory(ToolDir) && Executable.FullName.Length > ToolDir.FullName.Length;

		/// <summary>
		/// Longest command accepted
		/// </summary>
		public const int MaxCommandLength = 2048;

		// Characters cmd.exe acts on when it parses a batch file's command line: command separators, redirection, escapes and variable expansion.
		// Windows always starts .bat and .cmd files through cmd.exe, even without a shell, so any of these in the arguments could run another command.
		static readonly char[] s_batchUnsafeChars = { '&', '|', '<', '>', '^', '%', '!' };

		static readonly TimeSpan s_regexTimeout = TimeSpan.FromSeconds(1);

		UriToolCommand(DirectoryReference toolDir, FileReference executable, string program, string arguments)
		{
			ToolDir = toolDir;
			Executable = executable;
			Program = program;
			Arguments = arguments;
		}

		/// <summary>
		/// Whether the command matches a rule on the allowlist for this tool, so it may start without asking the user
		/// </summary>
		/// <param name="allowlist">Allowed commands, keyed by tool name</param>
		/// <param name="toolName">Name of the tool the command runs from</param>
		public bool IsAllowed(IReadOnlyDictionary<string, List<UriToolCommandRule>>? allowlist, string toolName)
		{
			// "uriToolCommands": null in Deployment.json replaces the empty default
			if (allowlist == null)
			{
				return false;
			}

			foreach ((string allowedToolName, List<UriToolCommandRule> rules) in allowlist)
			{
				if (String.Equals(allowedToolName, toolName, StringComparison.OrdinalIgnoreCase) && rules != null)
				{
					foreach (UriToolCommandRule rule in rules)
					{
						if (rule != null && MatchesProgram(rule.Program) && MatchesArguments(rule.Arguments))
						{
							return true;
						}
					}
				}
			}
			return false;
		}

		bool MatchesProgram(string? program)
		{
			if (String.IsNullOrWhiteSpace(program))
			{
				return false;
			}

			// Compare resolved paths, so ".\Run.bat" and "run.BAT" match a rule for "Run.bat", and "..\..\Tool.exe" matches a rule for the absolute path
			try
			{
				return FileReference.Combine(ToolDir, Environment.ExpandEnvironmentVariables(program)) == Executable;
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is PathTooLongException)
			{
				return false;
			}
		}

		bool MatchesArguments(string? pattern)
		{
			if (pattern == null)
			{
				return true;
			}

			// The pattern must match the whole argument string, so a rule for "-GoToBuild \S+" does not also allow "-GoToBuild x -Other"
			try
			{
				return Regex.IsMatch(Arguments, $"\\A(?:{pattern})\\z", RegexOptions.CultureInvariant, s_regexTimeout);
			}
			catch (Exception ex) when (ex is ArgumentException || ex is RegexMatchTimeoutException)
			{
				return false;
			}
		}

		/// <summary>
		/// Splits a command into program and arguments, the same way as <see cref="ToolUpdateMonitor.RunCommandAsync"/>, and checks both.
		/// Commands that pass may still need the user's confirmation or an allowlist entry before they run.
		/// </summary>
		/// <param name="toolDir">Folder of the installed tool</param>
		/// <param name="command">Program path, relative to the tool folder or absolute, optionally followed by a space and its arguments</param>
		/// <param name="result">The checked command</param>
		/// <param name="error">Why the command was refused</param>
		/// <returns>True if the command passed the checks</returns>
		public static bool TryParse(DirectoryReference toolDir, string command, [NotNullWhen(true)] out UriToolCommand? result, [NotNullWhen(false)] out string? error)
		{
			result = null;

			// The user confirms the full command before it runs, so it must be short enough to show in full
			if (command.Length > MaxCommandLength)
			{
				error = $"the command is longer than {MaxCommandLength} characters";
				return false;
			}

			// Control characters, and format characters such as right-to-left overrides and zero-width spaces, could make the command shown to the
			// user differ from the one that runs. Links have no need for them. Characters outside the basic plane (such as tag characters) are checked as
			// whole code points; an unpaired surrogate reports UnicodeCategory.Surrogate and is refused too.
			for (int idx = 0; idx < command.Length; idx++)
			{
				UnicodeCategory category = CharUnicodeInfo.GetUnicodeCategory(command, idx);
				bool isPair = Char.IsSurrogatePair(command, idx);
				if (category == UnicodeCategory.Control || category == UnicodeCategory.Format || category == UnicodeCategory.LineSeparator || category == UnicodeCategory.ParagraphSeparator || category == UnicodeCategory.Surrogate)
				{
					int codePoint = isPair ? Char.ConvertToUtf32(command, idx) : command[idx];
					error = $"the command contains the invisible or control character U+{codePoint:X4}";
					return false;
				}
				if (isPair)
				{
					idx++;
				}
			}

			string exe = command;
			string args = String.Empty;

			int spaceIdx = command.IndexOf(' ', StringComparison.Ordinal);
			if (spaceIdx != -1)
			{
				exe = command.Substring(0, spaceIdx);
				args = command.Substring(spaceIdx + 1);
			}

			if (!IsValidProgramPath(exe, out error))
			{
				return false;
			}

			FileReference exeFile;
			try
			{
				exeFile = FileReference.Combine(toolDir, exe);
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is PathTooLongException)
			{
				error = $"'{exe}' is not a valid path";
				return false;
			}

			// Applies to allowlisted programs too. No allowlist pattern can make these safe to pass to cmd.exe.
			if (IsBatchFile(exe))
			{
				int unsafeIdx = args.IndexOfAny(s_batchUnsafeChars);
				if (unsafeIdx != -1)
				{
					error = $"'{exe}' is a batch file and the arguments contain '{args[unsafeIdx]}', which cmd.exe would interpret";
					return false;
				}
			}

			result = new UriToolCommand(toolDir, exeFile, exe, args);
			return true;
		}

		static bool IsValidProgramPath(string path, [NotNullWhen(false)] out string? error)
		{
			if (path.Length == 0)
			{
				error = "no program was given";
				return false;
			}

			// A colon is only expected after a drive letter (C:\...). Drive-relative paths (C:foo) depend on the current directory of that drive,
			// and a colon in any other place names an alternate data stream.
			int colonIdx = path.IndexOf(':', StringComparison.Ordinal);
			if (colonIdx != -1 && !(colonIdx == 1 && Char.IsAsciiLetter(path[0]) && path.Length > 2 && (path[2] == '\\' || path[2] == '/') && path.IndexOf(':', 2) == -1))
			{
				error = $"'{path}' contains ':'";
				return false;
			}

			// Windows drops trailing dots and spaces from a file name, so "run.bat." starts run.bat. Refuse them so the batch file check sees the real extension.
			char last = path[^1];
			if (last == '.' || last == ' ')
			{
				error = $"'{path}' ends with '{last}'";
				return false;
			}

			// Also refuses \\?\ and \\.\ device paths
			if (path.IndexOfAny(new[] { '"', '*', '?', '<', '>', '|', '\0' }) != -1)
			{
				error = $"'{path}' contains a character that is not allowed in a file name";
				return false;
			}

			// "." and ".." are resolved normally. Longer runs of dots have no standard meaning, so refuse them.
			foreach (string segment in path.Split('\\', '/'))
			{
				if (segment.Length > 2 && segment.Trim('.').Length == 0)
				{
					error = $"'{path}' contains '{segment}'";
					return false;
				}
			}

			error = null;
			return true;
		}

		static bool IsBatchFile(string path)
		{
			string extension = Path.GetExtension(path);
			return extension.Equals(".bat", StringComparison.OrdinalIgnoreCase) || extension.Equals(".cmd", StringComparison.OrdinalIgnoreCase);
		}
	}
}
