// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using AutomationTool;
using Microsoft.Extensions.Logging;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>Whether a translated function's StartLine landed on an exact mapped line or was interpolated.</summary>
	public enum LineMappingConfidence
	{
		// StartLine itself was an unchanged context line in the drift diff - exact old-to-new mapping.
		Exact,
		// StartLine had no direct mapping (e.g. signature changed since capture); anchored to nearest
		// known line with offset carried forward - the resulting range may be wrong.
		Interpolated,
	}

	/// <summary>Shared unified-diff plumbing: runs "p4 diff" and parses hunk headers, for finding
	/// changed lines (zero context) or building an old-to-new line mapping (full context).</summary>
	public static class DiffUtils
	{
		// Effectively unlimited context, so diffs never truncate.
		private const int FullContextLines = 999999;

		/// <summary>Every new-file line number a "p4 diff" hunk header reports as added/changed.</summary>
		/// <param name="LocalPath">The local file to diff.</param>
		/// <param name="AtChangelist">If set, diffs against the file's revision at this CL instead of
		/// "have". Null diffs against have.</param>
		public static SortedSet<int> GetChangedLinesFromDiff(string LocalPath, int? AtChangelist, ILogger Logger)
		{
			SortedSet<int> ChangedLines = new SortedSet<int>();

			string DiffTarget = AtChangelist != null ? string.Format("\"{0}@{1}\"", LocalPath, AtChangelist.Value) : string.Format("\"{0}\"", LocalPath);
			string CommandLine = string.Format("diff -du0 {0}", DiffTarget);
			IProcessResult Result = CommandUtils.P4.P4(CommandLine, AllowSpew: false);

			if (Result.ExitCode != 0)
			{
				Logger.LogWarning("p4 diff failed for {LocalPath} (exit code {ExitCode}); treating as unchanged.", LocalPath, Result.ExitCode);
				return ChangedLines;
			}

			foreach (Hunk H in ParseHunks(Result.Output))
			{
				for (int LineNumber = H.NewStart; LineNumber < H.NewStart + H.NewCount; ++LineNumber)
				{
					ChangedLines.Add(LineNumber);
				}
			}

			return ChangedLines;
		}

		/// <summary>Same as <see cref="GetChangedLinesFromDiff"/> but diffs the depot file at two
		/// changes directly ("p4 diff2") - for a submitted CL, where "have" already includes the change.</summary>
		public static SortedSet<int> GetChangedLinesFromDiff2(string DepotFile, int OldChange, int NewChange, ILogger Logger)
		{
			SortedSet<int> ChangedLines = new SortedSet<int>();

			if (OldChange < 1)
			{
				// Change 0 isn't diffable; return empty rather than fail. First-revision adds route
				// through the caller's IsNewFile path - this only covers edge cases like a re-add.
				return ChangedLines;
			}

			if (CommandUtils.LoreEnabled)
			{
				return GetLoreChangedLines(CommandUtils.SourceControl.ReadText(DepotFile, SourceRevision.AtChange(OldChange)), CommandUtils.SourceControl.ReadText(DepotFile, SourceRevision.AtChange(NewChange)));
			}

			string CommandLine = string.Format("diff2 -du0 \"{0}@{1}\" \"{0}@{2}\"", DepotFile, OldChange, NewChange);
			IProcessResult Result = CommandUtils.P4.P4(CommandLine, AllowSpew: false);

			if (Result.ExitCode != 0)
			{
				Logger.LogWarning("p4 diff2 failed for {DepotFile}@{OldChange}->@{NewChange} (exit code {ExitCode}); treating as unchanged.", DepotFile, OldChange, NewChange, Result.ExitCode);
				return ChangedLines;
			}

			foreach (Hunk H in ParseHunks(Result.Output))
			{
				for (int LineNumber = H.NewStart; LineNumber < H.NewStart + H.NewCount; ++LineNumber)
				{
					ChangedLines.Add(LineNumber);
				}
			}

			return ChangedLines;
		}

		/// <summary>Maps old-file line numbers (as of DepotFile@AtChangelist) to current local line
		/// numbers via a full-context diff. Null if the diff fails; callers fall back to untranslated lookups.</summary>
		/// <param name="IsIdentical">True if the diff succeeded and found zero hunks - the file is
		/// byte-identical to DepotFile@AtChangelist, so old and new line numbers are the same (zero
		/// drift). Without this, an empty result is indistinguishable from "every line unmapped".</param>
		public static Dictionary<int, int> BuildOldToNewLineMapping(string DepotFile, int AtChangelist, ILogger Logger, out bool IsIdentical)
		{
			IsIdentical = false;

			if (CommandUtils.LoreEnabled)
			{
				string OldText = CommandUtils.SourceControl.ReadText(DepotFile, SourceRevision.AtChange(AtChangelist));
				string NewText = CommandUtils.ReadAllText(CommandUtils.CombinePaths(CommandUtils.CmdEnv.LocalRoot, DepotFile.Substring(CommandUtils.CurrentDepotBranch.Length + 1)));
				return BuildLoreLineMapping(OldText, NewText, out IsIdentical);
			}

			string CommandLine = string.Format("diff -du{0} \"{1}@{2}\"", FullContextLines, DepotFile, AtChangelist);
			IProcessResult Result = CommandUtils.P4.P4(CommandLine, AllowSpew: false);

			if (Result.ExitCode != 0)
			{
				Logger.LogDebug("Could not diff {DepotFile} against CL {CL} to build a line mapping (exit code {ExitCode}); coverage data for this file won't be translated.", DepotFile, AtChangelist, Result.ExitCode);
				return null;
			}

			List<Hunk> Hunks = ParseHunks(Result.Output);
			if (Hunks.Count == 0)
			{
				// No hunks from a successful diff means the file hasn't changed since AtChangelist -
				// zero drift, not "everything unmapped".
				IsIdentical = true;
				return new Dictionary<int, int>();
			}

			Dictionary<int, int> OldToNew = new Dictionary<int, int>();
			int OldCursor = 1, NewCursor = 1;

			foreach (Hunk H in Hunks)
			{
				// Gap before this hunk: unchanged lines with no body (shouldn't happen with full context;
				// handled generically anyway).
				int GapLen = Math.Min(H.OldStart - OldCursor, H.NewStart - NewCursor);
				for (int Offset = 0; Offset < GapLen; ++Offset)
				{
					OldToNew[OldCursor + Offset] = NewCursor + Offset;
				}
				OldCursor = H.OldStart;
				NewCursor = H.NewStart;

				if (H.BodyLines.Count == 0)
				{
					// Zero-context hunk (shouldn't occur with FullContextLines, handled defensively) -
					// no mapping knowable.
					OldCursor = H.OldStart + H.OldCount;
					NewCursor = H.NewStart + H.NewCount;
					continue;
				}

				foreach ((char Prefix, string _) in H.BodyLines)
				{
					switch (Prefix)
					{
						case ' ':
							OldToNew[OldCursor] = NewCursor;
							++OldCursor; ++NewCursor;
							break;
						case '-':
							++OldCursor;
							break;
						case '+':
							++NewCursor;
							break;
					}
				}
			}

			return OldToNew;
		}

		/// <summary>Lore: the new-file line numbers that are added or changed between the two texts.</summary>
		private static SortedSet<int> GetLoreChangedLines(string OldText, string NewText)
		{
			SortedSet<int> ChangedLines = new SortedSet<int>();
			int NewLine = 0;
			foreach ((char Op, string _) in DiffLines(SplitLines(OldText), SplitLines(NewText)))
			{
				if (Op != '-')
				{
					++NewLine;
				}
				if (Op == '+')
				{
					ChangedLines.Add(NewLine);
				}
			}
			return ChangedLines;
		}

		/// <summary>Lore: the old-to-new line mapping between the two texts; empty with IsIdentical set when they are equal.</summary>
		private static Dictionary<int, int> BuildLoreLineMapping(string OldText, string NewText, out bool IsIdentical)
		{
			Dictionary<int, int> OldToNew = new Dictionary<int, int>();
			IsIdentical = true;
			int OldLine = 0;
			int NewLine = 0;
			foreach ((char Op, string _) in DiffLines(SplitLines(OldText), SplitLines(NewText)))
			{
				if (Op != '+')
				{
					++OldLine;
				}
				if (Op != '-')
				{
					++NewLine;
				}
				if (Op == ' ')
				{
					OldToNew[OldLine] = NewLine;
				}
				else
				{
					IsIdentical = false;
				}
			}
			return IsIdentical ? new Dictionary<int, int>() : OldToNew;
		}

		private static string[] SplitLines(string Text)
		{
			if (string.IsNullOrEmpty(Text))
			{
				return Array.Empty<string>();
			}
			string Normalized = Text.Replace("\r", "", StringComparison.Ordinal);
			return (Normalized.EndsWith('\n') ? Normalized.Substring(0, Normalized.Length - 1) : Normalized).Split('\n');
		}

		/// <summary>Myers shortest edit script: ' ' keep, '-' delete from A, '+' insert from B, in order.</summary>
		private static List<(char Op, string Line)> DiffLines(string[] A, string[] B)
		{
			int N = A.Length;
			int M = B.Length;
			int Max = N + M;
			int Offset = Max + 1;
			int[] V = new int[2 * Max + 3];

			// Trace[D] = V[-D-1..D+1] before step D (only the slice backtracking reads, so memory is O(D^2))
			List<int[]> Trace = new List<int[]>();
			bool bDone = Max == 0;
			for (int D = 0; !bDone; D++)
			{
				int[] Slice = new int[2 * D + 3];
				Array.Copy(V, Offset - D - 1, Slice, 0, Slice.Length);
				Trace.Add(Slice);
				for (int K = -D; K <= D; K += 2)
				{
					int X = (K == -D || (K != D && V[Offset + K - 1] < V[Offset + K + 1])) ? V[Offset + K + 1] : V[Offset + K - 1] + 1;
					int Y = X - K;
					while (X < N && Y < M && A[X] == B[Y])
					{
						X++;
						Y++;
					}
					V[Offset + K] = X;
					if (X >= N && Y >= M)
					{
						bDone = true;
						break;
					}
				}
			}

			List<(char Op, string Line)> Script = new List<(char Op, string Line)>();
			int CurX = N;
			int CurY = M;
			for (int D = Trace.Count - 1; D >= 0; D--)
			{
				int[] Slice = Trace[D];
				int K = CurX - CurY;
				int PrevK = (K == -D || (K != D && Slice[K - 1 + D + 1] < Slice[K + 1 + D + 1])) ? K + 1 : K - 1;
				int PrevX = Slice[PrevK + D + 1];
				int PrevY = PrevX - PrevK;
				while (CurX > PrevX && CurY > PrevY)
				{
					Script.Add((' ', A[CurX - 1]));
					CurX--;
					CurY--;
				}
				if (D > 0)
				{
					Script.Add(CurX == PrevX ? ('+', B[CurY - 1]) : ('-', A[CurX - 1]));
				}
				CurX = PrevX;
				CurY = PrevY;
			}
			Script.Reverse();
			return Script;
		}

		private struct Hunk
		{
			public int OldStart, OldCount;
			public int NewStart, NewCount;
			public List<(char Prefix, string Text)> BodyLines;
		}

		// Parses "p4 diff -du..." output into hunks (body lines for full context, header counts only
		// for zero context). Malformed "@@" headers are dropped rather than aborting the whole diff.
		private static List<Hunk> ParseHunks(string DiffOutput)
		{
			List<Hunk> Hunks = new List<Hunk>();
			Hunk? Current = null;

			foreach (string RawLine in DiffOutput.Split('\n'))
			{
				string Line = RawLine.TrimEnd('\r');

				// Preamble ("--- a/x", "+++ b/x") only appears before the first hunk; once a hunk is
				// open, a line starting with "---"/"+++ " is body content (e.g. C++ "+++ x;") and must not be dropped.
				if (!Current.HasValue && (Line.StartsWith("--- ", StringComparison.Ordinal) || Line.StartsWith("+++ ", StringComparison.Ordinal)))
				{
					continue;
				}

				if (Line.StartsWith("@@", StringComparison.Ordinal))
				{
					if (Current.HasValue)
					{
						Hunks.Add(Current.Value);
					}
					Current = ParseHunkHeader(Line);
					continue;
				}

				if (!Current.HasValue)
				{
					continue;
				}

				if (Line.StartsWith("\\", StringComparison.Ordinal))
				{
					// Not content - skip.
					continue;
				}

				if (Line.Length == 0)
				{
					continue;
				}

				char LinePrefix = Line[0];
				if (LinePrefix != '+' && LinePrefix != '-' && LinePrefix != ' ')
				{
					// Unexpected content - treat as context rather than miscount cursors.
					LinePrefix = ' ';
				}

				Hunk H = Current.Value;
				H.BodyLines.Add((LinePrefix, Line.Length > 1 ? Line.Substring(1) : string.Empty));
				Current = H;
			}

			if (Current.HasValue)
			{
				Hunks.Add(Current.Value);
			}

			return Hunks;
		}

		/// <summary>Parses "@@ -oldStart[,oldCount] +newStart[,newCount] @@..."; returns null on
		/// mismatch rather than throwing, so one malformed hunk doesn't abort the whole diff.</summary>
		private static Hunk? ParseHunkHeader(string Line)
		{
			int FirstAt = Line.IndexOf("@@", StringComparison.Ordinal);
			int SecondAt = Line.IndexOf("@@", FirstAt + 2, StringComparison.Ordinal);
			string Inner = SecondAt >= 0 ? Line.Substring(FirstAt + 2, SecondAt - (FirstAt + 2)) : Line.Substring(FirstAt + 2);

			string[] Parts = Inner.Trim().Split(' ', StringSplitOptions.RemoveEmptyEntries);
			if (Parts.Length < 2
				|| !TryParseRange(Parts[0].TrimStart('-'), out int OldStart, out int OldCount)
				|| !TryParseRange(Parts[1].TrimStart('+'), out int NewStart, out int NewCount))
			{
				return null;
			}

			return new Hunk
			{
				OldStart = OldStart,
				OldCount = OldCount,
				NewStart = NewStart,
				NewCount = NewCount,
				BodyLines = new List<(char, string)>(),
			};
		}

		private static bool TryParseRange(string Spec, out int Start, out int Count)
		{
			int CommaIndex = Spec.IndexOf(',');
			if (CommaIndex < 0)
			{
				// Compact form for count == 1 ("@@ -N +M @@", no comma).
				Count = 1;
				return int.TryParse(Spec, out Start);
			}
			Count = 0;
			return int.TryParse(Spec.Substring(0, CommaIndex), out Start)
				&& int.TryParse(Spec.Substring(CommaIndex + 1), out Count);
		}
	}
}
