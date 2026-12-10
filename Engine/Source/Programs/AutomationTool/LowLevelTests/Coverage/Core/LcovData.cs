// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// In-memory index of an lcov file's per-file line/function coverage, keyed by absolute source path.
	/// Loaded data uses the lcov's own coordinate system (line numbers as of capture time) - see
	/// <see cref="FileCoverage.TranslateToNewCoordinates"/> to shift it to current content.
	/// </summary>
	public sealed class LcovData
	{
		public sealed class FunctionRange
		{
			public int StartLine;
			// Exclusive. Bounded via BoundedLastFunctionEndLine to avoid misattributing later code to the last function.
			public int EndLine;
			public string Name;
			public long ExecutionCount;
			// Exact unless TranslateToNewCoordinates had to interpolate this function's StartLine.
			public LineMappingConfidence Confidence = LineMappingConfidence.Exact;
			// Confidence of the *next* function's StartLine (EndLine's source) - Confidence alone can miss a
			// neighboring function's moved/renamed code silently absorbed at the far boundary.
			public LineMappingConfidence EndLineConfidence = LineMappingConfidence.Exact;
		}

		// Fallback span (lines) for a file's last function's end when only one function start exists to derive
		// a gap from. Arbitrary; biased toward under- rather than over-attributing coverage.
		private const int DefaultLastFunctionSpan = 50;

		private static int BoundedLastFunctionEndLine(IReadOnlyList<int> SortedStartLines)
		{
			int LastStart = SortedStartLines[SortedStartLines.Count - 1];
			int MaxObservedGap = 0;
			for (int Idx = 1; Idx < SortedStartLines.Count; ++Idx)
			{
				MaxObservedGap = Math.Max(MaxObservedGap, SortedStartLines[Idx] - SortedStartLines[Idx - 1]);
			}
			return LastStart + Math.Max(MaxObservedGap, DefaultLastFunctionSpan);
		}

		public sealed class FileCoverage
		{
			// DA: line -> hit count.
			public Dictionary<int, long> LineHits = new Dictionary<int, long>();
			// Sorted by StartLine, non-overlapping, covers the whole file for method-level fallback.
			public List<FunctionRange> Functions = new List<FunctionRange>();

			/// <summary>
			/// Returns a new FileCoverage with LineHits keys and Functions.StartLine translated through
			/// <paramref name="OldToNew"/> (from <see cref="DiffUtils.BuildOldToNewLineMapping"/>). Unmapped
			/// lines are dropped; unmapped function starts are interpolated from the nearest mapped line and
			/// marked <see cref="LineMappingConfidence.Interpolated"/>.
			/// </summary>
			/// <param name="DriftRatio">
			/// Worse of <paramref name="LineDriftRatio"/> and the function-start drift ratio (unmapped
			/// FN: starts / total functions) - a file can drift badly in either dimension independently,
			/// so callers that need one file-wide number should distrust it if either does.
			/// </param>
			/// <param name="LineDriftRatio">
			/// Fraction of this file's DA: lines with no entry in <paramref name="OldToNew"/> - i.e.
			/// unmappable since capture. Kept separate from the function-start ratio: blending the two
			/// into one count let a function-heavy file's large FN: denominator dilute a genuinely high
			/// per-line drift down under MaxTrustedDriftRatio. 0.0 if this file has no DA: records at all
			/// (method-only lcov) - callers should fall back to DriftRatio in that case.
			/// </param>
			public FileCoverage TranslateToNewCoordinates(Dictionary<int, int> OldToNew, out double DriftRatio, out double LineDriftRatio)
			{
				FileCoverage Translated = new FileCoverage();

				int KnownLineCount = 0, UnmappedLineCount = 0;
				int KnownFunctionCount = 0, UnmappedFunctionCount = 0;

				foreach (KeyValuePair<int, long> Entry in LineHits)
				{
					++KnownLineCount;
					if (OldToNew.TryGetValue(Entry.Key, out int NewLine))
					{
						// Keep the max if two old lines somehow map to the same new line.
						if (!Translated.LineHits.TryGetValue(NewLine, out long Existing) || Entry.Value > Existing)
						{
							Translated.LineHits[NewLine] = Entry.Value;
						}
					}
					else
					{
						++UnmappedLineCount;
					}
				}

				// Sorted pairs for interpolating unmapped function starts below.
				List<(int OldLine, int NewLine)> KnownPairs = OldToNew
					.Select(Pair => (OldLine: Pair.Key, NewLine: Pair.Value))
					.OrderBy(Pair => Pair.OldLine)
					.ToList();

				List<(string Name, int NewStart, long ExecutionCount, LineMappingConfidence Confidence)> TranslatedStarts =
					new List<(string, int, long, LineMappingConfidence)>();
				foreach (FunctionRange Fn in Functions)
				{
					++KnownFunctionCount;
					bool Exact = OldToNew.ContainsKey(Fn.StartLine);
					if (!Exact)
					{
						++UnmappedFunctionCount;
					}
					int NewStart = TranslateLine(Fn.StartLine, OldToNew, KnownPairs);
					TranslatedStarts.Add((Fn.Name, NewStart, Fn.ExecutionCount, Exact ? LineMappingConfidence.Exact : LineMappingConfidence.Interpolated));
				}

				// Defensive sort in case interpolation reordered start lines.
				TranslatedStarts.Sort((A, B) => A.NewStart.CompareTo(B.NewStart));

				List<int> SortedNewStarts = TranslatedStarts.Select(F => F.NewStart).ToList();
				for (int Idx = 0; Idx < TranslatedStarts.Count; ++Idx)
				{
					bool HasNext = Idx + 1 < TranslatedStarts.Count;
					int EndLine = HasNext
						? TranslatedStarts[Idx + 1].NewStart
						: BoundedLastFunctionEndLine(SortedNewStarts);
					Translated.Functions.Add(new FunctionRange
					{
						StartLine = TranslatedStarts[Idx].NewStart,
						EndLine = EndLine,
						Name = TranslatedStarts[Idx].Name,
						ExecutionCount = TranslatedStarts[Idx].ExecutionCount,
						Confidence = TranslatedStarts[Idx].Confidence,
						EndLineConfidence = HasNext ? TranslatedStarts[Idx + 1].Confidence : LineMappingConfidence.Exact,
					});
				}

				LineDriftRatio = KnownLineCount > 0 ? (double)UnmappedLineCount / KnownLineCount : 0.0;
				double FunctionDriftRatio = KnownFunctionCount > 0 ? (double)UnmappedFunctionCount / KnownFunctionCount : 0.0;
				DriftRatio = Math.Max(LineDriftRatio, FunctionDriftRatio);
				return Translated;
			}

			private static int TranslateLine(int OldLine, Dictionary<int, int> OldToNew, List<(int OldLine, int NewLine)> KnownPairs)
			{
				if (OldToNew.TryGetValue(OldLine, out int Exact))
				{
					return Exact;
				}

				// No direct mapping - anchor to nearest known line, carry offset forward.
				(int OldLine, int NewLine)? Lo = null;
				(int OldLine, int NewLine)? Hi = null;
				foreach ((int PairOldLine, int PairNewLine) in KnownPairs)
				{
					if (PairOldLine <= OldLine)
					{
						Lo = (PairOldLine, PairNewLine);
					}
					else if (Hi == null)
					{
						Hi = (PairOldLine, PairNewLine);
						break;
					}
				}

				if (Lo != null)
				{
					return Lo.Value.NewLine + (OldLine - Lo.Value.OldLine);
				}
				if (Hi != null)
				{
					return Math.Max(1, Hi.Value.NewLine - (Hi.Value.OldLine - OldLine));
				}

				// No anchors anywhere in the file - fall back to the old line number.
				return OldLine;
			}
		}

		// Keyed by full path with separators normalized to '/' (see NormalizePath), case-insensitive.
		private readonly Dictionary<string, FileCoverage> _filesByPath = new Dictionary<string, FileCoverage>(StringComparer.OrdinalIgnoreCase);
		// Same values keyed by filename only, for fallback matching when absolute paths don't match exactly
		// (e.g. lcov captured on a different machine/workspace root).
		private readonly Dictionary<string, List<KeyValuePair<string, FileCoverage>>> _filesByName = new Dictionary<string, List<KeyValuePair<string, FileCoverage>>>(StringComparer.OrdinalIgnoreCase);

		public static LcovData Load(string LcovPath)
		{
			LcovData Data = new LcovData();

			string CurrentFile = null;
			FileCoverage CurrentCoverage = null;
			// FN: emission order isn't line order - buffer (line, name) pairs and sort once the record completes.
			List<(int Line, string Name)> PendingFunctionDecls = new List<(int, string)>();
			Dictionary<string, long> PendingFunctionHits = new Dictionary<string, long>(StringComparer.Ordinal);

			using (StreamReader Reader = new StreamReader(LcovPath))
			{
				string Line;
				while ((Line = Reader.ReadLine()) != null)
				{
					if (Line.StartsWith("SF:", StringComparison.Ordinal))
					{
						CurrentFile = Line.Substring(3);
						CurrentCoverage = new FileCoverage();
						PendingFunctionDecls.Clear();
						PendingFunctionHits.Clear();
					}
					else if (CurrentCoverage == null)
					{
						continue;
					}
					else if (Line.StartsWith("FN:", StringComparison.Ordinal))
					{
						int CommaIndex = Line.IndexOf(',', 3);
						if (CommaIndex < 0)
						{
							continue;
						}
						if (int.TryParse(Line.Substring(3, CommaIndex - 3), out int FnLine))
						{
							PendingFunctionDecls.Add((FnLine, Line.Substring(CommaIndex + 1)));
						}
					}
					else if (Line.StartsWith("FNDA:", StringComparison.Ordinal))
					{
						int CommaIndex = Line.IndexOf(',', 5);
						if (CommaIndex < 0)
						{
							continue;
						}
						if (long.TryParse(Line.Substring(5, CommaIndex - 5), out long HitCount))
						{
							PendingFunctionHits[Line.Substring(CommaIndex + 1)] = HitCount;
						}
					}
					else if (Line.StartsWith("DA:", StringComparison.Ordinal))
					{
						// "DA:<line>,<count>[,<checksum>]" - checksum is optional and unused here.
						int FirstComma = Line.IndexOf(',', 3);
						if (FirstComma < 0)
						{
							continue;
						}
						int SecondComma = Line.IndexOf(',', FirstComma + 1);
						string CountText = SecondComma < 0 ? Line.Substring(FirstComma + 1) : Line.Substring(FirstComma + 1, SecondComma - FirstComma - 1);

						if (int.TryParse(Line.Substring(3, FirstComma - 3), out int DaLine) &&
							long.TryParse(CountText, out long HitCount))
						{
							// Keep the max in case of a duplicate DA: for the same line.
							if (!CurrentCoverage.LineHits.TryGetValue(DaLine, out long Existing) || HitCount > Existing)
							{
								CurrentCoverage.LineHits[DaLine] = HitCount;
							}
						}
					}
					else if (Line.StartsWith("end_of_record", StringComparison.Ordinal))
					{
						if (CurrentFile != null)
						{
							FinishFile(Data, CurrentFile, CurrentCoverage, PendingFunctionDecls, PendingFunctionHits);
						}
						CurrentFile = null;
						CurrentCoverage = null;
					}
					// FNF:/FNH:/BRDA:/BRF:/BRH:/LF:/LH: are summary/branch data, unused here.
				}

				// Defend against a truncated lcov missing a final end_of_record.
				if (CurrentFile != null)
				{
					FinishFile(Data, CurrentFile, CurrentCoverage, PendingFunctionDecls, PendingFunctionHits);
				}
			}

			return Data;
		}

		private static void FinishFile(LcovData Data, string FilePath, FileCoverage Coverage,
			List<(int Line, string Name)> PendingFunctionDecls, Dictionary<string, long> PendingFunctionHits)
		{
			List<(int Line, string Name)> Sorted = PendingFunctionDecls.OrderBy(F => F.Line).ToList();
			List<int> SortedLines = Sorted.Select(F => F.Line).ToList();
			for (int Idx = 0; Idx < Sorted.Count; ++Idx)
			{
				int EndLine = Idx + 1 < Sorted.Count ? Sorted[Idx + 1].Line : BoundedLastFunctionEndLine(SortedLines);
				PendingFunctionHits.TryGetValue(Sorted[Idx].Name, out long HitCount);
				Coverage.Functions.Add(new FunctionRange
				{
					StartLine = Sorted[Idx].Line,
					EndLine = EndLine,
					Name = Sorted[Idx].Name,
					ExecutionCount = HitCount,
				});
			}

			string NormalizedPath = NormalizePath(FilePath);

			// Same file path can appear in multiple SF: blocks - merge rather than overwrite.
			if (Data._filesByPath.TryGetValue(NormalizedPath, out FileCoverage Existing))
			{
				MergeInto(Existing, Coverage);
				return;
			}

			Data._filesByPath[NormalizedPath] = Coverage;

			string FileName = Path.GetFileName(FilePath);
			if (!Data._filesByName.TryGetValue(FileName, out List<KeyValuePair<string, FileCoverage>> ByName))
			{
				ByName = new List<KeyValuePair<string, FileCoverage>>();
				Data._filesByName[FileName] = ByName;
			}
			ByName.Add(new KeyValuePair<string, FileCoverage>(NormalizedPath, Coverage));
		}

		private static void MergeInto(FileCoverage Target, FileCoverage Additional)
		{
			foreach (KeyValuePair<int, long> Entry in Additional.LineHits)
			{
				if (!Target.LineHits.TryGetValue(Entry.Key, out long Existing) || Entry.Value > Existing)
				{
					Target.LineHits[Entry.Key] = Entry.Value;
				}
			}

			foreach (FunctionRange Fn in Additional.Functions)
			{
				FunctionRange Match = Target.Functions.FirstOrDefault(F => F.StartLine == Fn.StartLine && F.Name == Fn.Name);
				if (Match != null)
				{
					Match.ExecutionCount = Math.Max(Match.ExecutionCount, Fn.ExecutionCount);
				}
				else
				{
					Target.Functions.Add(Fn);
				}
			}

			Target.Functions.Sort((A, B) => A.StartLine.CompareTo(B.StartLine));
			List<int> SortedStartLines = Target.Functions.Select(F => F.StartLine).ToList();
			for (int Idx = 0; Idx < Target.Functions.Count; ++Idx)
			{
				Target.Functions[Idx].EndLine = Idx + 1 < Target.Functions.Count
					? Target.Functions[Idx + 1].StartLine
					: BoundedLastFunctionEndLine(SortedStartLines);
			}
		}

		// Normalizes separators so forward-slash lcov entries match backslash P4 paths on Windows.
		private static string NormalizePath(string InPath) => InPath.Replace('\\', '/');

		/// <summary>
		/// Looks up coverage for a local path: exact match first, then filename + longest common path suffix
		/// (for a different machine/workspace root), requiring the suffix to extend past the filename.
		/// </summary>
		public FileCoverage FindFile(string LocalPath)
		{
			string NormalizedLocal = NormalizePath(LocalPath);

			if (_filesByPath.TryGetValue(NormalizedLocal, out FileCoverage Exact))
			{
				return Exact;
			}

			string FileName = Path.GetFileName(LocalPath);
			if (!_filesByName.TryGetValue(FileName, out List<KeyValuePair<string, FileCoverage>> Candidates) || Candidates.Count == 0)
			{
				return null;
			}

			// Require the match to extend past the filename into a parent directory, so same-named files
			// like "Utils.cpp" in unrelated modules don't false-match.
			int MinimumSuffixLength = FileName.Length + 1; // +1 for the path separator before the parent dir name
			(int Length, FileCoverage Coverage) Best = Candidates
				.Select(Candidate => (Length: CommonPathSuffixLength(NormalizedLocal, Candidate.Key), Candidate.Value))
				.OrderByDescending(Candidate => Candidate.Length)
				.FirstOrDefault();

			return Best.Length > MinimumSuffixLength ? Best.Coverage : null;
		}

		public IEnumerable<KeyValuePair<string, FileCoverage>> AllFiles => _filesByPath;

		/// <summary>
		/// Merges another lcov's coverage into this one in place: combines hit counts for shared files
		/// (see <see cref="MergeInto"/>) and adds files only in <paramref name="Other"/>.
		/// </summary>
		public void MergeFrom(LcovData Other)
		{
			foreach (KeyValuePair<string, FileCoverage> Entry in Other._filesByPath)
			{
				if (_filesByPath.TryGetValue(Entry.Key, out FileCoverage Existing))
				{
					MergeInto(Existing, Entry.Value);
					continue;
				}

				_filesByPath[Entry.Key] = Entry.Value;

				string FileName = Path.GetFileName(Entry.Key);
				if (!_filesByName.TryGetValue(FileName, out List<KeyValuePair<string, FileCoverage>> ByName))
				{
					ByName = new List<KeyValuePair<string, FileCoverage>>();
					_filesByName[FileName] = ByName;
				}
				ByName.Add(new KeyValuePair<string, FileCoverage>(Entry.Key, Entry.Value));
			}
		}

		/// <summary>Writes this data back out as an lcov file (SF:/FN:/FNDA:/DA:/FNF:/FNH:/LF:/LH:, no branch data).</summary>
		public void WriteTo(string OutputPath)
		{
			using (StreamWriter Writer = new StreamWriter(OutputPath, append: false))
			{
				foreach (KeyValuePair<string, FileCoverage> Entry in _filesByPath.OrderBy(Pair => Pair.Key, StringComparer.OrdinalIgnoreCase))
				{
					FileCoverage Coverage = Entry.Value;
					List<FunctionRange> Functions = Coverage.Functions.OrderBy(Fn => Fn.StartLine).ToList();

					Writer.WriteLine("SF:{0}", Entry.Key);
					foreach (FunctionRange Fn in Functions)
					{
						Writer.WriteLine("FN:{0},{1}", Fn.StartLine, Fn.Name);
					}
					foreach (FunctionRange Fn in Functions)
					{
						Writer.WriteLine("FNDA:{0},{1}", Fn.ExecutionCount, Fn.Name);
					}
					Writer.WriteLine("FNF:{0}", Functions.Count);
					Writer.WriteLine("FNH:{0}", Functions.Count(Fn => Fn.ExecutionCount > 0));

					foreach (KeyValuePair<int, long> LineEntry in Coverage.LineHits.OrderBy(Pair => Pair.Key))
					{
						Writer.WriteLine("DA:{0},{1}", LineEntry.Key, LineEntry.Value);
					}
					Writer.WriteLine("LF:{0}", Coverage.LineHits.Count);
					Writer.WriteLine("LH:{0}", Coverage.LineHits.Values.Count(Hits => Hits > 0));

					Writer.WriteLine("BRF:0");
					Writer.WriteLine("BRH:0");
					Writer.WriteLine("end_of_record");
				}
			}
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
