// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Reads a compile_commands.json (from "UnrealBuildTool -Mode=GenerateClangDatabase -Compiler=Clang")
	/// into per-file clang-cl args for ClangFunctionNameResolver, keyed by absolute source path.
	/// </summary>
	public sealed class CompileCommandsProvider
	{
		private readonly Dictionary<string, string[]> ArgsByPath;

		// Cwd UBT invoked clang-cl with; each entry's relative paths only resolve against it, and
		// libclang has no separate cwd param, so ClangFunctionNameResolver switches to this before
		// parsing. All entries share one value (one UBT invocation), so the last entry's is enough.
		public string BaseDirectory { get; private set; }

		private CompileCommandsProvider(Dictionary<string, string[]> ArgsByPath, string BaseDirectory)
		{
			this.ArgsByPath = ArgsByPath;
			this.BaseDirectory = BaseDirectory;
		}

		public static CompileCommandsProvider Load(string CompileCommandsJsonPath, EpicClangToolchain.ToolchainPaths Toolchain)
		{
			Dictionary<string, string[]> ArgsByPath = new Dictionary<string, string[]>(StringComparer.OrdinalIgnoreCase);
			string BaseDirectory = null;
			using JsonDocument Doc = JsonDocument.Parse(File.ReadAllText(CompileCommandsJsonPath));

			foreach (JsonElement Entry in Doc.RootElement.EnumerateArray())
			{
				if (!Entry.TryGetProperty("file", out JsonElement FileProp) || !Entry.TryGetProperty("command", out JsonElement CommandProp)
					|| !Entry.TryGetProperty("directory", out JsonElement DirectoryProp))
				{
					continue;
				}

				string SourceFile = FileProp.GetString();
				string Directory = DirectoryProp.GetString();
				BaseDirectory = Directory;
				// "command" is the compiler exe plus a single "@response.rsp" token (possibly nesting
				// another .rsp), not a flat arg list - must expand or clang parses with no real defines/includes/std.
				string[] Tokens = ExpandResponseFiles(Tokenize(CommandProp.GetString()), Directory);
				if (SourceFile == null || Tokens.Length == 0)
				{
					continue;
				}

				// The .rsp's source-file token is relative to "directory" (UBT's own cwd when invoking the
				// compiler), but libclang resolves relative args against this process's cwd instead - left
				// as is, the parse fails (null TU). Rewrite it to the already-known absolute SourceFile.
				string NormalizedDirectory = NormalizePath(Directory);
				string NormalizedSourceFile = NormalizePath(SourceFile);
				if (NormalizedSourceFile.StartsWith(NormalizedDirectory + "/", StringComparison.OrdinalIgnoreCase))
				{
					string RelativeSourceFile = NormalizedSourceFile.Substring(NormalizedDirectory.Length + 1);
					for (int Index = 0; Index < Tokens.Length; Index++)
					{
						if (string.Equals(NormalizePath(Tokens[Index]), RelativeSourceFile, StringComparison.OrdinalIgnoreCase))
						{
							Tokens[Index] = SourceFile;
						}
					}
				}

				// Tokens[0] is the compiler exe, not a clang arg. Drop /TP (with a full real arg list it
				// made clang_parseTranslationUnit return NULL silently; redundant anyway since entries
				// have .cpp extensions) and -gcodeview-ghash (backend-only flag, same NULL-return failure).
				List<string> Args = new List<string> { "--driver-mode=cl" };
				Args.AddRange(Tokens.Skip(1).Where(T => T != "/TP" && T != "-gcodeview-ghash"));

				// Real args may already carry -resource-dir (target compiler, possibly not this
				// Toolchain); only add Toolchain's if absent, else ours would win (last-specified) and mismatch.
				if (!Args.Any(A => A.StartsWith("-resource-dir=", StringComparison.OrdinalIgnoreCase)))
				{
					Args.Add($"-resource-dir={Toolchain.ResourceDir}");
				}

				// GenerateClangDatabase writes forward slashes; ChangedFile.LocalPath (from "p4 where")
				// uses backslashes - normalize both sides or lookups silently miss.
				ArgsByPath[NormalizePath(SourceFile)] = Args.ToArray();
			}

			return new CompileCommandsProvider(ArgsByPath, BaseDirectory);
		}

		public string[] GetCompileArgs(string LocalPath) => ArgsByPath.TryGetValue(NormalizePath(LocalPath), out string[] Args) ? Args : null;

		private static string NormalizePath(string Path) => Path.Replace('\\', '/');

		// A per-file .rsp may @-include a per-module .rsp; recurse to expand both. Relative @paths
		// resolve against the entry's "directory" (matching UBT), not the .rsp's own location.
		private static string[] ExpandResponseFiles(string[] Tokens, string BaseDirectory)
		{
			List<string> Result = new List<string>();
			foreach (string Token in Tokens)
			{
				if (Token.Length > 1 && Token[0] == '@')
				{
					string RspPath = Token.Substring(1);
					if (!Path.IsPathRooted(RspPath))
					{
						RspPath = Path.GetFullPath(Path.Combine(BaseDirectory, RspPath));
					}
					Result.AddRange(ExpandResponseFiles(Tokenize(File.ReadAllText(RspPath)), BaseDirectory));
				}
				else
				{
					Result.Add(Token);
				}
			}
			return Result.ToArray();
		}

		// Minimal tokenizer for the "command" string (space-joined, not pre-split); only handles
		// double quotes, the only quoting GenerateClangDatabase emits.
		private static string[] Tokenize(string Command)
		{
			List<string> Tokens = new List<string>();
			StringBuilder Current = new StringBuilder();
			bool InQuotes = false;

			foreach (char C in Command)
			{
				if (C == '"')
				{
					InQuotes = !InQuotes;
				}
				else if (char.IsWhiteSpace(C) && !InQuotes)
				{
					if (Current.Length > 0)
					{
						Tokens.Add(Current.ToString());
						Current.Clear();
					}
				}
				else
				{
					Current.Append(C);
				}
			}
			if (Current.Length > 0)
			{
				Tokens.Add(Current.ToString());
			}

			return Tokens.ToArray();
		}
	}
}
