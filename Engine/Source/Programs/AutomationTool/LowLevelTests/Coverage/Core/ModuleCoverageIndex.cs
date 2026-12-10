// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using Microsoft.Extensions.Logging;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Builds/reads "module-coverage-index.json": maps each source file, per function, to every module whose
	/// per-module coverage run actually executed that function - a merged coverage.lcov can't answer this since
	/// merging discards which per-module build a DA:/FNDA: record came from.
	///
	/// Function-level so SelectCoverageModules only pulls in a module whose test actually calls the changed
	/// function. Lines outside any known function fall under <see cref="FileLevelKey"/> instead. CL-stamped
	/// like coverage.lcov.meta.json.
	/// </summary>
	public static class ModuleCoverageIndex
	{
		public const string FileName = "module-coverage-index.json";

		/// <summary>Bucket for a changed line outside any known function range - see AddModuleCoverage.</summary>
		public const string FileLevelKey = "(file)";

		/// <summary>
		/// Loads one module's per-module lcov and folds its covered functions into FileToFunctionModules, in
		/// place. A function counts as covered if its FNDA: execution count is nonzero; a DA: line hit outside
		/// any function range counts under FileLevelKey instead.
		///
		/// If SidecarPath resolves (method-only coverage only - full-coverage FN: names are demangled and
		/// won't hash-match), also folds per-test coverage into FileToFunctionTests and each sidecar test's
		/// owning module (from its defining file, not Module) into TestToModules. Left untouched otherwise.
		/// </summary>
		public static void AddModuleCoverage(string Module, string PerModuleLcovPath, string SidecarPath,
			Dictionary<string, Dictionary<string, SortedSet<string>>> FileToFunctionModules,
			Dictionary<string, Dictionary<string, SortedSet<string>>> FileToFunctionTests,
			Dictionary<string, SortedSet<string>> TestToModules, ILogger Logger)
		{
			if (!File.Exists(PerModuleLcovPath))
			{
				return;
			}

			LcovData ModuleCoverage;
			try
			{
				ModuleCoverage = LcovData.Load(PerModuleLcovPath);
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not load per-module lcov for '{Module}' at {PerModuleLcovPath}: {Message}", Module, PerModuleLcovPath, Ex.ToString());
				return;
			}

			PerTestCoverageSidecar.Data SidecarData = PerTestCoverageSidecar.TryLoad(SidecarPath, Logger);
			Dictionary<ulong, List<(string File, string Name)>> NameRefToLocations = null;
			if (SidecarData != null)
			{
				List<(string File, string Name)> Candidates = new List<(string, string)>();
				foreach (KeyValuePair<string, LcovData.FileCoverage> Entry in ModuleCoverage.AllFiles)
				{
					foreach (LcovData.FunctionRange Fn in Entry.Value.Functions)
					{
						Candidates.Add((Entry.Key, Fn.Name));
					}
				}
				NameRefToLocations = PerTestCoverageSidecar.ResolveFunctionNames(SidecarData, Candidates);
			}

			foreach (KeyValuePair<string, LcovData.FileCoverage> Entry in ModuleCoverage.AllFiles)
			{
				LcovData.FileCoverage FileCov = Entry.Value;

				foreach (LcovData.FunctionRange Fn in FileCov.Functions)
				{
					if (Fn.ExecutionCount > 0)
					{
						AddHit(FileToFunctionModules, Entry.Key, Fn.Name, Module);
					}
				}

				// DA: hits outside any function range (e.g. globals) still need a bucket to match against.
				foreach (KeyValuePair<int, long> LineHit in FileCov.LineHits)
				{
					if (LineHit.Value <= 0)
					{
						continue;
					}
					bool InsideFunction = FileCov.Functions.Any(Fn => LineHit.Key >= Fn.StartLine && LineHit.Key < Fn.EndLine);
					if (!InsideFunction)
					{
						AddHit(FileToFunctionModules, Entry.Key, FileLevelKey, Module);
					}
				}
			}

			if (SidecarData == null)
			{
				return;
			}

			// Function index -> every (file, function) it resolved to, so each test's FunctionIndices can be
			// turned back into file/function keys below without redoing the hash lookup per test.
			Dictionary<int, List<(string File, string Name)>> FunctionIndexToLocations = new Dictionary<int, List<(string, string)>>();
			for (int Index = 0; Index < SidecarData.FunctionNameRefs.Count; ++Index)
			{
				if (NameRefToLocations.TryGetValue(SidecarData.FunctionNameRefs[Index], out List<(string, string)> Locations))
				{
					FunctionIndexToLocations[Index] = Locations;
				}
			}

			foreach (PerTestCoverageSidecar.TestEntry Test in SidecarData.Tests)
			{
				// A test's own module comes from its defining file (Test.TestFile), not Module - Module is
				// just whichever per-module build happened to compile this test in. Falls back to Module if
				// TestFile is absent or its module can't be extracted from its path.
				string TestModule = Test.TestFile != null ? ModulePathUtils.ExtractModuleName(Test.TestFile) : null;
				AddSetEntry(TestToModules, Test.TestName, TestModule ?? Module);

				// bImpure: a module finished loading mid-test, so some FunctionIndices may be its startup
				// wiring rather than this test's own coverage - skip per-test attribution entirely rather
				// than risk crediting boot noise. TestToModules above is unaffected.
				if (Test.bImpure)
				{
					continue;
				}

				foreach (int FunctionIndex in Test.FunctionIndices)
				{
					if (!FunctionIndexToLocations.TryGetValue(FunctionIndex, out List<(string File, string Name)> Locations))
					{
						continue;
					}
					foreach ((string File, string Name) Location in Locations)
					{
						AddHit(FileToFunctionTests, Location.File, Location.Name, Test.TestName);
					}
				}
			}
		}

		private static void AddHit(Dictionary<string, Dictionary<string, SortedSet<string>>> FileToFunctionModules,
			string FilePath, string FunctionKey, string Module)
		{
			if (!FileToFunctionModules.TryGetValue(FilePath, out Dictionary<string, SortedSet<string>> FunctionsForFile))
			{
				FunctionsForFile = new Dictionary<string, SortedSet<string>>(StringComparer.Ordinal);
				FileToFunctionModules[FilePath] = FunctionsForFile;
			}

			AddSetEntry(FunctionsForFile, FunctionKey, Module);
		}

		/// <summary>Adds Value to Map[Key], creating the SortedSet on first use. Shared by AddHit and TestToModules.</summary>
		private static void AddSetEntry(Dictionary<string, SortedSet<string>> Map, string Key, string Value)
		{
			if (!Map.TryGetValue(Key, out SortedSet<string> Values))
			{
				Values = new SortedSet<string>(StringComparer.OrdinalIgnoreCase);
				Map[Key] = Values;
			}
			Values.Add(Value);
		}

		/// <summary>
		/// Writes the file/function-to-covering-modules map (plus, if non-empty, the tests and test-modules
		/// maps) to OutputPath, CL-stamped if known. The test maps are omitted entirely when no test
		/// attribution was resolved, so a consumer can tell "not attempted" from "attempted, nothing covered".
		/// </summary>
		public static void WriteTo(string OutputPath, Dictionary<string, Dictionary<string, SortedSet<string>>> FileToFunctionModules,
			Dictionary<string, Dictionary<string, SortedSet<string>>> FileToFunctionTests,
			Dictionary<string, SortedSet<string>> TestToModules, int? Changelist)
		{
			using MemoryStream Stream = new MemoryStream();
			using (Utf8JsonWriter Writer = new Utf8JsonWriter(Stream, new JsonWriterOptions { Indented = true }))
			{
				Writer.WriteStartObject();
				if (Changelist != null)
				{
					Writer.WriteNumber("changelist", Changelist.Value);
				}

				WriteFunctionMap(Writer, "files", FileToFunctionModules);
				if (FileToFunctionTests != null && FileToFunctionTests.Count > 0)
				{
					WriteFunctionMap(Writer, "testsByFunction", FileToFunctionTests);
				}
				if (TestToModules != null && TestToModules.Count > 0)
				{
					WriteTestModulesMap(Writer, TestToModules);
				}

				Writer.WriteEndObject();
			}

			File.WriteAllBytes(OutputPath, Stream.ToArray());
		}

		/// <summary>Writes "testModules": test name -&gt; [module, ...], sorted like WriteFunctionMap.</summary>
		private static void WriteTestModulesMap(Utf8JsonWriter Writer, Dictionary<string, SortedSet<string>> TestToModules)
		{
			Writer.WriteStartObject("testModules");
			foreach (KeyValuePair<string, SortedSet<string>> Entry in TestToModules.OrderBy(Pair => Pair.Key, StringComparer.Ordinal))
			{
				Writer.WriteStartArray(Entry.Key);
				foreach (string Module in Entry.Value)
				{
					Writer.WriteStringValue(Module);
				}
				Writer.WriteEndArray();
			}
			Writer.WriteEndObject();
		}

		/// <summary>Writes one file -&gt; function -&gt; [string, ...] map as PropertyName's object value.</summary>
		private static void WriteFunctionMap(Utf8JsonWriter Writer, string PropertyName, Dictionary<string, Dictionary<string, SortedSet<string>>> FileToFunctionValues)
		{
			Writer.WriteStartObject(PropertyName);
			foreach (KeyValuePair<string, Dictionary<string, SortedSet<string>>> FileEntry in FileToFunctionValues.OrderBy(Pair => Pair.Key, StringComparer.OrdinalIgnoreCase))
			{
				Writer.WriteStartObject(FileEntry.Key);
				foreach (KeyValuePair<string, SortedSet<string>> FunctionEntry in FileEntry.Value.OrderBy(Pair => Pair.Key, StringComparer.Ordinal))
				{
					Writer.WriteStartArray(FunctionEntry.Key);
					foreach (string Value in FunctionEntry.Value)
					{
						Writer.WriteStringValue(Value);
					}
					Writer.WriteEndArray();
				}
				Writer.WriteEndObject();
			}
			Writer.WriteEndObject();
		}
	}

	/// <summary>
	/// In-memory, lookup-ready view of a loaded module-coverage-index.json. Mirrors LcovData's exact-path-
	/// then-filename-suffix matching for a different machine/workspace root.
	/// </summary>
	public sealed class ModuleCoverageIndexData
	{
		public int? Changelist;

		// One (byPath, byName) pair per top-level map the index carries - "files" (always present) and
		// "testsByFunction" (method-only builds only). Same shape, so Find below serves both.
		private sealed class FunctionMap
		{
			public readonly Dictionary<string, Dictionary<string, List<string>>> ByPath = new Dictionary<string, Dictionary<string, List<string>>>(StringComparer.OrdinalIgnoreCase);
			public readonly Dictionary<string, List<KeyValuePair<string, Dictionary<string, List<string>>>>> ByName = new Dictionary<string, List<KeyValuePair<string, Dictionary<string, List<string>>>>>(StringComparer.OrdinalIgnoreCase);
		}

		private readonly FunctionMap _files = new FunctionMap();

		// Null when the index was written without any per-test attribution (e.g. every run that produced
		// it was full-coverage, not method-only) - see FindTests.
		private FunctionMap _testsByFunction;

		// Test name -> module(s) that ran it; no path/name matching needed since the name is the key. Null
		// when the index has no "testModules" section; can diverge from _testsByFunction (e.g. impure tests).
		private Dictionary<string, List<string>> _testModules;

		public static ModuleCoverageIndexData Load(string InputPath)
		{
			ModuleCoverageIndexData Data = new ModuleCoverageIndexData();

			using JsonDocument Doc = JsonDocument.Parse(File.ReadAllText(InputPath));
			if (Doc.RootElement.TryGetProperty("changelist", out JsonElement ChangelistElement) && ChangelistElement.TryGetInt32(out int Changelist))
			{
				Data.Changelist = Changelist;
			}

			if (Doc.RootElement.TryGetProperty("files", out JsonElement FilesElement))
			{
				LoadFunctionMap(FilesElement, Data._files);
			}

			if (Doc.RootElement.TryGetProperty("testsByFunction", out JsonElement TestsElement))
			{
				Data._testsByFunction = new FunctionMap();
				LoadFunctionMap(TestsElement, Data._testsByFunction);
			}

			if (Doc.RootElement.TryGetProperty("testModules", out JsonElement TestModulesElement))
			{
				Data._testModules = new Dictionary<string, List<string>>(StringComparer.Ordinal);
				foreach (JsonProperty TestProperty in TestModulesElement.EnumerateObject())
				{
					Data._testModules[TestProperty.Name] = TestProperty.Value.EnumerateArray().Select(Element => Element.GetString()).ToList();
				}
			}

			return Data;
		}

		private static void LoadFunctionMap(JsonElement FilesElement, FunctionMap Map)
		{
			foreach (JsonProperty FileProperty in FilesElement.EnumerateObject())
			{
				string NormalizedPath = FileProperty.Name.Replace('\\', '/');

				Dictionary<string, List<string>> FunctionsForFile = new Dictionary<string, List<string>>(StringComparer.Ordinal);
				foreach (JsonProperty FunctionProperty in FileProperty.Value.EnumerateObject())
				{
					FunctionsForFile[FunctionProperty.Name] = FunctionProperty.Value.EnumerateArray().Select(Element => Element.GetString()).ToList();
				}

				Map.ByPath[NormalizedPath] = FunctionsForFile;

				string FileName = Path.GetFileName(NormalizedPath);
				if (!Map.ByName.TryGetValue(FileName, out List<KeyValuePair<string, Dictionary<string, List<string>>>> ByName))
				{
					ByName = new List<KeyValuePair<string, Dictionary<string, List<string>>>>();
					Map.ByName[FileName] = ByName;
				}
				ByName.Add(new KeyValuePair<string, Dictionary<string, List<string>>>(NormalizedPath, FunctionsForFile));
			}
		}

		/// <summary>
		/// Modules whose coverage run executed FunctionName in LocalPath, or - if FunctionName is null -
		/// modules that hit LocalPath outside any function (see <see cref="ModuleCoverageIndex.FileLevelKey"/>).
		/// Empty if not indexed.
		/// </summary>
		public IReadOnlyList<string> FindModules(string LocalPath, string FunctionName)
		{
			return Find(_files, LocalPath, FunctionName);
		}

		/// <summary>
		/// Tests known to have executed FunctionName in LocalPath. Always empty if this index has no
		/// "testsByFunction" section - check <see cref="HasTestAttribution"/> to distinguish that from
		/// "attempted, nothing covered".
		/// </summary>
		public IReadOnlyList<string> FindTests(string LocalPath, string FunctionName)
		{
			return _testsByFunction == null ? Array.Empty<string>() : Find(_testsByFunction, LocalPath, FunctionName);
		}

		/// <summary>Whether this index carries any per-test attribution at all - see <see cref="FindTests"/>.</summary>
		public bool HasTestAttribution => _testsByFunction != null;

		/// <summary>
		/// Module(s) recorded as owning TestName: primarily the module inferred from the test's own defining
		/// file, falling back to whichever module's build compiled/ran it. Empty if no "testModules" section.
		/// </summary>
		public IReadOnlyList<string> FindTestModules(string TestName)
		{
			return _testModules != null && _testModules.TryGetValue(TestName, out List<string> Modules) ? Modules : Array.Empty<string>();
		}

		private static IReadOnlyList<string> Find(FunctionMap Map, string LocalPath, string FunctionName)
		{
			string Key = FunctionName ?? ModuleCoverageIndex.FileLevelKey;
			string NormalizedLocal = LocalPath.Replace('\\', '/');

			if (Map.ByPath.TryGetValue(NormalizedLocal, out Dictionary<string, List<string>> Exact))
			{
				return Exact.TryGetValue(Key, out List<string> ExactMatches) ? ExactMatches : Array.Empty<string>();
			}

			string FileName = Path.GetFileName(LocalPath);
			if (!Map.ByName.TryGetValue(FileName, out List<KeyValuePair<string, Dictionary<string, List<string>>>> Candidates) || Candidates.Count == 0)
			{
				return Array.Empty<string>();
			}

			// Same "shared parent directory, not just filename" requirement as LcovData.FindFile, so two
			// modules' same-named "Utils.cpp" don't false-match.
			int MinimumSuffixLength = FileName.Length + 1;
			(int Length, Dictionary<string, List<string>> Functions) Best = Candidates
				.Select(Candidate => (Length: CommonPathSuffixLength(NormalizedLocal, Candidate.Key), Candidate.Value))
				.OrderByDescending(Candidate => Candidate.Length)
				.FirstOrDefault();

			if (Best.Length <= MinimumSuffixLength || Best.Functions == null)
			{
				return Array.Empty<string>();
			}

			return Best.Functions.TryGetValue(Key, out List<string> Matches) ? Matches : Array.Empty<string>();
		}

		private static int CommonPathSuffixLength(string A, string B)
		{
			int Length = 0;
			int AIdx = A.Length - 1, BIdx = B.Length - 1;
			while (AIdx >= 0 && BIdx >= 0 && char.ToLowerInvariant(A[AIdx]) == char.ToLowerInvariant(B[BIdx]))
			{
				--AIdx; --BIdx; ++Length;
			}
			return Length;
		}
	}
}
