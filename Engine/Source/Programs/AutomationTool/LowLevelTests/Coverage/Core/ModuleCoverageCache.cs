// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using AutomationTool;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

#nullable enable

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Horde-artifact-backed cache of a per-module coverage build (instrumented exe + .profraw), used by
	/// GenerateFullCoverage as a fallback when a module fails to build/run on a given night - kept outside
	/// Perforce since P4 doesn't delta-compress binaries.
	///
	/// Two artifacts per module: "data" (exe/.profraw/.pdb, on success) and "state" (ConsecutiveFailures/
	/// SourceCL/DriftStreak/LastDriftCheckCL, every run, read-modify-write - see WriteModuleStateAsync).
	/// Cached data is served back only up to <see cref="MaxConsecutiveFailures"/> consecutive failing nights.
	/// DriftStreak counts consecutive too-drifted-to-trust verdicts (see CoverageChecker.MaxTrustedDriftRatio).
	///
	/// Requires UE_HORDE_STREAMID (a Horde job step); no-op cache miss otherwise. Best-effort - Horde errors
	/// are logged, never thrown.
	/// </summary>
	public static class ModuleCoverageCache
	{
		// Reuses the built-in "step-output" type to avoid a Horde-admin registration.
		private const string ArtifactTypeName = "step-output";

		// Consecutive failing nights allowed before a module is excluded instead of using cached data.
		private const int MaxConsecutiveFailures = 5;

		// Consecutive drift-flagged checks before escalating to a louder warning (log only, no auto-regen trigger).
		private const int MaxDriftStreak = 5;

		private static string DataArtifactName(string Module) => $"llt-coverage-{Module}".ToLowerInvariant();
		private static string StateArtifactName(string Module) => $"llt-coverage-{Module}-state".ToLowerInvariant();
		private static string ModuleKey(string Module) => $"llt-coverage-module:{Module}".ToLowerInvariant();
		private static string LcovArtifactName(string TargetNameFinal) => $"llt-coverage-{TargetNameFinal}-lcov".ToLowerInvariant();

		/// <summary>Whether this environment can use the cache at all (i.e. running as a Horde job step).</summary>
		public static bool IsAvailable(ILogger Logger)
		{
			if (string.IsNullOrEmpty(HordeEnvVars.StreamId))
			{
				Logger.LogInformation("{StreamIdVar} not set; module coverage caching is disabled for this run.", HordeEnvKeys.StreamId);
				return false;
			}
			return true;
		}

		/// <summary>
		/// A module's cached state: four independent fields sharing one Horde artifact - failure streak, CL
		/// data was captured at, drift streak, and last CL checked for drift (see <see cref="RecordModuleDriftAsync"/>).
		/// </summary>
		public readonly struct ModuleState
		{
			public readonly int ConsecutiveFailures;
			public readonly int? SourceCL;
			public readonly int DriftStreak;
			public readonly int? LastDriftCheckCL;

			public ModuleState(int ConsecutiveFailures, int? SourceCL, int DriftStreak, int? LastDriftCheckCL)
			{
				this.ConsecutiveFailures = ConsecutiveFailures;
				this.SourceCL = SourceCL;
				this.DriftStreak = DriftStreak;
				this.LastDriftCheckCL = LastDriftCheckCL;
			}

			public static readonly ModuleState None = new ModuleState(0, null, 0, null);
		}

		/// <summary>
		/// Reads a module's cached failure-streak state without touching its (larger) data artifact. Returns
		/// null on a Horde read error - distinct from <see cref="ModuleState.None"/> ("no prior state exists") -
		/// so callers don't silently reset counters on a transient failure; treat null as "try again later".
		/// </summary>
		public static async Task<ModuleState?> GetModuleStateAsync(string Module, ILogger Logger)
		{
			try
			{
				IHordeClient HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();
				StreamId StreamId = new StreamId(HordeEnvVars.StreamId!);

				IArtifact? StateArtifact = await HordeClient.Artifacts
					.FindAsync(StreamId, name: new ArtifactName(StateArtifactName(Module)), type: new ArtifactType(ArtifactTypeName), maxResults: 1)
					.FirstOrDefaultAsync();

				if (StateArtifact == null)
				{
					return ModuleState.None;
				}

				Dictionary<string, string> Metadata = ParseMetadata(StateArtifact.Metadata);
				int ConsecutiveFailures = Metadata.TryGetValue("ConsecutiveFailures", out string? FailuresText) && int.TryParse(FailuresText, out int Parsed) ? Parsed : 0;
				int? SourceCL = Metadata.TryGetValue("SourceCL", out string? CLText) && int.TryParse(CLText, out int ParsedCL) ? ParsedCL : null;
				int DriftStreak = Metadata.TryGetValue("DriftStreak", out string? DriftText) && int.TryParse(DriftText, out int ParsedDrift) ? ParsedDrift : 0;
				int? LastDriftCheckCL = Metadata.TryGetValue("LastDriftCheckCL", out string? DriftCLText) && int.TryParse(DriftCLText, out int ParsedDriftCL) ? ParsedDriftCL : null;

				return new ModuleState(ConsecutiveFailures, SourceCL, DriftStreak, LastDriftCheckCL);
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not read cached coverage state for module '{Module}': {Message}", Module, Ex.ToString());
				return null;
			}
		}

		/// <summary>Records this run's pass/fail outcome: resets the failure counter on success, increments it on failure.</summary>
		public static async Task RecordModuleStateAsync(string Module, bool Succeeded, int CurrentCL, ILogger Logger)
		{
			try
			{
				ModuleState? PreviousState = await GetModuleStateAsync(Module, Logger);
				if (PreviousState == null)
				{
					// Read failed (distinct from "no prior state"); don't write, or None's zeroed-out fields
					// would clobber whatever state actually exists in Horde.
					Logger.LogWarning("Skipping coverage cache state update for module '{Module}': previous state could not be read.", Module);
					return;
				}
				ModuleState Previous = PreviousState.Value;
				int NewConsecutiveFailures = Succeeded ? 0 : Previous.ConsecutiveFailures + 1;

				// Preserve the drift-streak fields verbatim - this path only owns ConsecutiveFailures/SourceCL;
				// RecordModuleDriftAsync owns the other two.
				List<string> Metadata = new List<string>
				{
					$"ConsecutiveFailures={NewConsecutiveFailures}",
					$"SourceCL={(Succeeded ? CurrentCL : Previous.SourceCL ?? CurrentCL)}",
					$"DriftStreak={Previous.DriftStreak}",
				};
				if (Previous.LastDriftCheckCL != null)
				{
					Metadata.Add($"LastDriftCheckCL={Previous.LastDriftCheckCL.Value}");
				}

				await WriteModuleStateAsync(Module, CurrentCL, Metadata, Logger);
				Logger.LogInformation("Recorded coverage cache state for module '{Module}': ConsecutiveFailures={Failures}", Module, NewConsecutiveFailures);
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not record cached coverage state for module '{Module}': {Message}", Module, Ex.ToString());
			}
		}

		/// <summary>
		/// Records one CL-check's drift verdict for a module: increments DriftStreak on a too-drifted verdict,
		/// resets it to 0 otherwise (see <see cref="MaxDriftStreak"/>). Idempotent per CL - a no-op if
		/// CurrentCL matches LastDriftCheckCL.
		/// </summary>
		public static async Task RecordModuleDriftAsync(string Module, bool IsDrifted, int CurrentCL, ILogger Logger)
		{
			try
			{
				ModuleState? PreviousState = await GetModuleStateAsync(Module, Logger);
				if (PreviousState == null)
				{
					// Read failed (distinct from "no prior state"); don't write, or None's zeroed-out fields
					// would clobber whatever state actually exists in Horde.
					Logger.LogWarning("Skipping coverage drift state update for module '{Module}': previous state could not be read.", Module);
					return;
				}
				ModuleState Previous = PreviousState.Value;
				if (Previous.LastDriftCheckCL == CurrentCL)
				{
					return;
				}

				int NewDriftStreak = IsDrifted ? Previous.DriftStreak + 1 : 0;

				// Preserve the failure-streak fields verbatim - this path only owns DriftStreak/LastDriftCheckCL;
				// RecordModuleStateAsync owns the other two.
				List<string> Metadata = new List<string>
				{
					$"ConsecutiveFailures={Previous.ConsecutiveFailures}",
					$"DriftStreak={NewDriftStreak}",
					$"LastDriftCheckCL={CurrentCL}",
				};
				if (Previous.SourceCL != null)
				{
					Metadata.Add($"SourceCL={Previous.SourceCL.Value}");
				}

				await WriteModuleStateAsync(Module, CurrentCL, Metadata, Logger);

				if (NewDriftStreak >= MaxDriftStreak)
				{
					Logger.LogWarning("Module '{Module}' has had unreliable (too-drifted) coverage for {Streak} consecutive CL checks; its nightly coverage may not be keeping pace with changes here - consider an out-of-band GenerateFullCoverage run for this module.",
						Module, NewDriftStreak);
				}
				else
				{
					Logger.LogInformation("Recorded coverage drift state for module '{Module}': DriftStreak={Streak}", Module, NewDriftStreak);
				}
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not record coverage drift state for module '{Module}': {Message}", Module, Ex.ToString());
			}
		}

		/// <summary>Shared upload plumbing for the "state" artifact: no real payload, all data lives in Metadata.</summary>
		private static async Task WriteModuleStateAsync(string Module, int CurrentCL, List<string> Metadata, ILogger Logger)
		{
			IHordeClient HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();
			StreamId StreamId = new StreamId(HordeEnvVars.StreamId!);
			CommitId CommitId = CommitId.FromPerforceChange(CurrentCL);

			List<string> Keys = new List<string> { ModuleKey(Module) };

			IArtifactBuilder Builder = await HordeClient.Artifacts.CreateAsync(
				new ArtifactName(StateArtifactName(Module)), new ArtifactType(ArtifactTypeName),
				description: $"Coverage cache state for module {Module}", StreamId, CommitId, Keys, Metadata);

			string TempEmptyDir = Path.Combine(Path.GetTempPath(), Path.GetRandomFileName());
			Directory.CreateDirectory(TempEmptyDir);
			try
			{
				IHashedBlobRef<DirectoryNode> RootRef;
				await using (IBlobWriter Writer = Builder.CreateBlobWriter())
				{
					RootRef = await Writer.AddFilesAsync(new DirectoryReference(TempEmptyDir), Array.Empty<FileReference>());
				}
				await Builder.CompleteAsync(RootRef);
			}
			finally
			{
				Directory.Delete(TempEmptyDir, recursive: true);
			}
		}

		/// <summary>Uploads a module's successfully-built archive directory (exe + .profraw[s] + optional .pdb) as its new cached data artifact.</summary>
		public static async Task StoreModuleDataAsync(string Module, string ArchiveDir, int CurrentCL, ILogger Logger)
		{
			try
			{
				IHordeClient HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();
				StreamId StreamId = new StreamId(HordeEnvVars.StreamId!);
				CommitId CommitId = CommitId.FromPerforceChange(CurrentCL);

				List<string> Keys = new List<string> { ModuleKey(Module) };
				List<string> Metadata = new List<string> { $"SourceCL={CurrentCL}" };

				IArtifactBuilder Builder = await HordeClient.Artifacts.CreateAsync(
					new ArtifactName(DataArtifactName(Module)), new ArtifactType(ArtifactTypeName),
					description: $"Cached coverage build for module {Module}", StreamId, CommitId, Keys, Metadata);

				DirectoryReference BaseDir = new DirectoryReference(ArchiveDir);
				List<FileReference> Files = Directory.EnumerateFiles(ArchiveDir, "*", SearchOption.AllDirectories)
					.Select(P => new FileReference(P))
					.ToList();

				IHashedBlobRef<DirectoryNode> RootRef;
				await using (IBlobWriter Writer = Builder.CreateBlobWriter())
				{
					RootRef = await Writer.AddFilesAsync(BaseDir, Files);
				}
				IArtifact Artifact = await Builder.CompleteAsync(RootRef);

				Logger.LogInformation("Cached coverage data for module '{Module}' uploaded as artifact {ArtifactId}.", Module, Artifact.Id);
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not cache coverage data for module '{Module}': {Message}", Module, Ex.ToString());
			}
		}

		/// <summary>
		/// Uploads a run's merged coverage.lcov (+ .meta.json and module-coverage-index.json, if present) as a
		/// Horde artifact, best-effort. Fixed per-target ArtifactName means lookups always resolve to the latest run.
		/// </summary>
		public static async Task StoreLcovArtifactAsync(string TargetNameFinal, string LcovDir, int CurrentCL, ILogger Logger)
		{
			try
			{
				string LcovPath = Path.Combine(LcovDir, "coverage.lcov");
				if (!File.Exists(LcovPath))
				{
					Logger.LogInformation("No coverage.lcov found at {LcovDir}; nothing to upload as a Horde artifact.", LcovDir);
					return;
				}

				IHordeClient HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();
				StreamId StreamId = new StreamId(HordeEnvVars.StreamId!);
				CommitId CommitId = CommitId.FromPerforceChange(CurrentCL);

				List<string> Keys = new List<string> { $"llt-coverage-lcov:{TargetNameFinal}".ToLowerInvariant() };
				List<string> Metadata = new List<string> { $"SourceCL={CurrentCL}" };

				IArtifactBuilder Builder = await HordeClient.Artifacts.CreateAsync(
					new ArtifactName(LcovArtifactName(TargetNameFinal)), new ArtifactType(ArtifactTypeName),
					description: $"Full coverage.lcov for {TargetNameFinal}", StreamId, CommitId, Keys, Metadata);

				DirectoryReference BaseDir = new DirectoryReference(LcovDir);
				List<FileReference> Files = new List<FileReference> { new FileReference(LcovPath) };
				string MetaPath = LcovPath + LcovMetadata.MetaFileSuffix;
				if (File.Exists(MetaPath))
				{
					Files.Add(new FileReference(MetaPath));
				}
				string IndexPath = Path.Combine(LcovDir, ModuleCoverageIndex.FileName);
				if (File.Exists(IndexPath))
				{
					Files.Add(new FileReference(IndexPath));
				}

				IHashedBlobRef<DirectoryNode> RootRef;
				await using (IBlobWriter Writer = Builder.CreateBlobWriter())
				{
					RootRef = await Writer.AddFilesAsync(BaseDir, Files);
				}
				IArtifact Artifact = await Builder.CompleteAsync(RootRef);

				Logger.LogInformation("Uploaded coverage.lcov for '{TargetNameFinal}' as artifact {ArtifactId}.", TargetNameFinal, Artifact.Id);
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not upload coverage.lcov artifact for '{TargetNameFinal}': {Message}", TargetNameFinal, Ex.ToString());
			}
		}

		/// <summary>
		/// Returns the SourceCL of the latest coverage.lcov Horde artifact for TargetNameFinal, without
		/// downloading its content - lets FetchCoverageLcov skip a re-download if already current. Null if
		/// unavailable (no stream, no artifact, or a Horde error).
		/// </summary>
		public static async Task<int?> PeekLatestLcovArtifactSourceCLAsync(string TargetNameFinal, ILogger Logger, StreamId? StreamIdOverride = null)
		{
			try
			{
				StreamId? Stream = StreamIdOverride ?? (string.IsNullOrEmpty(HordeEnvVars.StreamId) ? (StreamId?)null : new StreamId(HordeEnvVars.StreamId!));
				if (Stream == null)
				{
					return null;
				}

				IHordeClient HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();

				IArtifact? LcovArtifact = await HordeClient.Artifacts
					.FindAsync(Stream.Value, name: new ArtifactName(LcovArtifactName(TargetNameFinal)), type: new ArtifactType(ArtifactTypeName), maxResults: 1)
					.FirstOrDefaultAsync();

				if (LcovArtifact == null)
				{
					return null;
				}

				Dictionary<string, string> Metadata = ParseMetadata(LcovArtifact.Metadata);
				return Metadata.TryGetValue("SourceCL", out string? CLText) && int.TryParse(CLText, out int SourceCL) ? SourceCL : (int?)null;
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not check the latest coverage.lcov artifact for '{TargetNameFinal}': {Message}", TargetNameFinal, Ex.ToString());
				return null;
			}
		}

		/// <summary>
		/// Downloads a target's latest coverage.lcov (+ whichever sidecars StoreLcovArtifactAsync bundled) into
		/// OutputDir. Defaults to <see cref="HordeEnvVars.StreamId"/> if StreamId isn't given; pass explicitly
		/// outside a Horde job step. Returns false if nothing usable exists.
		/// </summary>
		public static async Task<bool> TryFetchLcovArtifactAsync(string TargetNameFinal, string OutputDir, ILogger Logger, StreamId? StreamIdOverride = null)
		{
			try
			{
				StreamId? Stream = StreamIdOverride ?? (string.IsNullOrEmpty(HordeEnvVars.StreamId) ? (StreamId?)null : new StreamId(HordeEnvVars.StreamId!));
				if (Stream == null)
				{
					Logger.LogWarning("No Horde stream to fetch coverage from - pass -Stream=<id> or run inside a Horde job step (which sets {StreamIdVar}).", HordeEnvKeys.StreamId);
					return false;
				}

				IHordeClient HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();

				IArtifact? LcovArtifact = await HordeClient.Artifacts
					.FindAsync(Stream.Value, name: new ArtifactName(LcovArtifactName(TargetNameFinal)), type: new ArtifactType(ArtifactTypeName), maxResults: 1)
					.FirstOrDefaultAsync();

				if (LcovArtifact == null)
				{
					Logger.LogInformation("No coverage.lcov artifact found for '{TargetNameFinal}' in stream {Stream}.", TargetNameFinal, Stream.Value);
					return false;
				}

				Directory.CreateDirectory(OutputDir);
				await LcovArtifact.Content.ExtractAsync(new DirectoryInfo(OutputDir), new ExtractOptions(), Logger, CancellationToken.None);

				Dictionary<string, string> Metadata = ParseMetadata(LcovArtifact.Metadata);
				string SourceCLText = Metadata.TryGetValue("SourceCL", out string? CLText) ? CLText : "unknown";
				Logger.LogInformation("Fetched coverage.lcov for '{TargetNameFinal}' (captured at CL {SourceCL}) from artifact {ArtifactId} into {OutputDir}.",
					TargetNameFinal, SourceCLText, LcovArtifact.Id, OutputDir);

				return true;
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not fetch coverage.lcov artifact for '{TargetNameFinal}': {Message}", TargetNameFinal, Ex.ToString());
				return false;
			}
		}

		/// <summary>Downloads a module's most recent cached data into OutputDir. False if nothing usable exists.</summary>
		public static async Task<bool> TryFetchModuleDataAsync(string Module, string OutputDir, ILogger Logger)
		{
			try
			{
				ModuleState? State = await GetModuleStateAsync(Module, Logger);
				// Read-only path (unlike the Record* methods) - if the failure-streak can't be checked, still
				// attempt the fallback fetch below rather than refusing outright.
				if (State != null && State.Value.ConsecutiveFailures >= MaxConsecutiveFailures)
				{
					Logger.LogWarning("Module '{Module}' has failed {Failures} consecutive nights; not falling back to stale cached data (cap is {Cap}).",
						Module, State.Value.ConsecutiveFailures, MaxConsecutiveFailures);
					return false;
				}

				IHordeClient HordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();
				StreamId StreamId = new StreamId(HordeEnvVars.StreamId!);

				IArtifact? DataArtifact = await HordeClient.Artifacts
					.FindAsync(StreamId, name: new ArtifactName(DataArtifactName(Module)), type: new ArtifactType(ArtifactTypeName), maxResults: 1)
					.FirstOrDefaultAsync();

				if (DataArtifact == null)
				{
					Logger.LogInformation("No previously cached coverage data found for module '{Module}'.", Module);
					return false;
				}

				Directory.CreateDirectory(OutputDir);
				await DataArtifact.Content.ExtractAsync(new DirectoryInfo(OutputDir), new ExtractOptions(), Logger, CancellationToken.None);

				Dictionary<string, string> Metadata = ParseMetadata(DataArtifact.Metadata);
				string SourceCLText = Metadata.TryGetValue("SourceCL", out string? CLText) ? CLText : "unknown";
				Logger.LogInformation("Fetched cached coverage data for module '{Module}' (captured at CL {SourceCL}) from artifact {ArtifactId}.",
					Module, SourceCLText, DataArtifact.Id);

				return true;
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not fetch cached coverage data for module '{Module}': {Message}", Module, Ex.ToString());
				return false;
			}
		}

		// Metadata entries are "key=value" strings by convention; only Keys are queryable via FindAsync.
		private static Dictionary<string, string> ParseMetadata(IEnumerable<string> Metadata)
		{
			return Metadata
				.Select(Entry => Entry.Split('=', 2))
				.Where(Parts => Parts.Length == 2)
				.ToDictionary(Parts => Parts[0], Parts => Parts[1]);
		}
	}
}
