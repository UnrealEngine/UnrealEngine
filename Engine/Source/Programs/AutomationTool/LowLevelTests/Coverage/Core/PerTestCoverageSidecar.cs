// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using Microsoft.Extensions.Logging;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Reads the JSON-Lines per-test coverage sidecar FEventListener writes at testRunEnded (env var
	/// <see cref="EnvVarName"/>) - one test's covered functions per line, referenced by NameRef (a hash,
	/// see PerTestCoverageLayout.h) rather than by name.
	///
	/// Joining a NameRef back to (file, function) means recomputing the hash over candidate function names
	/// from this run's coverage.lcov (see <see cref="ComputeFunctionNameHash"/>). Only method-only lcov FN:
	/// names (raw mangled) hash-match; full-coverage names are demangled, so those runs get module-level
	/// attribution only.
	/// </summary>
	public static class PerTestCoverageSidecar
	{
		/// <summary>Env var FEventListener reads to know where (and whether) to write its sidecar.</summary>
		public const string EnvVarName = "UE_PER_TEST_COVERAGE_SIDECAR";

		public sealed class TestEntry
		{
			public string TestName;

			// Test's own defining file - for module attribution independent of which module's build compiled it in.
			public string TestFile;

			public List<int> FunctionIndices = new List<int>();

			// True if a module finished loading (StartupModule()/UObject registration) during this test's
			// coverage window, meaning some FunctionIndices may be that module's boot wiring, not the test's
			// own coverage. See EventListener.cpp's bModuleLoadedInCurrentWindow.
			public bool bImpure;
		}

		public sealed class Data
		{
			// Index -> NameRef, decoded from the sidecar's one "functions" header line.
			public List<ulong> FunctionNameRefs = new List<ulong>();
			public List<TestEntry> Tests = new List<TestEntry>();
		}

		/// <summary>Parses the sidecar at SidecarPath, or returns null if missing/unreadable/empty.</summary>
		public static Data TryLoad(string SidecarPath, ILogger Logger)
		{
			if (string.IsNullOrEmpty(SidecarPath) || !File.Exists(SidecarPath))
			{
				return null;
			}

			Data Result = new Data();

			// Try/catch is per-line (not around the loop): JSON Lines so a truncated line from a crashed run
			// doesn't discard entries already parsed from earlier lines.
			int SkippedLines = 0;
			foreach (string Line in File.ReadLines(SidecarPath))
			{
				if (string.IsNullOrWhiteSpace(Line))
				{
					continue;
				}

				try
				{
					using JsonDocument Doc = JsonDocument.Parse(Line);
					JsonElement Root = Doc.RootElement;

					if (Root.TryGetProperty("test", out JsonElement TestElement))
					{
						TestEntry Entry = new TestEntry { TestName = TestElement.GetString() };
						if (Root.TryGetProperty("file", out JsonElement FileElement))
						{
							Entry.TestFile = FileElement.GetString();
						}
						if (Root.TryGetProperty("functions", out JsonElement IndicesElement))
						{
							foreach (JsonElement Index in IndicesElement.EnumerateArray())
							{
								Entry.FunctionIndices.Add(Index.GetInt32());
							}
						}
						if (Root.TryGetProperty("impure", out JsonElement ImpureElement))
						{
							Entry.bImpure = ImpureElement.GetBoolean();
						}
						Result.Tests.Add(Entry);
					}
					else if (Root.TryGetProperty("functions", out JsonElement FunctionsElement))
					{
						// The one header line: the NameRef table FunctionIndices below index into.
						foreach (JsonElement Entry in FunctionsElement.EnumerateArray())
						{
							Result.FunctionNameRefs.Add(ulong.Parse(Entry.GetString()));
						}
					}
				}
				catch (Exception Ex)
				{
					++SkippedLines;
					Logger.LogDebug("Skipping unparseable line in per-test coverage sidecar {SidecarPath}: {Message}", SidecarPath, Ex.Message);
				}
			}

			if (SkippedLines > 0)
			{
				Logger.LogWarning("Skipped {SkippedLines} unparseable line(s) in per-test coverage sidecar {SidecarPath}; per-test attribution may be incomplete.", SkippedLines, SidecarPath);
			}

			return Result.FunctionNameRefs.Count > 0 ? Result : null;
		}

		/// <summary>
		/// Low 64 bits of MD5(FunctionName) - matches LLVM's IndexedInstrProf::ComputeHash/MD5Result::low(),
		/// baked into a function's __llvm_profile_data NameRef. FunctionName must be the exact PGO name;
		/// static/internal-linkage functions use a "&lt;source-path&gt;:&lt;name&gt;" form this doesn't reconstruct.
		/// </summary>
		public static ulong ComputeFunctionNameHash(string FunctionName)
		{
			byte[] Digest = MD5.HashData(Encoding.UTF8.GetBytes(FunctionName));
			// Matches MD5Result::low(): first 8 digest bytes as little-endian uint64.
			return BitConverter.ToUInt64(Digest, 0);
		}

		/// <summary>
		/// Builds NameRef -&gt; every (file, function name) candidate that hashes to it. More than one file can
		/// legitimately share a NameRef; hash collisions between different names aren't defended against.
		/// </summary>
		public static Dictionary<ulong, List<(string File, string Name)>> ResolveFunctionNames(Data SidecarData, IEnumerable<(string File, string Name)> CandidateFunctions)
		{
			Dictionary<ulong, List<(string File, string Name)>> ByHash = new Dictionary<ulong, List<(string, string)>>();
			HashSet<ulong> Wanted = new HashSet<ulong>(SidecarData.FunctionNameRefs);
			foreach ((string File, string Name) Candidate in CandidateFunctions)
			{
				ulong Hash = ComputeFunctionNameHash(Candidate.Name);
				if (!Wanted.Contains(Hash))
				{
					continue;
				}
				if (!ByHash.TryGetValue(Hash, out List<(string, string)> Matches))
				{
					Matches = new List<(string, string)>();
					ByHash[Hash] = Matches;
				}
				Matches.Add(Candidate);
			}
			return ByHash;
		}
	}
}
