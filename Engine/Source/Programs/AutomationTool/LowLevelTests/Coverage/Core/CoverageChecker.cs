// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Matches changed files/lines against lcov data, and derives "modules with tests" by checking each
	/// touched module's own Tests/ sources for coverage in the same lcov.
	/// </summary>
	public static class CoverageChecker
	{
		// File-wide drift above this fraction means even "exact" nearby matches are unreliable. No
		// principled derivation; revisit if too strict/loose in practice.
		internal const double MaxTrustedDriftRatio = 0.5;

		// A genuine multi-line signature can't stretch back further than this many lines above its own
		// opening brace (FunctionRange.EndLine, for the previous function, is that brace line - see
		// LineBasedRisky). Bounds how far the name-resolver rescue reaches so it stays opportunistic
		// rather than firing on every touched file. No principled derivation; revisit if exceeded.
		internal const int MaxSignatureLookbackLines = 20;

		/// <summary>
		/// GetNameResolver/GetCompileArgs are an optional drift-immune rescue (see
		/// ClangFunctionNameResolver): when a changed line's range match is missing or distrusted,
		/// resolve its enclosing function by name from the current file instead of by translated line
		/// range. Both null (default) reproduces prior line-only behavior exactly.
		///
		/// GetNameResolver must be read AFTER calling GetCompileArgs: NameResolver is populated lazily
		/// as a side effect of GetCompileArgs' first call, so reading it earlier always sees null.
		/// </summary>
		public static CoverageCheckReport CheckCoverage(List<ChangedFile> ChangedFiles, LcovData Coverage, int? CoverageChangelist, ILogger Logger,
			Func<ClangFunctionNameResolver> GetNameResolver = null, Func<string, string[]> GetCompileArgs = null, Func<string> GetCompileDirectory = null)
		{
			CoverageCheckReport Report = new CoverageCheckReport();
			HashSet<string> Modules = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			List<string> DriftedModules = new List<string>();
			// True once the resolver's actually consulted for at least one line - not just built/available
			// (that only requires -Target; a line still has to be risky enough to reach it - see below).
			bool NameResolverUsed = false;

			foreach (ChangedFile Changed in ChangedFiles)
			{
				FileCoverageResult FileResult = new FileCoverageResult
				{
					DepotFile = Changed.DepotFile,
					LocalPath = Changed.LocalPath,
				};

				LcovData.FileCoverage FileCoverage = Coverage.FindFile(Changed.LocalPath);
				double DriftRatio = 0.0;
				// Line-only drift, for the exact DA: line-hit match below - that check has no per-function
				// Confidence backstop of its own, so it can't rely on the blended DriftRatio (see LcovData).
				double LineDriftRatio = 0.0;
				// Changed lines with no old->new mapping - inserted since the lcov was captured, so a
				// missing DA:/FN: record means "not compiled yet", not "not instrumentable". Null (not
				// empty) means no mapping could be built at all.
				HashSet<int> NewSinceCapture = null;

				// Translate the lcov's (possibly stale) line numbers to match this file's current content.
				if (FileCoverage != null && CoverageChangelist != null)
				{
					Dictionary<int, int> OldToNew = DiffUtils.BuildOldToNewLineMapping(Changed.DepotFile, CoverageChangelist.Value, Logger, out bool IsIdentical);
					if (IsIdentical)
					{
						// File is unchanged since capture - lcov's line numbers already match; nothing
						// to translate and drift is exactly zero (not a leftover default).
						DriftRatio = 0.0;
						LineDriftRatio = 0.0;
					}
					else if (OldToNew != null)
					{
						FileCoverage = FileCoverage.TranslateToNewCoordinates(OldToNew, out DriftRatio, out LineDriftRatio);
						NewSinceCapture = new HashSet<int>(Changed.ChangedLines);
						NewSinceCapture.ExceptWith(OldToNew.Values);
						if (DriftRatio > MaxTrustedDriftRatio)
						{
							Logger.LogWarning("{DepotFile} has drifted {DriftPercent:P0} since coverage was captured (CL {CoverageCL}); its coverage will be reported as StaleUnverified rather than trusted.",
								Changed.DepotFile, DriftRatio, CoverageChangelist.Value);
						}
					}
					else
					{
						// Diff itself failed - drift is unknown, not zero. Treat as maximally
						// untrusted rather than leaving DriftRatio at its 0.0 default, which would
						// look identical to "confirmed unchanged" and wrongly pass Confidence-based
						// trust checks below.
						DriftRatio = 1.0;
						LineDriftRatio = 1.0;
						Logger.LogWarning("Could not build a line mapping for {DepotFile}; its coverage will be reported as StaleUnverified since drift since capture (CL {CoverageCL}) can't be determined.", Changed.DepotFile, CoverageChangelist.Value);
					}
				}

				FileResult.DriftRatio = DriftRatio;

				// Name is untouched by TranslateToNewCoordinates, so it's a drift-immune key: a rewritten
				// body with an unchanged signature still resolves to the same FN: record even if its
				// line range was interpolated or over MaxTrustedDriftRatio.
				Dictionary<string, LcovData.FunctionRange> FunctionsByName = FileCoverage?.Functions
					.GroupBy(F => F.Name).ToDictionary(G => G.Key, G => G.First());

				foreach (int Line in Changed.ChangedLines)
				{
					LineCoverageStatus Status;
					string EnclosingFunction = null;
					long HitCount = 0;

					if (FileCoverage == null)
					{
						Status = LineCoverageStatus.NoCoverageData;
					}
					else if (FileCoverage.LineHits.TryGetValue(Line, out long LineHitCount) && LineHitCount > 0)
					{
						// An exact-line anchor can still mislead in a heavily rewritten file. Gated on
						// LineDriftRatio specifically, not the blended DriftRatio: this is the one status
						// with no per-function Confidence backstop, so a function-heavy file's FN: count
						// diluting the ratio would otherwise let a badly-drifted line slip through as trusted.
						Status = LineDriftRatio > MaxTrustedDriftRatio ? LineCoverageStatus.StaleUnverified : LineCoverageStatus.CoveredByLine;
						HitCount = LineHitCount;
					}
					else
					{
						LcovData.FunctionRange Enclosing = FileCoverage.Functions
							.FirstOrDefault(F => Line >= F.StartLine && Line < F.EndLine);
						bool NameResolved = false;

						// F.StartLine is lcov's FN: line, often the opening-brace line rather than the
						// signature's first line - a changed line on a multi-line signature is numerically
						// before F.StartLine, so naive containment misattributes it to the previous
						// function, which can have perfectly good Confidence/drift (its own FN: line was
						// untouched). So Confidence/drift can't gate the rescue alone; bounding to
						// MaxSignatureLookbackLines above Enclosing.EndLine catches this gap cheaply.
						bool LineBasedRisky = Enclosing == null
							|| DriftRatio > MaxTrustedDriftRatio
							|| Enclosing.Confidence == LineMappingConfidence.Interpolated
							|| Enclosing.EndLineConfidence == LineMappingConfidence.Interpolated
							|| (Enclosing.EndLine - Line) <= MaxSignatureLookbackLines;

						// Gate on GetCompileArgs, not NameResolver - NameResolver is still null on the very
						// first call (see CheckCoverage's doc comment); gating on it would permanently
						// disable the rescue before it can initialize.
						if (LineBasedRisky && GetCompileArgs != null && FunctionsByName != null)
						{
							string[] CompileArgs = GetCompileArgs(Changed.LocalPath);
							// Read after GetCompileArgs - see doc comment above.
							ClangFunctionNameResolver Resolver = GetNameResolver?.Invoke();
							bool CanResolve = CompileArgs != null && Resolver != null;
							NameResolverUsed |= CanResolve;
							IReadOnlyList<string> MangledNames = CanResolve
								? Resolver.ResolveEnclosingMangledNames(Changed.LocalPath, Line, CompileArgs, GetCompileDirectory?.Invoke())
								: null;
							// Try each mangled candidate in turn (a destructor may have several) against this
							// file's real FN: names - see ClangFunctionNameResolver.ResolveDestructorManglings.
							if (MangledNames != null)
							{
								foreach (string MangledName in MangledNames)
								{
									if (FunctionsByName.TryGetValue(MangledName, out LcovData.FunctionRange ByName))
									{
										Enclosing = ByName;
										NameResolved = true;
										break;
									}
								}
							}
						}

						if (Enclosing != null)
						{
							EnclosingFunction = Enclosing.Name;
						}

						// An explicit DA: record (hit count 0; >0 handled above) means this line never
						// executed - takes precedence over the enclosing function's FNDA: count, which can
						// stay >0 while one line/branch inside it (e.g. an untaken early-return) never did.
						if (FileCoverage.LineHits.ContainsKey(Line))
						{
							Status = LineCoverageStatus.Uncovered;
						}
						else if (Enclosing != null)
						{
							if (Enclosing.ExecutionCount > 0)
							{
								// A stale-mapped file, or an interpolated start/end boundary (own signature
								// changed, or the next function's did - EndLine is that function's StartLine),
								// may not bracket the right code - don't trust "covered" on that basis alone.
								bool Unreliable = !NameResolved && (DriftRatio > MaxTrustedDriftRatio
									|| Enclosing.Confidence == LineMappingConfidence.Interpolated
									|| Enclosing.EndLineConfidence == LineMappingConfidence.Interpolated);
								Status = Unreliable ? LineCoverageStatus.StaleUnverified : LineCoverageStatus.CoveredByMethod;
								HitCount = Enclosing.ExecutionCount;
							}
							else
							{
								Status = LineCoverageStatus.Uncovered;
							}
						}
						else if (NewSinceCapture != null && NewSinceCapture.Contains(Line))
						{
							// No DA:/FN: record because this line didn't exist when the lcov was captured, not
							// because it's a comment/blank line - clears up once coverage regenerates past this CL.
							//
							// Checked AFTER Enclosing on purpose: a plain line-diff can't distinguish "harmless
							// edit inside an untouched function" from "misattributed after a rename/move" - both
							// look identical here. The Enclosing/name-resolution logic above already tries to
							// resolve this case first; this branch only fires when that also fails.
							Status = LineCoverageStatus.NewCodeNoCoverageData;
						}
						else
						{
							// Not an instrumentable line (comment, blank line, etc.) - nothing to report.
							continue;
						}
					}

					LineCoverageResult LineResult = new LineCoverageResult
					{
						Line = Line,
						Status = Status,
						EnclosingFunction = EnclosingFunction,
						HitCount = HitCount,
					};

					if (Status == LineCoverageStatus.CoveredByLine || Status == LineCoverageStatus.CoveredByMethod)
					{
						FileResult.CoveredLines.Add(LineResult);
					}
					else
					{
						FileResult.LinesNeedingCoverage.Add(LineResult);
					}
				}

				Report.Files.Add(FileResult);

				string Module = ModulePathUtils.ExtractModuleName(Changed.LocalPath);
				if (Module != null)
				{
					Modules.Add(Module);
					if (DriftRatio > MaxTrustedDriftRatio)
					{
						DriftedModules.Add(Module);
					}
				}
			}

			foreach (string Module in Modules.OrderBy(M => M, StringComparer.OrdinalIgnoreCase))
			{
				if (ModuleHasCoveredTests(Module, Coverage))
				{
					Report.ModulesWithTests.Add(Module);
				}
			}

			Report.TouchedModules.AddRange(Modules.OrderBy(M => M, StringComparer.OrdinalIgnoreCase));
			Report.DriftedModules.AddRange(DriftedModules.OrderBy(M => M, StringComparer.OrdinalIgnoreCase).Distinct(StringComparer.OrdinalIgnoreCase));
			Report.NameResolverUsed = NameResolverUsed;

			return Report;
		}

		/// <summary>
		/// Feeds this check's per-module drift verdict into ModuleCoverageCache's persisted DriftStreak,
		/// so repeated drift gets flagged instead of treated as a one-off. Records every TouchedModule
		/// (not just Drifted) so a module that clears up resets its streak. Best-effort, parallel;
		/// caller must gate on ModuleCoverageCache.IsAvailable first.
		/// </summary>
		public static async Task RecordDriftStreaksAsync(CoverageCheckReport Report, int ChangelistNumber, ILogger Logger)
		{
			HashSet<string> Drifted = new HashSet<string>(Report.DriftedModules, StringComparer.OrdinalIgnoreCase);
			await Task.WhenAll(Report.TouchedModules.Select(Module =>
				ModuleCoverageCache.RecordModuleDriftAsync(Module, Drifted.Contains(Module), ChangelistNumber, Logger)));
		}

		// A module "has tests" if any of its own Tests/ sources appear as covered - a structural signal only,
		// not proof those tests exercise the diffed lines. Checks Functions (FNDA:) too, since a method-only
		// lcov has no DA: records at all.
		private static bool ModuleHasCoveredTests(string Module, LcovData Coverage)
		{
			foreach (KeyValuePair<string, LcovData.FileCoverage> Entry in Coverage.AllFiles)
			{
				if (!string.Equals(ModulePathUtils.ExtractModuleName(Entry.Key), Module, StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}
				if (Entry.Key.IndexOf("/Tests/", StringComparison.OrdinalIgnoreCase) < 0)
				{
					continue;
				}
				if (Entry.Value.LineHits.Values.Any(HitCount => HitCount > 0) ||
					Entry.Value.Functions.Any(Fn => Fn.ExecutionCount > 0))
				{
					return true;
				}
			}
			return false;
		}
	}
}
