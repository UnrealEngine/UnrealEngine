// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.IO;
using System.Text.Json;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>How a diffed line's coverage status was determined.</summary>
	public enum LineCoverageStatus
	{
		CoveredByLine,
		CoveredByMethod,
		Uncovered,
		// Not present in the lcov - coverage unknown.
		NoCoverageData,
		// Line didn't exist when the lcov was captured; expected to get a record once regenerated,
		// unlike a comment/blank line.
		NewCodeNoCoverageData,
		// Would be Covered* but drift/interpolation makes it untrustworthy; treated as needing
		// coverage so a false "covered" doesn't ship untested code.
		StaleUnverified,
	}

	/// <summary>A single diffed line's resolved coverage status.</summary>
	public sealed class LineCoverageResult
	{
		public int Line;
		public LineCoverageStatus Status;
		public string EnclosingFunction; // Set whenever an enclosing function was found, regardless of final Status.
		public long HitCount; // DA:/FNDA: hit count; also set (but unreliable) for StaleUnverified.
	}

	public sealed class FileCoverageResult
	{
		public string DepotFile;
		public string LocalPath;
		public List<LineCoverageResult> CoveredLines = new List<LineCoverageResult>();
		public List<LineCoverageResult> LinesNeedingCoverage = new List<LineCoverageResult>();
		// Fraction of lcov-known lines unmappable to current content; 0 if untranslated, file not
		// in lcov, or no mapping could be built.
		public double DriftRatio;
	}

	public sealed class CoverageCheckReport
	{
		public List<FileCoverageResult> Files = new List<FileCoverageResult>();
		public List<string> ModulesWithTests = new List<string>();
		// Every module touched by this CL; superset of DriftedModules. Used by
		// ModuleCoverageCache.RecordModuleDriftAsync to reset a module's streak once drift clears.
		public List<string> TouchedModules = new List<string>();
		// Subset of TouchedModules whose coverage verdict couldn't be trusted (drift exceeded
		// CoverageChecker.MaxTrustedDriftRatio).
		public List<string> DriftedModules = new List<string>();
		// True if the name-based drift rescue (ClangFunctionNameResolver) was actually consulted for at
		// least one line - i.e. -Target was passed AND at least one line was risky enough (see
		// CoverageChecker.MaxSignatureLookbackLines et al) to trigger it. False whenever -Target was
		// omitted, or was passed but no line ever needed the rescue.
		public bool NameResolverUsed;
		// Wall-clock time of the whole check, from arg parsing to report build. 0 if the caller (e.g.
		// SelectCoverageModules, which tracks its own end-to-end DurationMs) never set it.
		public long DurationMs;

		public string ToJson()
		{
			using MemoryStream Stream = new MemoryStream();
			using (Utf8JsonWriter Writer = new Utf8JsonWriter(Stream, new JsonWriterOptions { Indented = true }))
			{
				Writer.WriteStartObject();

				Writer.WriteStartArray("files");
				foreach (FileCoverageResult File in Files)
				{
					Writer.WriteStartObject();
					Writer.WriteString("file", File.DepotFile);
					Writer.WriteString("localPath", File.LocalPath);
					if (File.DriftRatio > 0)
					{
						Writer.WriteNumber("driftRatio", File.DriftRatio);
					}

					Writer.WriteStartArray("coveredLines");
					foreach (LineCoverageResult Covered in File.CoveredLines)
					{
						WriteLine(Writer, Covered);
					}
					Writer.WriteEndArray();

					Writer.WriteStartArray("linesNeedingCoverage");
					foreach (LineCoverageResult Uncovered in File.LinesNeedingCoverage)
					{
						WriteLine(Writer, Uncovered);
					}
					Writer.WriteEndArray();

					Writer.WriteEndObject();
				}
				Writer.WriteEndArray();

				Writer.WriteStartArray("modulesWithTests");
				foreach (string Module in ModulesWithTests)
				{
					Writer.WriteStringValue(Module);
				}
				Writer.WriteEndArray();

				Writer.WriteStartArray("driftedModules");
				foreach (string Module in DriftedModules)
				{
					Writer.WriteStringValue(Module);
				}
				Writer.WriteEndArray();

				Writer.WriteStartArray("touchedModules");
				foreach (string Module in TouchedModules)
				{
					Writer.WriteStringValue(Module);
				}
				Writer.WriteEndArray();

				Writer.WriteBoolean("nameResolverUsed", NameResolverUsed);
				if (DurationMs > 0)
				{
					Writer.WriteNumber("durationMs", DurationMs);
				}

				Writer.WriteEndObject();
			}

			return System.Text.Encoding.UTF8.GetString(Stream.ToArray());
		}

		private static void WriteLine(Utf8JsonWriter Writer, LineCoverageResult Result)
		{
			Writer.WriteStartObject();
			Writer.WriteNumber("line", Result.Line);
			Writer.WriteString("status", Result.Status.ToString());
			if (Result.EnclosingFunction != null)
			{
				Writer.WriteString("enclosingFunction", Result.EnclosingFunction);
			}
			if (Result.Status == LineCoverageStatus.CoveredByLine || Result.Status == LineCoverageStatus.CoveredByMethod
				|| Result.Status == LineCoverageStatus.StaleUnverified)
			{
				// For StaleUnverified this hit count is informative only, not a coverage claim.
				Writer.WriteNumber("hitCount", Result.HitCount);
			}
			Writer.WriteEndObject();
		}
	}
}
