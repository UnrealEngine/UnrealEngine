// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using AutomationTool;
using EpicGames.Horde;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Utilities;
using LowLevelTests.Coverage.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace LowLevelTests.Coverage.Commands
{
	/// <summary>
	/// Downloads a target's coverage.lcov (+ .meta.json + module-coverage-index.json) from its Horde
	/// artifact into a local directory, so CheckCoverage/SelectCoverageModules have a source without a
	/// P4-archived copy.
	///
	/// Usage:
	///   RunUAT FetchCoverageLcov -Target=&lt;TargetNameFinal&gt; [-Stream=&lt;streamId&gt;] [-OutputDir=&lt;dir&gt;] [-Force]
	///
	/// -Stream defaults to UE_HORDE_STREAMID, else derived from the current P4 stream (DeriveLocalStreamId).
	/// -OutputDir defaults to a fixed per-target directory under Engine/Saved.
	/// Skips the download if the cached SourceCL already matches the latest Horde artifact's, unless -Force.
	/// </summary>
	public class FetchCoverageLcov : BuildCommand
	{
		public override ExitCode Execute()
		{
			string TargetNameFinal = ParseParamValue("Target", null);
			string StreamIdParam = ParseParamValue("Stream", null);
			string OutputDir = ParseParamValue("OutputDir", null);
			bool Force = ParseParam("Force");

			if (string.IsNullOrEmpty(TargetNameFinal))
			{
				Logger.LogError("No target specified. Use -Target=<TargetNameFinal>.");
				return ExitCode.Error_Arguments;
			}

			StreamId? Stream = null;
			if (!string.IsNullOrEmpty(StreamIdParam))
			{
				Stream = new StreamId(StreamIdParam);
			}
			else if (string.IsNullOrEmpty(HordeEnvVars.StreamId))
			{
				Stream = DeriveLocalStreamId(Logger);
			}

			if (string.IsNullOrEmpty(OutputDir))
			{
				OutputDir = Path.Combine(Unreal.EngineDirectory.FullName, "Saved", "LowLevelTestsCoverage", TargetNameFinal);
			}
			else if (!Path.IsPathRooted(OutputDir))
			{
				OutputDir = Path.Combine(Unreal.RootDirectory.FullName, OutputDir);
			}

			if (!FetchIfNeeded(TargetNameFinal, OutputDir, Logger, Stream, Force))
			{
				Logger.LogError("Could not fetch a coverage.lcov artifact for '{TargetNameFinal}'.", TargetNameFinal);
				return ExitCode.Error_Unknown;
			}

			Logger.LogInformation("Coverage data for '{TargetNameFinal}' is available at {OutputDir}.", TargetNameFinal, OutputDir);
			return ExitCode.Success;
		}

		/// <summary>
		/// Falls back to a StreamId derived from the current P4 stream (via StringId.Sanitize, matching
		/// Horde's own normalization) when neither -Stream= nor UE_HORDE_STREAMID is set. Null if P4 isn't
		/// enabled or the branch is unset.
		/// </summary>
		internal static StreamId? DeriveLocalStreamId(ILogger Logger)
		{
			string Branch = (CommandUtils.P4Enabled || CommandUtils.LoreEnabled) ? CommandUtils.CurrentDepotBranch : null;
			if (string.IsNullOrEmpty(Branch))
			{
				return null;
			}

			StreamId Derived = new StreamId(StringId.Sanitize(Branch));
			if (Derived.IsEmpty)
			{
				return null;
			}

			Logger.LogInformation("No -Stream= or {StreamIdVar} set; derived Horde stream '{Derived}' from the current P4 stream ('{Branch}').",
				HordeEnvKeys.StreamId, Derived, Branch);
			return Derived;
		}

		/// <summary>
		/// Shared by Execute() and RunSelectedCoverageTests: skips the download if the cached lcov's
		/// SourceCL matches the latest artifact's, else fetches it. Returns false (logged) on failure.
		/// </summary>
		internal static bool FetchIfNeeded(string TargetNameFinal, string OutputDir, ILogger Logger, StreamId? Stream, bool Force)
		{
			string LcovPath = Path.Combine(OutputDir, "coverage.lcov");
			if (!Force && File.Exists(LcovPath))
			{
				int? CachedCL = LcovMetadata.ReadCoverageChangelist(LcovPath);
				int? LatestCL = CachedCL != null ? ModuleCoverageCache.PeekLatestLcovArtifactSourceCLAsync(TargetNameFinal, Logger, Stream).GetAwaiter().GetResult() : null;
				if (CachedCL != null && LatestCL != null && CachedCL.Value == LatestCL.Value)
				{
					Logger.LogInformation("Already have a locally-fetched coverage.lcov for '{TargetNameFinal}' at {LcovPath} (captured at CL {CL}, matching the latest artifact); skipping the download. Pass -Force to refetch.",
						TargetNameFinal, LcovPath, CachedCL.Value);
					return true;
				}
			}

			return ModuleCoverageCache.TryFetchLcovArtifactAsync(TargetNameFinal, OutputDir, Logger, Stream).GetAwaiter().GetResult();
		}
	}
}
