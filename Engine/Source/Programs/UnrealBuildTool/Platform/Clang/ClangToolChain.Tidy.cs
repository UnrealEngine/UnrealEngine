// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Text.RegularExpressions;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool;

internal abstract partial class ClangToolChain : ISPCToolChain
{
	protected partial class ClangToolChainInfo
	{
		FileReference? _clangTidy;
		HashSet<string>? _validClangTidyChecks;

		/// <summary>
		/// The checks this clang-tidy supports.
		/// </summary>
		public HashSet<string> ValidClangTidyChecks => _validClangTidyChecks ??= ClangWarnings.ValidClangTidyChecks(ClangTidy);

		/// <summary>
		/// Whether a clang-tidy --checks entry names or, through * globs, matches at least one check this clang-tidy supports. Logs a warning once for entries that do not.
		/// </summary>
		/// <param name="check">Check name or glob, optionally prefixed with - to disable it</param>
		/// <returns>True if clang-tidy supports the check</returns>
		public bool IsValidClangTidyCheck(string check) => ClangWarnings.IsValidClangTidyCheck(ClangTidy, check, Logger);

		/// <summary>
		/// The path to clang-tidy, which sits next to the compiler.
		/// </summary>
		/// <exception cref="BuildLogEventException">clang-tidy does not exist or is too old</exception>
		public FileReference ClangTidy => _clangTidy ??= FindClangTidy();

		FileReference FindClangTidy()
		{
			FileReference clangTidy = FileReference.Combine(Clang.Directory, ClangTidyFileName);
			if (!FileReference.Exists(clangTidy))
			{
				throw new BuildLogEventException("StaticAnalyzer.ClangTidy requires clang-tidy next to the compiler, but {ClangTidy} does not exist.", clangTidy);
			}
			// clang-tidy expands response files after -- from LLVM 20. It comes from the same LLVM build as the compiler next to it
			if (ClangVersion.Major < 20)
			{
				throw new BuildLogEventException("StaticAnalyzer.ClangTidy requires clang-tidy from LLVM 20 or later, but {ClangTidy} is from LLVM {ClangVersion}.", clangTidy, ClangVersion);
			}
			return clangTidy;
		}

		/// <summary>
		/// The file name of clang-tidy in the compiler directory.
		/// </summary>
		protected virtual string ClangTidyFileName => $"clang-tidy{Path.GetExtension(Clang.FullName)}";
	}

	readonly ConcurrentDictionary<UnrealArch, HashSet<string>> _defaultAnalyzerCheckers = [];

	protected bool IsTidying(CppCompileEnvironment compileEnvironment) =>
			StaticAnalyzer == StaticAnalyzer.ClangTidy
		&& compileEnvironment.PrecompiledHeaderAction != PrecompiledHeaderAction.Create
		&& !compileEnvironment.DisableStaticAnalysis;

	/// <summary>
	/// The analyzer checkers that clang --analyze enables by default when compiling for the target of the compile environment.
	/// </summary>
	/// <param name="compileEnvironment">Compile environment of the file being analyzed</param>
	/// <returns>Names of the default analyzer checkers, without the clang-analyzer- prefix</returns>
	HashSet<string> GetDefaultAnalyzerCheckers(CppCompileEnvironment compileEnvironment) => _defaultAnalyzerCheckers.GetOrAdd(compileEnvironment.Architecture, _ =>
	{
		// The default checkers depend on the target OS, and the compilers default to the host
		Match target = ClangTargetRegex().Match(String.Join(' ', GetGlobalCommandLineArgs(compileEnvironment)));
		return ClangWarnings.DefaultAnalyzerCheckers(Info.Clang, target.Success ? target.Groups["target"].Value : null);
	});

	[GeneratedRegex(@"(?:--target=|-target\s+|--target\s+)""?(?<target>[^\s""]+)")]
	private static partial Regex ClangTargetRegex();

	/// <summary>
	/// Arguments for clang-tidy itself, which precede the -- separator and the compiler arguments.
	/// </summary>
	/// <param name="compileEnvironment">Compile environment of the file being analyzed</param>
	/// <param name="sourceFile">The file to analyze</param>
	/// <param name="arguments">List the arguments are added to</param>
	protected virtual void GetClangTidyArguments(CppCompileEnvironment compileEnvironment, FileItem sourceFile, List<string> arguments)
	{
		arguments.Add(GetSourceFileArgument(sourceFile, compileEnvironment));
		arguments.Add("--quiet");

		bool usesConfigFile = compileEnvironment.StaticAnalyzerClangTidyConfigFile != null;
		if (usesConfigFile)
		{
			arguments.Add($"--config-file=\"{NormalizeCommandLinePath(compileEnvironment.StaticAnalyzerClangTidyConfigFile!, compileEnvironment.RootPaths)}\"");
		}

		if (StaticAnalyzerClangTidyFix)
		{
			arguments.Add("--fix");
		}

		IEnumerable<string> ToClangTidyChecks(IEnumerable<string> checkers, string prefix) => checkers.Select(checker => $"clang-analyzer-{checker}").Where(Info.ValidClangTidyChecks.Contains).Select(check => prefix + check);

		List<string> checks = [];
		if (compileEnvironment.StaticAnalyzerCheckers.Count > 0)
		{
			checks.Add("-clang-analyzer-*");
			checks.AddRange(ToClangTidyChecks(compileEnvironment.StaticAnalyzerCheckers, ""));
		}
		else
		{
			// clang-analyzer-* enables every analyzer checker, while --analyze only enables the default ones. A config file chooses the analyzer checkers itself
			if (!usesConfigFile)
			{
				checks.Add("-clang-analyzer-*");
				checks.AddRange(ToClangTidyChecks(GetDefaultAnalyzerCheckers(compileEnvironment), ""));
			}
			checks.AddRange(ToClangTidyChecks(compileEnvironment.StaticAnalyzerDisabledCheckers, "-"));
			checks.AddRange(ToClangTidyChecks(compileEnvironment.StaticAnalyzerAdditionalCheckers, ""));
		}
		checks.AddRange(compileEnvironment.StaticAnalyzerClangTidyChecks.Where(Info.IsValidClangTidyCheck));

		if (checks.Count > 0)
		{
			arguments.Add($"--checks=\"{String.Join(',', checks)}\"");
		}

		// A config file and the checks can disable every check, which clang-tidy otherwise reports as an error
		arguments.Add("--allow-no-checks");
	}

	/// <summary>
	/// Compile arguments for running clang-tidy.
	/// </summary>
	/// <param name="compileEnvironment">Compile environment of the file being analyzed</param>
	/// <param name="arguments">List the arguments are added to</param>
	protected virtual void GetCompileArguments_Tidy(CppCompileEnvironment compileEnvironment, List<string> arguments)
	{
		arguments.Add("-Wno-unused-command-line-argument");

		// clang-tidy applies these to its static analyzer the same way clang --analyze does
		arguments.Add("-Xclang -analyzer-config -Xclang aggressive-binary-operation-simplification=true");
		arguments.Add("-Xclang -analyzer-config -Xclang report-in-main-source-file=true");
		if (StaticAnalyzerMode == StaticAnalyzerMode.Shallow)
		{
			arguments.Add("-Xclang -analyzer-config -Xclang mode=shallow");
		}
	}
}
