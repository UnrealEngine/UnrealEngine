// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	internal static class ClangWarnings
	{
		internal static void GetWarnings(CppCompileEnvironment compileEnvironment, VersionNumber clangVersion, List<string> arguments, bool isEpicClang = false)
		{
			arguments.AddRange(compileEnvironment.CppCompileWarnings.GenerateWarningCommandLineArgs(compileEnvironment, typeof(ClangToolChain), clangVersion));

			if (isEpicClang)
			{
				arguments.AddRange(compileEnvironment.CppCompileWarnings.GenerateEpicClangWarningCommandLineArgs(compileEnvironment, clangVersion));
			}
		}

		internal static void GetHeaderDisabledWarnings(List<string> arguments)
		{
			// This warning was to catch #pragma once inside a source file.
			// If we're compiling a header directly, we should always have the pragma once, so we need to ignore this warning.
			arguments.Add("-Wno-pragma-once-outside-header");
			arguments.Add("-Wno-#pragma-messages");
		}

		static readonly ConcurrentDictionary<FileReference, HashSet<string>> s_validClangCheckers = [];

		internal static HashSet<string> ValidAnalyzerCheckers(FileReference clang)
		{
			lock (FileItem.GetItemByFileReference(clang))
			{
				return s_validClangCheckers.GetOrAdd(clang, QueryValidAnalyzerCheckers);
			}
		}

		static HashSet<string> QueryValidAnalyzerCheckers(FileReference clang)
		{
			string[] args = ["-analyzer-checker-help", "-analyzer-checker-help-alpha", "-analyzer-checker-help-developer"];
			HashSet<string> checkers = [];
			foreach (string arg in args)
			{
				string output = Utils.RunLocalProcessAndReturnStdOut(clang.FullName, $"-cc1 {arg}", null);
				checkers.AddRange(Regex.Matches(output, "^\\s\\s(\\S*?)\\s", RegexOptions.Multiline)
					.Select(x => x.Groups[1].Value)
					.Where(x => !String.IsNullOrWhiteSpace(x)));
			}
			return checkers;
		}

		static readonly ConcurrentDictionary<(FileReference, string?), HashSet<string>> s_defaultClangCheckers = [];

		internal static HashSet<string> DefaultAnalyzerCheckers(FileReference clang, string? target)
		{
			lock (FileItem.GetItemByFileReference(clang))
			{
				return s_defaultClangCheckers.GetOrAdd((clang, target), key => QueryDefaultAnalyzerCheckers(key.Item1, key.Item2));
			}
		}

		static HashSet<string> QueryDefaultAnalyzerCheckers(FileReference clang, string? target)
		{
			string emptyInput = OperatingSystem.IsWindows() ? "NUL" : "/dev/null";
			string targetArgument = target != null ? $"--target={target} " : String.Empty;
			string output = Utils.RunLocalProcessAndReturnStdOut(clang.FullName, $"--analyze -Xclang -analyzer-list-enabled-checkers {targetArgument}-x c++ {emptyInput}", null, out int exitCode);
			HashSet<string> checkers = [.. Regex.Matches(output, "^(\\S+)\\s*$", RegexOptions.Multiline).Select(x => x.Groups[1].Value)];
			if (exitCode != 0 || checkers.Count == 0)
			{
				throw new BuildLogEventException("Failed to list the default analyzer checkers of {Clang} (exit code {ExitCode}): {Output}", clang, exitCode, output);
			}
			return checkers;
		}

		static readonly ConcurrentDictionary<FileReference, HashSet<string>> s_validClangTidyChecks = [];

		internal static HashSet<string> ValidClangTidyChecks(FileReference clangTidy)
		{
			lock (FileItem.GetItemByFileReference(clangTidy))
			{
				return s_validClangTidyChecks.GetOrAdd(clangTidy, QueryValidClangTidyChecks);
			}
		}

		static readonly ConcurrentDictionary<(FileReference, string), Lazy<bool>> s_validClangTidyCheckPatterns = [];

		/// <summary>
		/// Whether a clang-tidy --checks entry names or, through * globs, matches at least one check the clang-tidy supports. Logs a warning once for entries that do not.
		/// </summary>
		/// <param name="clangTidy">Path to clang-tidy</param>
		/// <param name="check">Check name or glob, optionally prefixed with - to disable it</param>
		/// <param name="logger">Logger for the warning</param>
		/// <returns>True if clang-tidy supports the check</returns>
		internal static bool IsValidClangTidyCheck(FileReference clangTidy, string check, ILogger logger)
		{
			return s_validClangTidyCheckPatterns.GetOrAdd((clangTidy, check), key => new Lazy<bool>(() =>
			{
				HashSet<string> validChecks = ValidClangTidyChecks(key.Item1);
				string name = key.Item2.Trim().TrimStart('-');
				bool isValid;
				if (!name.Contains('*', StringComparison.Ordinal))
				{
					isValid = validChecks.Contains(name);
				}
				else
				{
					Regex glob = new($"^{Regex.Escape(name).Replace("\\*", ".*", StringComparison.Ordinal)}$");
					isValid = validChecks.Any(glob.IsMatch);
				}

				if (!isValid)
				{
					logger.LogWarning("Ignoring clang-tidy check '{Check}', which matches no check in {ClangTidy}", key.Item2, key.Item1);
				}
				return isValid;
			})).Value;
		}

		static HashSet<string> QueryValidClangTidyChecks(FileReference clangTidy)
		{
			// --config={} keeps .clang-tidy files around the working directory out of the query
			string output = Utils.RunLocalProcessAndReturnStdOut(clangTidy.FullName, "--list-checks --checks=* --config={}", null, out int exitCode);
			HashSet<string> checks = [.. Regex.Matches(output, "^\\s{4}(\\S+)\\s*$", RegexOptions.Multiline).Select(x => x.Groups[1].Value)];
			if (exitCode != 0 || checks.Count == 0)
			{
				throw new BuildLogEventException("Failed to list the checks of {ClangTidy} (exit code {ExitCode}): {Output}", clangTidy, exitCode, output);
			}
			return checks;
		}
	}
}
