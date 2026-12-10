// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using AutomationTool;
using AutomationUtils;
using EpicGames.Core;
using EpicGames.Horde.Utilities;
using EpicGames.ProjectStore;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace AutomationScripts;

/// <summary>
/// Zen release validation, one step per graph node. On the machine that cooked: SnapshotPublish validates the cooked oplogs
/// and exports them as snapshots, Stage stages from them, PublishStaged uploads the staged build to isolated Builds storage
/// and writes the handoff. On a second agent, which can be the same machine: SnapshotImport imports the snapshots into a Zen
/// server on fresh data, StageSnapshot stages from the imported store, RetrieveStaged downloads the builds. Each requires what
/// it got to match what the handoff records.
/// The gates, as the step reports name them: D1 the server's own validation of an oplog; D2 every op of the imported
/// oplog equal to the source's; D3 every referenced attachment read back and matching its hash; D4 the staged paks and
/// IoStore containers intact, and those staged from the imported store holding what the source staging holds; D5 a
/// downloaded build equal, file for file, to the uploaded one.
/// Launch stands apart from the others and shares nothing with them: it has the engine install and launch the candidate
/// on the host it runs on, requires the launched server to be the candidate, and runs zen commands against it.
/// </summary>
[Help("Validates a checked-in Zen candidate by round-tripping cooked oplogs and staged builds through Builds storage.")]
[Help("Step=<SnapshotPublish|Stage|PublishStaged|SnapshotImport|StageSnapshot|RetrieveStaged|RetrieveHandoff|Launch>", "Step to run; RetrieveHandoff fetches the handoff of an earlier PublishStaged in place of SnapshotPublish, Stage and PublishStaged (development only)")]
[Help("Project=<path>", "Path to the .uproject; names the validation buckets")]
[Help("HandoffDir=<path>", "Directory the handoff is written to and read from; transported between agents by the graph. Not used by Launch")]
[Help("CookPlatforms=<a+b>", "Cook platforms whose Zen oplogs are validated, exported and imported")]
[Help("CookedDir=<path>", "SnapshotPublish only, for runs by hand against an existing cook: directory holding <platform>/ue.projectstore (default: <project>/Saved/Cooked)")]
[Help("StageArgumentsFile=<path>", "File holding the BuildCookRun arguments that stage the build; the job does not stage when absent")]
[Help("StagePayload=<name>", "Directory staging writes under its staging directory, for example Windows; names the staged payload")]
[Help("StageCookPlatform=<platform>", "Cook platform the staged build is made from")]
[Help("IncludeCachedDownload", "RetrieveStaged only: also download each build through an owned Zen build cache and require the cache to have served it")]
[Help("ExpectedZenVersion=<prefix>", "Version this agent's zen must report, as a prefix; guards against validating binaries the change does not contain")]
[Help("ReuseHandoffBuild=<id>", "RetrieveHandoff only: handoff build id a PublishStaged step reported")]
[Help("StoragePath=<path>", "Local Builds file storage to use instead of the cloud host, for runs outside Horde")]
[Help("UnrealTraceChannels=<a,b>","Trace every UnrealPak the step runs, staging's included, on these channels; the traces go to the step's evidence directory")]
[Help("ZenTraceChannels=<a,b>", "Trace every zen and zenserver the step runs or uses on these channels; the traces go to the step's evidence directory")]
public class ZenValidation : BuildCommand
{
	/// <summary>
	/// Version of the handoff layout; a handoff or source state of another version is rejected.
	/// </summary>
	const int SchemaVersion = 6;
	/// <summary>
	/// Builds storage namespace that holds the validation's snapshots and builds.
	/// </summary>
	const string Namespace = "ue.oplog";
	/// <summary>
	/// Name of the payload that holds the candidate zen and zenserver binaries.
	/// </summary>
	const string CandidatePayload = "zen-candidate-binaries";
	/// <summary>
	/// Build part name the handoff is uploaded under.
	/// </summary>
	const string HandoffPart = "zen-validation-handoff";
	/// <summary>
	/// File name of the handoff within a handoff directory.
	/// </summary>
	const string HandoffFileName = "handoff.json";

	/// <summary>
	/// File name of the marker in a cook directory that names its Zen project and oplog.
	/// </summary>
	const string ProjectStoreMarkerName = "ue.projectstore";
	/// <summary>
	/// Port of the engine's default local Zen server, which staging uses.
	/// </summary>
	const int DefaultZenPort = 8558;
	/// <summary>
	/// Number of times a snapshot import is attempted while Builds storage answers 404 for content the export wrote.
	/// </summary>
	const int MaxImportAttempts = 6;
	/// <summary>
	/// Platform component of the payload bucket name and of a build's metadata. Only keeps validation builds apart from others in
	/// storage; it says nothing about what was staged.
	/// </summary>
	const string PayloadBucketPlatform = "windowsclient";
	/// <summary>
	/// Prefix that marks a line of a staged payload's contents as a pak entry rather than an IoStore chunk.
	/// </summary>
	const string PakEntryPrefix = "pak:";

	/// <summary>
	/// Mount point of the root directory that a cook directory mirrors; pak mount points lie at or under it.
	/// </summary>
	const string PakMountRoot = "../../../";

	/// <summary>
	/// Environment variable that carries the cloud access token to child tools. Children always read the token under this name,
	/// whatever name the host injected it under.
	/// </summary>
	const string AccessTokenEnvVar = "UE-CloudDataCacheAccessToken";

	/// <summary>
	/// Base names of the executables that make up the candidate payload.
	/// </summary>
	static readonly string[] s_candidateExecutables = ["zen", "zenserver"];
	/// <summary>
	/// Deadline for a tool run that transfers no bulk data.
	/// </summary>
	static readonly TimeSpan s_metadataDeadline = TimeSpan.FromMinutes(5);
	/// <summary>
	/// Deadline for an upload, a download, a snapshot export or a snapshot import. Bounds a hang; it is not a time budget.
	/// </summary>
	static readonly TimeSpan s_transferDeadline = TimeSpan.FromMinutes(30);
	/// <summary>
	/// Deadline for a validation phase. Bounds a hang; it is not a time budget.
	/// </summary>
	static readonly TimeSpan s_validationDeadline = TimeSpan.FromMinutes(30);
	/// <summary>
	/// Wait between two attempts of a snapshot import.
	/// </summary>
	static readonly TimeSpan s_importRetryDelay = TimeSpan.FromMinutes(2);
	/// <summary>
	/// JSON options for the handoff, the inventories and the other files this command writes and reads back.
	/// </summary>
	static readonly JsonSerializerOptions s_jsonOptions = new() { PropertyNamingPolicy = JsonNamingPolicy.CamelCase, WriteIndented = true };

	/// <summary>
	/// Step of the validation; each graph node runs one.
	/// </summary>
	enum Step
	{
		/// <summary>
		/// Validates the cooked oplogs on the source machine and exports them as snapshots.
		/// </summary>
		SnapshotPublish,
		/// <summary>
		/// Stages from the source cook store and checks the staged containers.
		/// </summary>
		Stage,
		/// <summary>
		/// Uploads the staged payloads and the candidate binaries to Builds storage and writes the handoff.
		/// </summary>
		PublishStaged,
		/// <summary>
		/// Fetches the handoff of an earlier PublishStaged in place of SnapshotPublish, Stage and PublishStaged; development only.
		/// </summary>
		RetrieveHandoff,
		/// <summary>
		/// Imports the snapshots into a Zen server of its own and checks the imported oplogs against the handoff.
		/// </summary>
		SnapshotImport,
		/// <summary>
		/// Stages from the imported cook store and compares the result with the source staging.
		/// </summary>
		StageSnapshot,
		/// <summary>
		/// Downloads the uploaded builds and requires them to equal what was uploaded.
		/// </summary>
		RetrieveStaged,
		/// <summary>
		/// Has the engine launch the candidate on this host and checks the launched server; uses no handoff and no storage.
		/// </summary>
		Launch
	}

	/// <summary>
	/// A file of an inventoried directory with its size and checksum.
	/// </summary>
	/// <param name="RelativePath">Path relative to the inventoried directory, with forward slashes.</param>
	/// <param name="Length">Size in bytes.</param>
	/// <param name="Sha256">SHA-256 of the content as lowercase hex.</param>
	sealed record FileEntry(string RelativePath, long Length, string Sha256);

	/// <summary>
	/// Where the validation's snapshots and builds are stored: a cloud host, or local Builds file storage for runs outside Horde.
	/// </summary>
	/// <param name="Host">Cloud host; null when local file storage is used.</param>
	/// <param name="Namespace">Builds storage namespace.</param>
	/// <param name="Project">Project component of the bucket names.</param>
	/// <param name="Branch">Branch component of the bucket names.</param>
	/// <param name="AssumeHttp2">Whether the tools are told to assume HTTP/2 on the cloud host.</param>
	/// <param name="StoragePath">Local Builds file storage used instead of the cloud host; null when the cloud host is used.</param>
	sealed record Storage(string Host, string Namespace, string Project, string Branch, bool AssumeHttp2, string StoragePath)
	{
		/// <summary>
		/// Bucket that holds the uploaded payloads and the handoff build.
		/// </summary>
		/// <remarks>
		/// Staged-build buckets keep the project's casing; snapshot buckets are sanitized, as the publishing tasks do.
		/// </remarks>
		/// <returns>The bucket name.</returns>
		public string PayloadBucket() => $"{Project}.staged-build.{Branch}.{PayloadBucketPlatform}";
		/// <summary>
		/// Bucket that holds the snapshots of one cook platform; sanitized, as the publishing tasks do.
		/// </summary>
		/// <param name="platform">Cook platform.</param>
		/// <returns>The bucket name.</returns>
		public string SnapshotBucket(string platform) => $"{ICloudStorage.SanitizeBucketValue(Project)}.oplog.{Branch}.{ICloudStorage.SanitizeBucketValue(platform)}";
	}

	/// <summary>
	/// An exported cook store: the oplog of one cook platform on the source machine, its snapshot and the handoff members that
	/// describe it.
	/// </summary>
	/// <param name="Platform">Cook platform.</param>
	/// <param name="ProjectId">Zen project id on the source machine.</param>
	/// <param name="OplogId">Zen oplog id on the source machine.</param>
	/// <param name="CookRoot">The cook directory relative to the source Zen project root, as file entries' serverpath spells
	/// it.</param>
	/// <param name="OpCount">Number of ops in the source oplog.</param>
	/// <param name="SnapshotId">Id the snapshot is stored under.</param>
	/// <param name="BaselineMember">Handoff member that holds one digest per op of the source oplog.</param>
	/// <param name="BaselineSha256">SHA-256 of the baseline member.</param>
	/// <param name="UncoveredMember">Handoff member that lists the files of the source cook directory that no file entry of the oplog
	/// covers, so a snapshot does not carry them: the cooker wrote them beside the store, not into it.</param>
	/// <param name="UncoveredSha256">SHA-256 of the uncovered member.</param>
	sealed record CookStore(string Platform, string ProjectId, string OplogId, string CookRoot, int OpCount, string SnapshotId, string BaselineMember, string BaselineSha256, string UncoveredMember, string UncoveredSha256);

	/// <summary>
	/// A directory uploaded as a build: a staged build or the candidate binaries.
	/// </summary>
	/// <remarks>
	/// Between the Stage and PublishStaged steps a staged payload carries only its name and contents; PublishStaged fills in the rest.
	/// </remarks>
	/// <param name="Name">Payload name; for a staged payload, the directory staging writes under its staging directory.</param>
	/// <param name="BuildId">Id of the build that holds the payload.</param>
	/// <param name="PartId">Id of the build part that holds the payload.</param>
	/// <param name="InventoryMember">Handoff member that lists the payload's files with their sizes and checksums.</param>
	/// <param name="InventorySha256">SHA-256 of the inventory member.</param>
	/// <param name="ContentsMember">Handoff member that lists the pak entries and IoStore chunks of a staged payload; it is null for a
	/// payload that was not staged.</param>
	/// <param name="ContentsSha256">SHA-256 of the contents member; null for a payload that was not staged.</param>
	sealed record Payload(string Name, string BuildId, string PartId, string InventoryMember, string InventorySha256, string ContentsMember, string ContentsSha256);

	/// <summary>
	/// What the source machine records for the steps on other machines, and between its own steps: the storage used, the exported
	/// cook stores and the payloads.
	/// </summary>
	/// <param name="SchemaVersion">Version of the handoff layout.</param>
	/// <param name="JobId">Job the handoff belongs to.</param>
	/// <param name="SourceMachine">Name of the source machine.</param>
	/// <param name="ReusedFromJob">Job whose handoff the RetrieveHandoff step fetched; null for a handoff this job produced.</param>
	/// <param name="Storage">Storage the snapshots and builds are in.</param>
	/// <param name="CookStores">Exported cook stores, one per cook platform.</param>
	/// <param name="Payloads">Payloads: the staged ones after Stage, and the uploaded ones with the candidate binaries after
	/// PublishStaged.</param>
	sealed record Handoff(int SchemaVersion, string JobId, string SourceMachine, string ReusedFromJob, Storage Storage, List<CookStore> CookStores, List<Payload> Payloads);

	/// <summary>
	/// An oplog on a local Zen server.
	/// </summary>
	/// <param name="HostUrl">Base URL of the server.</param>
	/// <param name="ProjectId">Zen project id.</param>
	/// <param name="OplogId">Zen oplog id.</param>
	sealed record ZenOplog(string HostUrl, string ProjectId, string OplogId)
	{
		/// <summary>
		/// URL of the oplog on its server.
		/// </summary>
		public string Url => $"{HostUrl}/prj/{ProjectId}/oplog/{OplogId}";
	}

	/// <summary>
	/// A staged payload, the BuildCookRun arguments that produce it and the cook platform it stages from.
	/// </summary>
	/// <param name="PayloadName">Name of the staged payload.</param>
	/// <param name="CookPlatform">Cook platform the payload is staged from.</param>
	/// <param name="Arguments">BuildCookRun arguments that stage the payload.</param>
	sealed record StageTarget(string PayloadName, string CookPlatform, string Arguments);

	/// <summary>
	/// Failure of a child tool, with the exit code it ended with.
	/// </summary>
	/// <param name="exitCode">Exit code of the tool.</param>
	/// <param name="message">Description of the failure.</param>
	sealed class ToolFailedException(int exitCode, string message) : AutomationException(message)
	{
		/// <summary>
		/// Exit code of the tool.
		/// </summary>
		public int ExitCode { get; } = exitCode;
	}

	/// <summary>
	/// What the ops of an oplog reference, collected while the oplog is digested.
	/// </summary>
	sealed class OplogContents
	{
		/// <summary>
		/// Referenced attachments by hash; the value is true for an object attachment and false for a binary one.
		/// </summary>
		public ConcurrentDictionary<IoHash, bool> Attachments { get; } = [];
		/// <summary>
		/// File entries that have content, as server path and content hash.
		/// </summary>
		public List<(string ServerPath, IoHash Hash)> Files { get; } = [];
		/// <summary>
		/// Server paths of the files an AdditionalFilesToStage op lists. Staging fetches them from Zen itself, so they are
		/// cook-store content without being files of the cook directory.
		/// </summary>
		public List<string> AdditionalFilesToStage { get; } = [];
	}

	/// <summary>
	/// The parameters, directories and report of one step's run.
	/// </summary>
	sealed class Session
	{
		/// <summary>
		/// Job id, or "local" outside a job; names the job's scratch.
		/// </summary>
		public string Id { get; init; }
		/// <summary>
		/// Project whose cook is validated.
		/// </summary>
		public FileReference ProjectFile { get; init; }
		/// <summary>
		/// Cook platforms whose oplogs the job validates, exports and imports.
		/// </summary>
		public string[] CookPlatforms { get; init; }
		/// <summary>
		/// Directory that holds one cook directory per platform.
		/// </summary>
		public DirectoryReference CookedDir { get; init; }
		/// <summary>
		/// What the job stages; null when it does not stage.
		/// </summary>
		public StageTarget StageTarget { get; init; }
		/// <summary>
		/// Handoff build id the RetrieveHandoff step fetches; null when none was given.
		/// </summary>
		public string ReuseHandoffBuild { get; init; }
		/// <summary>
		/// Whether RetrieveStaged also downloads each build through an owned Zen build cache.
		/// </summary>
		public bool IncludeCachedDownload { get; init; }
		/// <summary>
		/// Trace channels of the UnrealPak runs; null when they are not traced.
		/// </summary>
		public string UnrealTraceChannels { get; init; }
		/// <summary>
		/// Trace channels of the zen runs and the Zen servers; null when they are not traced.
		/// </summary>
		public string ZenTraceChannels { get; init; }
		/// <summary>
		/// Directory the handoff is published to and read from; the graph transports it between machines. Null for the Launch step.
		/// </summary>
		public DirectoryReference HandoffDir { get; init; }
		/// <summary>
		/// Scratch directory of the step. The steps of a job on one machine share it, except RetrieveStaged, which has its own.
		/// </summary>
		public DirectoryReference Root { get; init; }
		/// <summary>
		/// Directory under the log folder that receives the step's tool logs and result files.
		/// </summary>
		public DirectoryReference EvidenceDir { get; init; }
		/// <summary>
		/// Storage the snapshots and builds go to and come from. Null for the Launch step.
		/// </summary>
		public Storage Storage { get; init; }
		/// <summary>
		/// The zen executable the step runs.
		/// </summary>
		public FileReference Zen { get; } = ZenUtils.GetZenExeLocation("zen");
		/// <summary>
		/// The UnrealPak executable the step runs.
		/// </summary>
		public FileReference UnrealPak { get; } = Project.GetUnrealPakLocation();
		/// <summary>
		/// Scratch directory the source machine assembles the handoff in.
		/// </summary>
		public DirectoryReference HandoffScratchDir => DirectoryReference.Combine(Root, "handoff");
		/// <summary>
		/// Staging directory of the Stage step, which PublishStaged uploads from.
		/// </summary>
		public DirectoryReference SourceStageDir => DirectoryReference.Combine(Root, "stage");
		/// <summary>
		/// Data directory of the Zen server the snapshots are imported into.
		/// </summary>
		public DirectoryReference ImportedDataDir => DirectoryReference.Combine(Root, "imported-data");
		/// <summary>
		/// Holds what SnapshotImport leaves for StageSnapshot besides the stores themselves.
		/// </summary>
		public DirectoryReference ImportedListDir => DirectoryReference.Combine(Root, "imported-lists");
		/// <summary>
		/// Staging directory of the StageSnapshot step.
		/// </summary>
		public DirectoryReference ImportedStageDir => DirectoryReference.Combine(Root, "stage-imported");
		/// <summary>
		/// Lines of the step's report.
		/// </summary>
		public List<string> Report { get; } = [];
	}

	/// <inheritdoc/>
	public override async Task<ExitCode> ExecuteAsync()
	{
		Step step = ParseRequiredEnumParamEnum<Step>("Step");
		FileReference projectFile = ParseRequiredFileReferenceParam("Project");

		string sharedDir = HordeEnvVars.SharedDirPath;
		DirectoryReference scratchDir = DirectoryReference.Combine(String.IsNullOrEmpty(sharedDir) ? DirectoryReference.Combine(Unreal.EngineDirectory, "Saved") : new DirectoryReference(sharedDir), "ZenValidation", "Scratch");

		StageTarget stageTarget = null;
		FileReference stageArgumentsFile = ParseOptionalFileReferenceParam("StageArgumentsFile");
		if (stageArgumentsFile != null)
		{
			// The arguments carry quoted values of their own, so they come in a file rather than on the command line.
			stageTarget = new StageTarget(ParseRequiredStringParam("StagePayload"), ParseRequiredStringParam("StageCookPlatform"), (await File.ReadAllTextAsync(stageArgumentsFile.FullName)).Trim());
		}

		// The steps of a job are separate processes, so they find the job's scratch by its id.
		string sessionId = String.IsNullOrEmpty(HordeEnvVars.JobId) ? "local" : HordeEnvVars.JobId;
		DirectoryReference jobDir = DirectoryReference.Combine(scratchDir, sessionId);
		Session session = new()
		{
			Id = sessionId,
			ProjectFile = projectFile,
			CookPlatforms = (ParseOptionalStringParam("CookPlatforms") ?? "").Split('+', StringSplitOptions.RemoveEmptyEntries),
			CookedDir = ParseOptionalDirectoryReferenceParam("CookedDir") ?? DirectoryReference.Combine(projectFile.Directory, "Saved", "Cooked"),
			StageTarget = stageTarget,
			ReuseHandoffBuild = ParseOptionalStringParam("ReuseHandoffBuild"),
			IncludeCachedDownload = ParseParam("IncludeCachedDownload"),
			UnrealTraceChannels = ParseOptionalStringParam("UnrealTraceChannels") is { Length: > 0 } unrealTraceChannels ? unrealTraceChannels : null,
			ZenTraceChannels = ParseOptionalStringParam("ZenTraceChannels") is { Length: > 0 } zenTraceChannels ? zenTraceChannels : null,
			HandoffDir = step == Step.Launch ? null : ParseRequiredDirectoryReferenceParam("HandoffDir"),
			Storage = step == Step.Launch ? null : ResolveStorage(projectFile.GetFileNameWithoutExtension()),
			// The download shares no state with the job's other steps, and their cleanup must not reach it when they share a machine.
			Root = step == Step.RetrieveStaged ? DirectoryReference.Combine(scratchDir, sessionId + ".download") : jobDir,
			EvidenceDir = DirectoryReference.Combine(new DirectoryReference(CommandUtils.CmdEnv.LogFolder), "ZenValidation", step.ToString())
		};
		DeleteAbandonedScratch(scratchDir, session.Root);
		// Per step: whether it is the job's first on its machine, and so starts from nothing whatever an earlier attempt left
		// there, and whether, once it has passed, a later step on that machine continues from its scratch.
		(bool startsFresh, bool keepsScratch) = step switch
		{
			Step.SnapshotPublish => (true, true),
			Step.Stage => (false, true),
			Step.PublishStaged => (session.CookPlatforms.Length == 0, false),
			Step.RetrieveHandoff => (true, false),
			Step.SnapshotImport => (true, session.StageTarget != null),
			Step.StageSnapshot => (false, false),
			Step.RetrieveStaged => (true, false),
			Step.Launch => (true, false),
			_ => throw new AutomationException("Unhandled step {0}", step)
		};
		if (startsFresh)
		{
			DeleteIfExists(session.Root);
		}
		DirectoryReference.CreateDirectory(session.Root);
		DeleteIfExists(session.EvidenceDir);
		DirectoryReference.CreateDirectory(session.EvidenceDir);
		Log.Logger.LogInformation("Zen validation {Step}: session {Session}, machine {Machine}, lease {Lease}, bucket {Bucket}",
			step, session.Id, Environment.MachineName, HordeEnvVars.LeaseId, session.Storage?.PayloadBucket());

		// A step that fails ends the job on this machine, so only a step that passed leaves scratch for the next one.
		bool passed = false;
		try
		{
			string expectedVersion = ParseOptionalStringParam("ExpectedZenVersion");
			if (!String.IsNullOrEmpty(expectedVersion))
			{
				string version = await ReadZenVersionAsync(session, "zen-version");
				if (version == null || !version.StartsWith(expectedVersion, StringComparison.Ordinal))
				{
					throw new AutomationException("{0} is version '{1}', not the expected '{2}': the change under validation does not hold the candidate binaries", session.Zen, version, expectedVersion);
				}
			}

			switch (step)
			{
				case Step.SnapshotPublish:
					await SnapshotPublishAsync(session);
					break;
				case Step.Stage:
					await StageSourceAsync(session);
					break;
				case Step.PublishStaged:
					await PublishStagedAsync(session);
					break;
				case Step.RetrieveHandoff:
					await RetrieveHandoffAsync(session);
					break;
				case Step.SnapshotImport:
					await SnapshotImportAsync(session);
					break;
				case Step.StageSnapshot:
					await StageSnapshotAsync(session);
					break;
				case Step.RetrieveStaged:
					await RetrieveStagedAsync(session);
					break;
				case Step.Launch:
					await LaunchAsync(session);
					break;
				default:
					throw new AutomationException("Unhandled step {0}", step);
			}
			passed = true;
		}
		catch (Exception ex)
		{
			session.Report.Add($"**Failed:** {ex.Message}");
			throw;
		}
		finally
		{
			// Neither the report nor the cleanup may replace the exception that decides the run.
			try
			{
				string text = $"Session `{session.Id}` on `{Environment.MachineName}`\n\n" + String.Join("\n", session.Report.Select(line => $"- {line}"));
				await CommandUtils.CreateHordeReportAsync($"Zen Validation {step}", "Step", "Summary", text);
			}
			catch (Exception ex)
			{
				Log.Logger.LogWarning(ex, "Unable to write the Zen validation report");
			}
			if (!(passed && keepsScratch))
			{
				try
				{
					DeleteIfExists(session.Root);
				}
				catch (Exception ex)
				{
					Log.Logger.LogWarning(ex, "Unable to delete the Zen validation scratch directory {Root}", session.Root);
				}
			}
		}
		return ExitCode.Success;
	}

	/// <summary>
	/// Deletes the scratch of jobs that no longer run. A cancelled job never reaches the step that deletes its scratch. Scratch
	/// untouched for a day belongs to no running job.
	/// </summary>
	/// <param name="scratchDir">Directory that holds one scratch directory per job.</param>
	/// <param name="root">This step's scratch, which is kept.</param>
	static void DeleteAbandonedScratch(DirectoryReference scratchDir, DirectoryReference root)
	{
		if (!DirectoryReference.Exists(scratchDir))
		{
			return;
		}
		foreach (DirectoryReference dir in DirectoryReference.EnumerateDirectories(scratchDir))
		{
			if (dir != root && Directory.GetLastWriteTimeUtc(dir.FullName) < DateTime.UtcNow.AddDays(-1))
			{
				try
				{
					FileUtils.ForceDeleteDirectory(dir);
				}
				catch (Exception ex)
				{
					Log.Logger.LogWarning(ex, "Unable to delete the abandoned Zen validation scratch directory {Dir}", dir);
				}
			}
		}
	}

	/// <summary>
	/// Deletes a directory with its content when it exists.
	/// </summary>
	/// <param name="dir">Directory to delete.</param>
	static void DeleteIfExists(DirectoryReference dir)
	{
		if (DirectoryReference.Exists(dir))
		{
			FileUtils.ForceDeleteDirectory(dir);
		}
	}

	/// <summary>
	/// Resolves the storage the step uses: the local file storage -StoragePath names, or the cloud host from the environment.
	/// </summary>
	/// <param name="projectName">Project name; names the validation buckets.</param>
	/// <returns>The storage.</returns>
	Storage ResolveStorage(string projectName)
	{
		string storagePath = ParseOptionalStringParam("StoragePath");
		string stream = storagePath != null ? "local" : HordeEnvVars.StreamId;
		if (String.IsNullOrEmpty(stream))
		{
			throw new AutomationException("Missing {0}; unable to name the validation bucket. Pass -StoragePath for runs outside Horde", HordeEnvKeys.StreamId);
		}
		// The project component keeps validation builds out of the project's normal build discovery.
		Storage storage = new(null, Namespace, projectName + "-zen-test", ICloudStorage.SanitizeBucketValue(stream), false, null);
		if (storagePath != null)
		{
			return storage with { StoragePath = new DirectoryReference(storagePath).FullName };
		}
		if (String.IsNullOrEmpty(ZenEnvVars.CloudPublishHost))
		{
			throw new AutomationException("Missing {0}; unable to determine the cloud host", ZenEnvKeys.CloudPublishHost);
		}
		if (String.IsNullOrEmpty(ZenEnvVars.CloudDataCacheAccessToken))
		{
			throw new AutomationException("Missing {0}; no access token for the cloud host", ZenEnvKeys.CloudDataCacheAccessToken);
		}
		return storage with { Host = ZenEnvVars.CloudPublishHost, AssumeHttp2 = String.Equals(ZenEnvVars.CloudPublishHttpVersion, "http2-only", StringComparison.OrdinalIgnoreCase) };
	}

	#region Steps

	/// <summary>
	/// SnapshotPublish step: validates each cooked oplog, exports it as a snapshot and writes the source state the Stage and PublishStaged steps
	/// continue from.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>Completes when every cook store is exported and the source state is written.</returns>
	static async Task SnapshotPublishAsync(Session session)
	{
		// Members are assembled in fresh scratch, so nothing an earlier run left in HandoffDir can enter this handoff.
		DirectoryReference handoffScratch = session.HandoffScratchDir;
		DirectoryReference.CreateDirectory(handoffScratch);

		if (session.StageTarget != null && session.CookedDir != DirectoryReference.Combine(session.ProjectFile.Directory, "Saved", "Cooked"))
		{
			throw new AutomationException("-CookedDir cannot be combined with staging, which stages from the project's own cook directory");
		}

		// Baselines and snapshots are taken before staging, which appends ops to the same oplogs.
		List<CookStore> cookStores = [];
		foreach (string platform in session.CookPlatforms)
		{
			cookStores.Add(await ExportCookStoreAsync(session, platform, handoffScratch));
		}
		RequireStoresForStaging(session, cookStores);

		Handoff state = new(SchemaVersion, session.Id, Environment.MachineName, null, session.Storage, cookStores, []);
		await WriteHandoffAsync(handoffScratch, state);
	}

	/// <summary>
	/// Stage step: stages the payload from its source cook store, checks its containers and records its contents in the source
	/// state.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>Completes when the payload is staged and the source state is written.</returns>
	static async Task StageSourceAsync(Session session)
	{
		Handoff state = await ReadSourceStateAsync(session);
		RequireStoresForStaging(session, state.CookStores);

		DirectoryReference handoffScratch = session.HandoffScratchDir;
		StageTarget target = session.StageTarget ?? throw new AutomationException("The Stage step needs -StageArgumentsFile");
		DeleteIfExists(session.SourceStageDir);
		await using ServerTrace trace = await StartSourceStagingTraceAsync(session, target);
		DirectoryReference payloadRoot = await StageAsync(session, target, session.SourceStageDir);
		(string contentsMember, string contentsSha256) = await CheckContainersAsync(session, target, payloadRoot, session.CookedDir, handoffScratch);
		await WriteHandoffAsync(handoffScratch, state with { Payloads = [new Payload(target.PayloadName, null, null, null, null, contentsMember, contentsSha256)] });
	}

	/// <summary>
	/// Starts a capture on the Zen server the source staging uses. Staging launches that server itself when none runs, and a
	/// capture cannot be started ahead of that, so with tracing on the server is started here the way staging would start it.
	/// A failure is logged and reported and leaves the launch to staging; it does not fail the step.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="target">Payload that is staged.</param>
	/// <returns>The capture; null when the step does not trace or the capture did not start.</returns>
	static async Task<ServerTrace> StartSourceStagingTraceAsync(Session session, StageTarget target)
	{
		if (session.ZenTraceChannels == null)
		{
			return null;
		}
		try
		{
			FileReference marker = FileReference.Combine(session.CookedDir, target.CookPlatform, ProjectStoreMarkerName);
			int port = JsonSerializer.Deserialize<ProjectStoreData>(await File.ReadAllBytesAsync(marker.FullName), ZenUtils.GetDefaultJsonSerializerOptions()).ZenServer.HostPort;
			if (!IsServerListening(port))
			{
				await StartEngineServerAsync(session, "source", marker, port);
			}
			return await ServerTrace.StartAsync(session, "source", port);
		}
		catch (Exception ex)
		{
			Log.Logger.LogWarning(ex, "Unable to trace the source Zen server during staging");
			session.Report.Add($"**Trace:** the source Zen server is not traced during staging: {ex.Message}");
			return null;
		}
	}

	/// <summary>
	/// PublishStaged step: uploads the staged payloads and the candidate binaries, completes the handoff, uploads it as a build and
	/// publishes it to the handoff directory.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>Completes when the handoff is published.</returns>
	static async Task PublishStagedAsync(Session session)
	{
		DirectoryReference handoffScratch = session.HandoffScratchDir;
		Handoff state;
		if (session.CookPlatforms.Length == 0)
		{
			// Without a cook this is the job's first step.
			DirectoryReference.CreateDirectory(handoffScratch);
			state = new(SchemaVersion, session.Id, Environment.MachineName, null, session.Storage, [], []);
		}
		else
		{
			state = await ReadSourceStateAsync(session);
		}
		// An export or staging that did not run for something this step was asked to cover would leave its gates unchecked without a failure.
		if (!state.CookStores.Select(store => store.Platform).SequenceEqual(session.CookPlatforms))
		{
			throw new AutomationException("This machine exported the cook stores '{0}', not the '{1}' this job covers", String.Join("+", state.CookStores.Select(store => store.Platform)), String.Join("+", session.CookPlatforms));
		}
		string[] staged = session.StageTarget == null ? [] : [session.StageTarget.PayloadName];
		if (!state.Payloads.Select(payload => payload.Name).SequenceEqual(staged))
		{
			throw new AutomationException("This machine staged the payloads '{0}', not the '{1}' this job covers", String.Join("+", state.Payloads.Select(payload => payload.Name)), String.Join("+", staged));
		}

		List<Payload> payloads = [];
		foreach (Payload stagedPayload in state.Payloads)
		{
			Payload uploaded = await UploadPayloadAsync(session, stagedPayload.Name, DirectoryReference.Combine(session.SourceStageDir, stagedPayload.Name), handoffScratch);
			payloads.Add(uploaded with { ContentsMember = stagedPayload.ContentsMember, ContentsSha256 = stagedPayload.ContentsSha256 });
		}

		DirectoryReference candidateRoot = DirectoryReference.Combine(session.Root, "payload", CandidatePayload);
		DirectoryReference.CreateDirectory(candidateRoot);
		foreach (string executable in s_candidateExecutables)
		{
			FileReference source = ZenUtils.GetZenExeLocation(executable);
			FileReference.Copy(source, FileReference.Combine(candidateRoot, source.GetFileName()), true);
		}
		payloads.Add(await UploadPayloadAsync(session, CandidatePayload, candidateRoot, handoffScratch));

		await WriteHandoffAsync(handoffScratch, state with { Payloads = payloads });

		// Also kept in storage so the importing steps can be developed against this handoff without another cook.
		string handoffBuildId = CbObjectId.NewObjectId().ToString();
		List<FileEntry> members = await InventoryAsync(handoffScratch);
		await RunPhaseAsync(session, "Handoff upload", () => UploadBuildAsync(session, "handoff", handoffScratch, HandoffPart, members, handoffBuildId, CbObjectId.NewObjectId().ToString()));
		session.Report.Add($"Handoff build `{handoffBuildId}`");
		Log.Logger.LogInformation("Zen validation handoff build: {BuildId}", handoffBuildId);

		// The graph tags this directory once the node succeeds, so a failed upload never yields an accepted handoff.
		PublishHandoff(handoffScratch, members, session.HandoffDir);
	}

	/// <summary>
	/// RetrieveHandoff step: fetches the handoff of an earlier PublishStaged, rebinds it to this job and publishes it to the handoff
	/// directory.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>Completes when the handoff is published.</returns>
	static async Task RetrieveHandoffAsync(Session session)
	{
		if (String.IsNullOrEmpty(session.ReuseHandoffBuild))
		{
			throw new AutomationException("-ReuseHandoffBuild is required for the RetrieveHandoff step");
		}
		DirectoryReference handoffScratch = session.HandoffScratchDir;
		await RunPhaseAsync(session, "Handoff download", () => RunToolAsync(session, session.Zen, "handoff-download", s_transferDeadline,
			DownloadArguments(session, "handoff-download", handoffScratch, session.ReuseHandoffBuild, "--build-part-name", HandoffPart, "--force", "--zen-cache-upload=false")));

		FileReference handoffFile = FileReference.Combine(handoffScratch, HandoffFileName);
		Handoff handoff = JsonSerializer.Deserialize<Handoff>(await File.ReadAllBytesAsync(handoffFile.FullName), s_jsonOptions);
		if (handoff == null || handoff.SchemaVersion != SchemaVersion)
		{
			throw new AutomationException("Unsupported handoff schema in build {0}", session.ReuseHandoffBuild);
		}
		// Rebinding to this job lets the importing steps' ownership check pass; ReusedFromJob keeps the run from counting as a validation.
		handoff = handoff with { JobId = session.Id, ReusedFromJob = handoff.JobId };
		await WriteHandoffAsync(handoffScratch, handoff);
		session.Report.Add($"Reusing handoff build `{session.ReuseHandoffBuild}` from job `{handoff.ReusedFromJob}`: development only, not a validation result");
		PublishHandoff(handoffScratch, await InventoryAsync(handoffScratch), session.HandoffDir);
	}

	/// <summary>
	/// SnapshotImport step: imports the cook stores of the handoff into a Zen server on fresh data and requires D1, D2 and D3 of each
	/// imported oplog.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>Completes when every cook store is imported and has passed its gates.</returns>
	static async Task SnapshotImportAsync(Session session)
	{
		Handoff handoff = await ReadHandoffAsync(session);
		if (handoff.CookStores.Count == 0)
		{
			throw new AutomationException("The handoff holds no cook store to import");
		}

		// A fresh data directory: existing content must not be able to stand in for a broken import.
		DirectoryReference dataDir = session.ImportedDataDir;
		DirectoryReference.CreateDirectory(session.ImportedListDir);

		if (session.StageTarget == null)
		{
			// Without staging any unused port serves, and nothing else on the machine is disturbed.
			int port = FindUnusedPort();
			await using OwnedServer server = await OwnedServer.StartAsync(session, "imported", dataDir, port);
			await ImportCookStoresAsync(session, handoff, port);
			await server.StopAsync();
			return;
		}

		// Whatever an earlier job cooked on this machine must not stand in for the import either.
		DeleteImportedCookDirs(session);
		try
		{
			await RunWithStagingServerAsync(session, () => ImportCookStoresAsync(session, handoff, DefaultZenPort));
		}
		catch
		{
			DeleteImportedCookDirs(session);
			throw;
		}
	}

	/// <summary>
	/// Where an imported store's cook directory goes.
	/// </summary>
	/// <remarks>
	/// When the job stages it is the project's own cook directory, where a consumer of a snapshot puts it: files the cook wrote for
	/// staging, the chunk manifests among them, name cooked files by their path under the workspace. Otherwise nothing reads it and
	/// it stays in scratch.
	/// </remarks>
	/// <param name="session">The step's session.</param>
	/// <returns>The directory that holds one imported cook directory per platform.</returns>
	static DirectoryReference ImportedCookedDir(Session session)
	{
		return session.StageTarget != null ? session.CookedDir : DirectoryReference.Combine(session.Root, "imported");
	}

	/// <summary>
	/// Deletes the imported cook directories. They name a Zen project that ends with this job's scratch, so they must not outlive
	/// it.
	/// </summary>
	/// <param name="session">The step's session.</param>
	static void DeleteImportedCookDirs(Session session)
	{
		foreach (string platform in session.CookPlatforms)
		{
			DeleteIfExists(DirectoryReference.Combine(session.CookedDir, platform));
		}
	}

	/// <summary>
	/// StageSnapshot step, D4. The imported store must stage like the source one did, on unchanged staging code.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>Completes when the payload staged from the imported store matches the source staging.</returns>
	static async Task StageSnapshotAsync(Session session)
	{
		// Nothing the staging server and its cook directories were set up for may outlive the step, however it ends.
		try
		{
			StageTarget target = session.StageTarget ?? throw new AutomationException("The StageSnapshot step needs -StageArgumentsFile");
			Handoff handoff = await ReadHandoffAsync(session);
			RequireStoresForStaging(session, handoff.CookStores);
			CookStore missing = handoff.CookStores.FirstOrDefault(store => !FileReference.Exists(FileReference.Combine(session.CookedDir, store.Platform, ProjectStoreMarkerName)));
			if (missing != null)
			{
				throw new AutomationException("The {0} cook store was not imported on this machine by this job's import step", missing.Platform);
			}
			Payload payload = handoff.Payloads.First(payload => payload.Name == target.PayloadName);
			CookStore store = handoff.CookStores.First(store => String.Equals(store.Platform, target.CookPlatform, StringComparison.OrdinalIgnoreCase));

			DeleteIfExists(session.ImportedStageDir);
			await RunWithStagingServerAsync(session, async () =>
			{
				DirectoryReference payloadRoot = await StageAsync(session, target, session.ImportedStageDir);
				(string contentsMember, _) = await CheckContainersAsync(session, target, payloadRoot, session.CookedDir, session.EvidenceDir);
				await RunPhaseAsync(session, $"D4 staging membership {target.PayloadName}", () => CompareStagingAsync(session, target, payload, store, payloadRoot, FileReference.Combine(session.EvidenceDir, contentsMember)));
			});
		}
		finally
		{
			DeleteImportedCookDirs(session);
		}
	}

	/// <summary>
	/// RetrieveStaged step: downloads every payload of the handoff and requires D5 of it.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>Completes when every payload has passed.</returns>
	static async Task RetrieveStagedAsync(Session session)
	{
		Handoff handoff = await ReadHandoffAsync(session);
		foreach (Payload payload in handoff.Payloads)
		{
			await DownloadPayloadAsync(session, payload);
		}
	}

	/// <summary>
	/// Launch step: has the engine install and launch the candidate through ZenLaunch, as a cook does, requires the launched
	/// server to be the candidate, runs project store commands against it, stops it and requires the port to be closed.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>Completes when the launched server has passed and is stopped.</returns>
	static async Task LaunchAsync(Session session)
	{
		const string Name = "launched";
		string hostUrl = $"http://localhost:{DefaultZenPort}";
		await RunWithEngineServerAsync(session, Name, DirectoryReference.Combine(session.Root, "data"), start: async () =>
		{
			await RunToolAsync(session, ZenUtils.GetZenExeLocation("ZenLaunch"), $"{Name}-launch", s_metadataDeadline, [session.ProjectFile.FullName, $"-SponsorProcessID={Environment.ProcessId}"]);
			await WaitForServerAsync(Name, DefaultZenPort);
		}, body: async () =>
		{
			using HttpClient client = CreateZenClient(DefaultZenPort);
			await RunPhaseAsync(session, $"Candidate identity ({Name})", () => CheckCandidateServerAsync(session, client, hostUrl, Name));
			await RunPhaseAsync(session, "Project store commands", async () =>
			{
				string projectId = $"zenvalidation.launch.{session.Id}";
				await RunToolAsync(session, session.Zen, "project-create", s_metadataDeadline,
					["project-create", projectId, Unreal.RootDirectory.FullName, Unreal.EngineDirectory.FullName, session.ProjectFile.Directory.FullName, session.ProjectFile.FullName, "--hosturl", hostUrl]);
				await RunToolAsync(session, session.Zen, "oplog-create", s_metadataDeadline, ["oplog-create", "--project", projectId, "--oplog", Name, "--hosturl", hostUrl]);
				await RunToolAsync(session, session.Zen, "project-info", s_metadataDeadline, ["project-info", projectId, Name, "--hosturl", hostUrl]);
				await RunToolAsync(session, session.Zen, "project-drop", s_metadataDeadline, ["project-drop", projectId, "--dryrun=false", "--hosturl", hostUrl], "Would drop");
			});
		});
		if (IsServerListening(DefaultZenPort))
		{
			throw new AutomationException("A server still listens on port {0} after the {1} Zen server was stopped", DefaultZenPort, Name);
		}
	}

	/// <summary>
	/// Writes the handoff file into a directory.
	/// </summary>
	/// <param name="dir">Directory to write the file into.</param>
	/// <param name="handoff">Handoff to write.</param>
	/// <returns>Completes when the file is written.</returns>
	static Task WriteHandoffAsync(DirectoryReference dir, Handoff handoff)
	{
		return File.WriteAllBytesAsync(FileReference.Combine(dir, HandoffFileName).FullName, JsonSerializer.SerializeToUtf8Bytes(handoff, s_jsonOptions));
	}

	/// <summary>
	/// Reads the job's state on the source machine: the handoff as far as the steps before this one have built it.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>The source state.</returns>
	static async Task<Handoff> ReadSourceStateAsync(Session session)
	{
		FileReference file = FileReference.Combine(session.HandoffScratchDir, HandoffFileName);
		if (!FileReference.Exists(file))
		{
			throw new AutomationException("{0} is missing: an earlier step of the job did not pass on this machine, or a later one failed and removed the job's scratch", file);
		}
		Handoff state = JsonSerializer.Deserialize<Handoff>(await File.ReadAllBytesAsync(file.FullName), s_jsonOptions);
		if (state == null || state.SchemaVersion != SchemaVersion || state.Storage != session.Storage)
		{
			throw new AutomationException("{0} was not written by this job's earlier steps", file);
		}
		return state;
	}

	/// <summary>
	/// Reads the handoff the graph delivered. It must be this job's, and its candidate the one this agent runs.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <returns>The handoff.</returns>
	static async Task<Handoff> ReadHandoffAsync(Session session)
	{
		FileReference handoffFile = FileReference.Combine(session.HandoffDir, HandoffFileName);
		Handoff handoff = JsonSerializer.Deserialize<Handoff>(await File.ReadAllBytesAsync(handoffFile.FullName), s_jsonOptions);
		if (handoff == null || handoff.SchemaVersion != SchemaVersion)
		{
			throw new AutomationException("Unsupported handoff schema in {0}", handoffFile);
		}
		if (!String.Equals(handoff.JobId, session.Id, StringComparison.Ordinal))
		{
			throw new AutomationException("Handoff belongs to job '{0}', not this job", handoff.JobId);
		}
		if (handoff.Storage != session.Storage)
		{
			throw new AutomationException("Handoff storage {0} differs from this step's {1}", handoff.Storage, session.Storage);
		}
		if (handoff.CookStores == null || handoff.Payloads == null || handoff.Payloads.Count == 0 ||
			handoff.CookStores.Select(store => store.Platform).Distinct(StringComparer.OrdinalIgnoreCase).Count() != handoff.CookStores.Count ||
			handoff.Payloads.Select(payload => payload.Name).Distinct(StringComparer.OrdinalIgnoreCase).Count() != handoff.Payloads.Count)
		{
			throw new AutomationException("Handoff {0} has no payload, or repeats a cook store or payload", handoffFile);
		}
		// A staged payload this job does not stage, or the reverse, would leave its staging gate unchecked without a failure.
		if (!handoff.Payloads.Where(payload => payload.ContentsMember != null).Select(payload => payload.Name).SequenceEqual(session.StageTarget == null ? [] : [session.StageTarget.PayloadName]))
		{
			throw new AutomationException("Handoff's staged payloads differ from the ones this job stages");
		}
		FileReference.Copy(handoffFile, FileReference.Combine(session.EvidenceDir, HandoffFileName));
		session.Report.Add($"Source machine `{handoff.SourceMachine}`, this machine `{Environment.MachineName}`");
		if (handoff.ReusedFromJob != null)
		{
			session.Report.Add($"Handoff reused from job `{handoff.ReusedFromJob}`: development only, not a validation result");
		}

		// The candidate payload is the candidate itself, so this agent's synced binaries must be the ones the source machine uploaded.
		Payload candidate = handoff.Payloads.FirstOrDefault(payload => payload.Name == CandidatePayload) ?? throw new AutomationException("Handoff lacks the {0} payload", CandidatePayload);
		List<FileEntry> candidateInventory = await ReadInventoryMemberAsync(session, candidate);
		foreach (string executable in s_candidateExecutables)
		{
			FileReference local = ZenUtils.GetZenExeLocation(executable);
			FileEntry uploaded = candidateInventory.FirstOrDefault(entry => String.Equals(entry.RelativePath, local.GetFileName(), StringComparison.OrdinalIgnoreCase));
			if (uploaded == null || !String.Equals(uploaded.Sha256, await HashFileAsync(local), StringComparison.OrdinalIgnoreCase))
			{
				throw new AutomationException("Candidate {0} on this agent differs from the one the source machine uploaded", local);
			}
		}
		return handoff;
	}

	/// <summary>
	/// Requires the cook store the job stages from. Staging from a cook store that was not validated and exported, or imported,
	/// would put an unchecked store under the staging gates.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="cookStores">Cook stores the run covers.</param>
	static void RequireStoresForStaging(Session session, List<CookStore> cookStores)
	{
		StageTarget target = session.StageTarget;
		if (target != null && !cookStores.Any(store => String.Equals(store.Platform, target.CookPlatform, StringComparison.OrdinalIgnoreCase)))
		{
			throw new AutomationException("Staging {0} needs the {1} cook store, which this run does not cover", target.PayloadName, target.CookPlatform);
		}
	}

	/// <summary>
	/// Copies exactly the assembled members; a file an earlier run left in the destination is overwritten or ignored, never trusted.
	/// </summary>
	/// <param name="handoffScratch">Directory the members were assembled in.</param>
	/// <param name="members">Members to copy.</param>
	/// <param name="handoffDir">Handoff directory to copy them to.</param>
	static void PublishHandoff(DirectoryReference handoffScratch, List<FileEntry> members, DirectoryReference handoffDir)
	{
		DirectoryReference.CreateDirectory(handoffDir);
		foreach (FileEntry member in members)
		{
			FileReference.Copy(FileReference.Combine(handoffScratch, member.RelativePath), FileReference.Combine(handoffDir, member.RelativePath), true);
		}
	}

	/// <summary>
	/// Requires a member of the delivered handoff to match the checksum the handoff records for it.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="member">File name of the member.</param>
	/// <param name="sha256">SHA-256 the handoff records for the member.</param>
	/// <returns>The member's file in the handoff directory.</returns>
	static async Task<FileReference> VerifyMemberAsync(Session session, string member, string sha256)
	{
		if (member != Path.GetFileName(member))
		{
			throw new AutomationException("Handoff member name is not a plain file name: {0}", member);
		}
		FileReference file = FileReference.Combine(session.HandoffDir, member);
		if (!String.Equals(await HashFileAsync(file), sha256, StringComparison.OrdinalIgnoreCase))
		{
			throw new AutomationException("Handoff member {0} does not match its recorded checksum", file);
		}
		return file;
	}

	/// <summary>
	/// Reads the inventory of a payload from the delivered handoff, after verifying its checksum.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="payload">Payload whose inventory is read.</param>
	/// <returns>The files of the payload; never empty.</returns>
	static async Task<List<FileEntry>> ReadInventoryMemberAsync(Session session, Payload payload)
	{
		FileReference file = await VerifyMemberAsync(session, payload.InventoryMember, payload.InventorySha256);
		List<FileEntry> inventory = JsonSerializer.Deserialize<List<FileEntry>>(await File.ReadAllBytesAsync(file.FullName), s_jsonOptions);
		if (inventory == null || inventory.Count == 0)
		{
			throw new AutomationException("Handoff inventory {0} is empty", file);
		}
		return inventory;
	}

	#endregion

	#region Cook stores

	/// <summary>
	/// Exports the cook store of one platform as a snapshot: requires D1 of the source oplog, writes its D2 baseline and its
	/// uncovered cook files as handoff members, and requires the source to be unchanged by the export.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="platform">Cook platform.</param>
	/// <param name="memberDir">Directory the handoff members are written to.</param>
	/// <returns>The exported cook store.</returns>
	static async Task<CookStore> ExportCookStoreAsync(Session session, string platform, DirectoryReference memberDir)
	{
		FileReference marker = FileReference.Combine(session.CookedDir, platform, ProjectStoreMarkerName);
		ZenServerStoreData store = JsonSerializer.Deserialize<ProjectStoreData>(await File.ReadAllBytesAsync(marker.FullName), ZenUtils.GetDefaultJsonSerializerOptions())?.ZenServer;
		if (store == null || !store.IsLocalHost || String.IsNullOrEmpty(store.ProjectId) || String.IsNullOrEmpty(store.OplogId))
		{
			throw new AutomationException("{0} does not name a local Zen project and oplog", marker);
		}
		ZenOplog oplog = new($"http://localhost:{store.HostPort}", store.ProjectId, store.OplogId);
		using HttpClient client = CreateZenClient(store.HostPort);

		// The cook's server can end with the cook's node. The engine starts it again on the same data, as staging would.
		if (!IsServerListening(store.HostPort))
		{
			await RunPhaseAsync(session, "Zen server start (source)", () => StartEngineServerAsync(session, "source", marker, store.HostPort));
		}
		await using ServerTrace trace = await ServerTrace.StartAsync(session, $"source-{platform}", store.HostPort);

		await RunPhaseAsync(session, $"Candidate identity (source, {platform})", () => CheckCandidateServerAsync(session, client, oplog.HostUrl, $"source-{platform}"));
		await RunPhaseAsync(session, $"D1 source {platform}", () => ValidateOplogAsync(session, client, oplog, $"source-validate.{platform}.json"));

		string baselineMember = $"source-ops.{platform}.txt";
		FileReference baselineFile = FileReference.Combine(memberDir, baselineMember);
		string uncoveredMember = $"uncovered-cook-files.{platform}.txt";
		FileReference uncoveredFile = FileReference.Combine(memberDir, uncoveredMember);
		int opCount = 0;
		string cookRoot = null;
		DirectoryReference looseFileRoot = null;
		OplogContents contents = new();
		await RunPhaseAsync(session, $"D2 baseline {platform}", async () =>
		{
			using CancellationTokenSource cancellation = new(s_validationDeadline);
			using JsonDocument project = JsonDocument.Parse(await GetBytesAsync(client, $"{oplog.HostUrl}/prj/{oplog.ProjectId}", "application/json", cancellation.Token));
			looseFileRoot = new DirectoryReference(project.RootElement.GetProperty("root").GetString());
			cookRoot = marker.Directory.MakeRelativeTo(looseFileRoot).Replace('\\', '/') + "/";
			SortedDictionary<string, string> digests = await DigestOplogAsync(client, oplog, looseFileRoot, contents, cancellation.Token);
			if (!digests.ContainsKey("EndCook"))
			{
				throw new AutomationException("{0} has no EndCook op, so the cook did not complete", oplog.Url);
			}
			await File.WriteAllLinesAsync(baselineFile.FullName, digests.Select(pair => $"{pair.Value} {pair.Key}"), cancellation.Token);
			opCount = digests.Count;
		});

		// Staging also takes files from the cook directory itself. Those the oplog does not cover cannot reach another
		// machine through a snapshot, so they are listed here and left out of what staging there is held to.
		await RunPhaseAsync(session, $"Uncovered cook files {platform}", async () =>
		{
			HashSet<string> covered = new(contents.Files.Select(file => file.ServerPath), StringComparer.OrdinalIgnoreCase);
			List<string> uncovered = DirectoryReference.EnumerateFiles(marker.Directory, "*", SearchOption.AllDirectories)
				.Where(file => file != marker)
				.Select(file => file.MakeRelativeTo(marker.Directory).Replace('\\', '/'))
				.Where(path => !covered.Contains(cookRoot + path))
				.Order(StringComparer.Ordinal).ToList();
			await File.WriteAllLinesAsync(uncoveredFile.FullName, uncovered);
			session.Report.Add($"{platform}: {uncovered.Count} files of the cook directory are not in the oplog" + (uncovered.Count > 0 ? ", first: " + String.Join(", ", uncovered.Take(5)) : ""));
		});

		string snapshotId = CbObjectId.NewObjectId().ToString();
		await RunPhaseAsync(session, $"Snapshot export {platform}", () => RunToolAsync(session, session.Zen, $"export-{platform}", s_transferDeadline,
			[
				"oplog-export", oplog.ProjectId, oplog.OplogId, "--hosturl", oplog.HostUrl, "--embedloosefiles", "--plainprogress",
				.. SnapshotStorageArguments(session.Storage, platform, snapshotId), .. SnapshotMetadataArguments(session, platform)
			]));

		// The export read the oplog and its loose files over a period. Had either changed meanwhile, the snapshot would
		// differ from the baseline for a reason that is not the export's.
		await RunPhaseAsync(session, $"D2 source unchanged {platform}", async () =>
		{
			using CancellationTokenSource cancellation = new(s_validationDeadline);
			SortedDictionary<string, string> digests = await DigestOplogAsync(client, oplog, looseFileRoot, null, cancellation.Token);
			if (!digests.Select(pair => $"{pair.Value} {pair.Key}").SequenceEqual(await File.ReadAllLinesAsync(baselineFile.FullName, cancellation.Token)))
			{
				throw new AutomationException("{0} or its loose files changed while it was exported", oplog.Url);
			}
		});

		session.Report.Add($"{platform}: project `{oplog.ProjectId}`, oplog `{oplog.OplogId}`, {opCount} ops, snapshot `{snapshotId}`");
		return new CookStore(platform, oplog.ProjectId, oplog.OplogId, cookRoot, opCount, snapshotId, baselineMember, await HashFileAsync(baselineFile), uncoveredMember, await HashFileAsync(uncoveredFile));
	}

	/// <summary>
	/// Runs a body against a Zen server that staging will use, on the job's own data directory, and stops the server afterwards.
	/// </summary>
	/// <remarks>
	/// Staging's UnrealPak children ignore a marker's port: they use the engine's default local instance, and stop and relaunch any
	/// server on its data directory that the engine did not launch itself. So the server is started the way staging starts one, by
	/// UnrealPak, with the engine's data-path overrides naming the job's own data directory instead of the agent's. This process is
	/// its sponsor, so the server ends with the step and the next step starts it again on the same data.
	/// </remarks>
	/// <param name="session">The step's session.</param>
	/// <param name="body">Work to run while the server is up.</param>
	/// <returns>Completes when the body has run and the server is stopped.</returns>
	static Task RunWithStagingServerAsync(Session session, Func<Task> body)
	{
		const string Name = "imported";
		return RunWithEngineServerAsync(session, Name, session.ImportedDataDir, async () =>
		{
			FileReference launchMarker = FileReference.Combine(session.Root, "launch.projectstore");
			await File.WriteAllBytesAsync(launchMarker.FullName, JsonSerializer.SerializeToUtf8Bytes(new { zenserver = new { islocalhost = true, hostname = "[::1]", hostport = DefaultZenPort } }));
			await StartEngineServerAsync(session, Name, launchMarker, DefaultZenPort);
		}, body);
	}

	/// <summary>
	/// Runs a body against the engine's default local Zen server, launched on a data directory of the job's own and sponsored by
	/// this process, and stops the server afterwards.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="name">Label of the server in report lines, evidence file names and failure messages.</param>
	/// <param name="dataDir">Data directory of the server; created when missing.</param>
	/// <param name="start">Launches the server through the engine and returns once it is ready.</param>
	/// <param name="body">Work to run while the server is up.</param>
	/// <returns>Completes when the body has run and the server is stopped.</returns>
	static async Task RunWithEngineServerAsync(Session session, string name, DirectoryReference dataDir, Func<Task> start, Func<Task> body)
	{
		DirectoryReference.CreateDirectory(dataDir);
		foreach ((string variable, string value) in new[] { ("UE-ZenSubprocessDataPath", dataDir.FullName), ("UE-ZenDataPath", dataDir.FullName), ("UE-ZenDisableServiceMode", "true"), ("UE-ZenLimitProcessLifetime", "true") })
		{
			// Off Windows the engine reads a variable under its name with '_' for each '-':
			// FUnixPlatformMisc::GetEnvironmentVariable, FApplePlatformMisc::GetEnvironmentVariable.
			Environment.SetEnvironmentVariable(OperatingSystem.IsWindows() ? variable : variable.Replace('-', '_'), value);
		}
		// Whatever server the agent has on the default port gives way to the one started below.
		await StopServerAsync(session, "agent", DefaultZenPort);

		// The server holds the data directory, so it must be stopped before the scratch is deleted whether or not the step
		// passed. A failed stop fails a step that passed and is only logged for one that already failed.
		bool passed = false;
		try
		{
			await RunPhaseAsync(session, $"Zen server start ({name})", start);
			await using ServerTrace trace = await ServerTrace.StartAsync(session, name, DefaultZenPort, dataDir);
			await body();
			passed = true;
		}
		finally
		{
			try
			{
				await StopServerAsync(session, name, DefaultZenPort);
			}
			catch (Exception ex) when (!passed)
			{
				Log.Logger.LogWarning(ex, "Unable to stop the {Name} Zen server", name);
			}
			finally
			{
				KeepServerLog(session, name, dataDir);
			}
		}
	}

	/// <summary>
	/// Copies the log a Zen server wrote into the evidence directory; the scratch that holds its data directory does not outlive
	/// the job. A log that cannot be copied is logged; it does not fail the step.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="name">Label of the server in the evidence file name.</param>
	/// <param name="dataDir">Data directory of the server.</param>
	static void KeepServerLog(Session session, string name, DirectoryReference dataDir)
	{
		FileReference source = FileReference.Combine(dataDir, "logs", "zenserver.log");
		try
		{
			if (FileReference.Exists(source))
			{
				// A server that could not be stopped still has the file open for writing.
				using FileStream input = new(source.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
				using FileStream output = new(FileReference.Combine(session.EvidenceDir, $"{name}-zenserver.log").FullName, FileMode.Create, FileAccess.Write, FileShare.Read);
				input.CopyTo(output);
			}
		}
		catch (Exception ex)
		{
			Log.Logger.LogWarning(ex, "Unable to keep the log of the {Name} Zen server from {Source}", name, source);
		}
	}

	/// <summary>
	/// Starts the engine's local Zen server the way staging does, sponsored by this process.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="name">Label of the server in evidence file names and failure messages.</param>
	/// <param name="marker">Project store marker that names the server to start.</param>
	/// <param name="port">Port the server is awaited on.</param>
	/// <returns>Completes when the server is ready.</returns>
	static async Task StartEngineServerAsync(Session session, string name, FileReference marker, int port)
	{
		await RunToolAsync(session, session.UnrealPak, $"{name}-launch", s_metadataDeadline,
			[session.ProjectFile.FullName, "IoStore", "-StartZenServerForStage", $"-SponsorProcessID={Environment.ProcessId}", $"-ProjectStore={marker.FullName}"]);
		await WaitForServerAsync(name, port);
	}

	/// <summary>
	/// Imports every cook store of the handoff into the Zen server on a port, then requires D1 and D3 of each imported oplog again
	/// after a full garbage collection.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="handoff">Handoff that names the cook stores.</param>
	/// <param name="port">Port of the server to import into.</param>
	/// <returns>Completes when every cook store is imported and has passed its gates.</returns>
	static async Task ImportCookStoresAsync(Session session, Handoff handoff, int port)
	{
		string hostUrl = $"http://localhost:{port}";
		string projectId = $"zenvalidation.{session.Id}";
		// File entries are relative to the project root, so the imported project's root is the one the cook directory lies under.
		DirectoryReference importedRoot = ImportedCookedDir(session);
		string projectName = session.ProjectFile.GetFileNameWithoutExtension();
		string[] projectDirs = session.StageTarget != null
			? [Unreal.RootDirectory.FullName, Unreal.EngineDirectory.FullName, session.ProjectFile.Directory.FullName, session.ProjectFile.FullName]
			: [importedRoot.FullName, DirectoryReference.Combine(importedRoot, "Engine").FullName, DirectoryReference.Combine(importedRoot, projectName).FullName, FileReference.Combine(importedRoot, projectName, projectName + ".uproject").FullName];
		await RunToolAsync(session, session.Zen, "project-create", s_metadataDeadline, ["project-create", projectId, .. projectDirs, "--hosturl", hostUrl]);

		using HttpClient client = CreateZenClient(port);
		await RunPhaseAsync(session, "Candidate identity (imported)", () => CheckCandidateServerAsync(session, client, hostUrl, "imported"));

		List<(ZenOplog Oplog, ConcurrentDictionary<IoHash, bool> Attachments)> imported = [];
		foreach (CookStore store in handoff.CookStores)
		{
			ZenOplog oplog = new(hostUrl, projectId, store.Platform);
			imported.Add((oplog, await ImportCookStoreAsync(session, store, client, oplog, DirectoryReference.Combine(importedRoot, store.Platform), port)));
		}

		// A full collection must leave in place everything the imported oplogs reference.
		await RunPhaseAsync(session, "GC (imported)", () => CollectGarbageAsync(session, client, hostUrl));
		foreach ((ZenOplog oplog, ConcurrentDictionary<IoHash, bool> attachments) in imported)
		{
			await RunPhaseAsync(session, $"D1 after GC {oplog.OplogId}", () => ValidateOplogAsync(session, client, oplog, $"imported-validate-after-gc.{oplog.OplogId}.json"));
			await RunPhaseAsync(session, $"D3 after GC {oplog.OplogId}", async () =>
			{
				using CancellationTokenSource cancellation = new(s_validationDeadline);
				await ReadBackAttachmentsAsync(client, oplog, attachments, cancellation.Token);
			});
		}
	}

	/// <summary>
	/// Requires a Zen server to be the candidate: it reports the candidate's version and, where its process can be inspected,
	/// runs a binary identical to the candidate zenserver. The servers a job runs against must be the candidate, not a zenserver an earlier job left
	/// installed or running.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="client">HTTP client for the Zen server.</param>
	/// <param name="hostUrl">Base URL of the server.</param>
	/// <param name="name">Label of the check in evidence file names.</param>
	/// <returns>Completes when the server is known to be the candidate.</returns>
	static async Task CheckCandidateServerAsync(Session session, HttpClient client, string hostUrl, string name)
	{
		string candidate = await ReadZenVersionAsync(session, $"candidate-version-{name}", "--detailed");
		using CancellationTokenSource cancellation = new(s_metadataDeadline);
		string server = Encoding.UTF8.GetString(await GetBytesAsync(client, $"{hostUrl}/health/version?detailed=true", "text/plain", cancellation.Token)).Trim();
		if (String.IsNullOrEmpty(candidate) || server != candidate)
		{
			throw new AutomationException("The Zen server at {0} is version '{1}', not the candidate's '{2}'", hostUrl, server, candidate);
		}

		// The engine runs a copy of the in-tree server from an install directory, and two builds can report one version.
		using JsonDocument info = JsonDocument.Parse(await GetBytesAsync(client, $"{hostUrl}/health/info", "application/json", cancellation.Token));
		int processId = info.RootElement.GetProperty("Pid").GetInt32();
		string running = GetProcessImagePath(processId);
		if (running == null)
		{
			// A server that runs under another account, as a service does, does not let this process see its binary.
			session.Report.Add($"Zen server at {hostUrl} reports the candidate's version `{server}`; the binary of its process {processId} cannot be inspected, so it is not compared");
			return;
		}
		FileReference candidateServer = ZenUtils.GetZenExeLocation("zenserver");
		if (await HashFileAsync(new FileReference(running)) != await HashFileAsync(candidateServer))
		{
			throw new AutomationException("The Zen server at {0} runs {1}, which is not identical to the candidate {2}", hostUrl, running, candidateServer);
		}
		session.Report.Add($"Zen server at {hostUrl} is the candidate: version `{server}`, running `{running}`");
	}

	/// <summary>
	/// Finds the executable a process runs.
	/// </summary>
	/// <param name="processId">Id of the process.</param>
	/// <returns>Path of the executable; null when this process is not allowed to see it or the process is gone.</returns>
	static string GetProcessImagePath(int processId)
	{
		if (OperatingSystem.IsWindows())
		{
			// Needs less access than Process.MainModule, which fails for a process of another account.
			return EpicGames.Core.ProcessUtils.GetProcessImageName(processId);
		}
		try
		{
			using Process process = Process.GetProcessById(processId);
			return process.MainModule?.FileName;
		}
		catch (Exception ex) when (ex is ArgumentException or InvalidOperationException or Win32Exception or NotSupportedException)
		{
			return null;
		}
	}

	/// <summary>
	/// Asks the candidate zen for its version.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="logName">Name of the evidence log that receives the tool's output.</param>
	/// <param name="arguments">Arguments after the version command.</param>
	/// <returns>The version zen printed; null when it printed nothing.</returns>
	static async Task<string> ReadZenVersionAsync(Session session, string logName, params string[] arguments)
	{
		await RunToolAsync(session, session.Zen, logName, s_metadataDeadline, ["version", .. arguments]);
		return (await File.ReadAllLinesAsync(FileReference.Combine(session.EvidenceDir, logName + ".log").FullName)).LastOrDefault(line => line.Trim().Length > 0)?.Trim();
	}

	/// <summary>
	/// Requests a full garbage collection from a Zen server and waits for it to complete.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="client">HTTP client for the Zen server.</param>
	/// <param name="hostUrl">Base URL of the server.</param>
	/// <returns>Completes when the collection has completed.</returns>
	static async Task CollectGarbageAsync(Session session, HttpClient client, string hostUrl)
	{
		using CancellationTokenSource cancellation = new(s_validationDeadline);
		string lastTimeBefore = await GetLastFullGcAsync();
		await RunToolAsync(session, session.Zen, "imported-gc", s_metadataDeadline, ["gc", "--hosturl", hostUrl, "--smallobjects"]);
		// The request only schedules the collection, so it is over once the server is idle again with a new last-run time.
		try
		{
			for (string lastTime = await GetLastFullGcAsync(); lastTime == null || lastTime == lastTimeBefore; lastTime = await GetLastFullGcAsync())
			{
				await Task.Delay(250, cancellation.Token);
			}
		}
		catch (OperationCanceledException)
		{
			throw new AutomationException("The Zen server at {0} did not complete a collection within {1} seconds", hostUrl, s_validationDeadline.TotalSeconds);
		}

		// Null while a collection runs.
		async Task<string> GetLastFullGcAsync()
		{
			using JsonDocument status = JsonDocument.Parse(await GetBytesAsync(client, $"{hostUrl}/admin/gc", "application/json", cancellation.Token));
			JsonElement fullGc = status.RootElement.GetProperty("FullGC");
			if (fullGc.TryGetProperty("Cancelled", out JsonElement cancelled) && cancelled.GetBoolean())
			{
				throw new AutomationException("The Zen server at {0} cancelled its collection", hostUrl);
			}
			return status.RootElement.GetProperty("Status").GetString() == "Idle" ? fullGc.GetProperty("LastTime").GetString() : null;
		}
	}

	/// <summary>
	/// Tells whether anything accepts connections on a local port.
	/// </summary>
	/// <param name="port">Port to probe.</param>
	/// <returns>True when a connection is accepted; false when it is refused.</returns>
	static bool IsServerListening(int port)
	{
		using TcpClient probe = new();
		try
		{
			probe.Connect("localhost", port);
			return true;
		}
		catch (SocketException)
		{
			return false;
		}
	}

	/// <summary>
	/// Waits up to a minute for the Zen server on a local port to report ready.
	/// </summary>
	/// <param name="name">Label of the server in the failure message.</param>
	/// <param name="port">Port of the server.</param>
	/// <returns>Completes when the server is ready.</returns>
	static async Task WaitForServerAsync(string name, int port)
	{
		using HttpClient client = CreateZenClient(port);
		using CancellationTokenSource cancellation = new(TimeSpan.FromMinutes(1));
		try
		{
			while (true)
			{
				try
				{
					using HttpResponseMessage response = await SendAsync(client, HttpMethod.Get, $"http://localhost:{port}/health/ready", "text/plain", cancellation.Token);
					if (response.IsSuccessStatusCode)
					{
						return;
					}
				}
				catch (HttpRequestException)
				{
				}
				await Task.Delay(250, cancellation.Token);
			}
		}
		catch (OperationCanceledException)
		{
			throw new AutomationException("The {0} Zen server on port {1} was not ready within a minute", name, port);
		}
	}

	/// <summary>
	/// Stops the server on the port and tolerates there being none: staging children can relaunch the server under their own
	/// lifetime, so it may already be gone, and before a launch there may be nothing to stop.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="name">Label of the server in evidence file names.</param>
	/// <param name="port">Port of the server.</param>
	/// <returns>Completes when no server is left on the port.</returns>
	static async Task StopServerAsync(Session session, string name, int port)
	{
		try
		{
			await RunToolAsync(session, session.Zen, $"{name}-down", s_metadataDeadline, ["down", "--port", port.ToString()]);
		}
		catch (ToolFailedException) when (!IsServerListening(port))
		{
		}
	}

	/// <summary>
	/// A Zen server this step started itself on its own data directory. Disposal kills it if StopAsync did not run or failed.
	/// </summary>
	sealed class OwnedServer : IAsyncDisposable
	{
		/// <summary>
		/// Session of the step that owns the server.
		/// </summary>
		readonly Session _session;
		/// <summary>
		/// Label of the server in report lines and evidence file names.
		/// </summary>
		readonly string _name;
		/// <summary>
		/// Port the server listens on.
		/// </summary>
		readonly int _port;
		/// <summary>
		/// Process group whose disposal kills the server.
		/// </summary>
		readonly ManagedProcessGroup _group = new();
		/// <summary>
		/// The server process.
		/// </summary>
		readonly ManagedProcess _process;
		/// <summary>
		/// File in the evidence directory that receives the server's output.
		/// </summary>
		readonly FileStream _log;
		/// <summary>
		/// Copying of the server's output to the log; completes when the output ends.
		/// </summary>
		readonly Task _output;

		/// <summary>
		/// Launches zenserver on a data directory and port, owned by this process, with its output kept in the evidence directory.
		/// </summary>
		/// <param name="session">The step's session.</param>
		/// <param name="name">Label of the server in report lines and evidence file names.</param>
		/// <param name="dataDir">Data directory of the server.</param>
		/// <param name="port">Port the server listens on.</param>
		/// <param name="extraArguments">Further zenserver arguments.</param>
		OwnedServer(Session session, string name, DirectoryReference dataDir, int port, string[] extraArguments)
		{
			_session = session;
			_name = name;
			_port = port;
			string[] traceArguments = session.ZenTraceChannels == null ? [] : [$"--trace={session.ZenTraceChannels}", $"--tracefile={FileReference.Combine(session.EvidenceDir, $"{name}-zenserver.utrace")}"];
			string arguments = CommandLineArguments.Join(["--data-dir", dataDir.FullName, "--port", port.ToString(), "--owner-pid", Environment.ProcessId.ToString(), .. extraArguments, .. traceArguments]);
			FileReference executable = ZenUtils.GetZenExeLocation("zenserver");
			Log.Logger.LogInformation("Running {Server} {Arguments}", executable, arguments);
			_log = new FileStream(FileReference.Combine(session.EvidenceDir, $"{name}-zenserver.log").FullName, FileMode.CreateNew, FileAccess.Write, FileShare.Read);
			_process = new ManagedProcess(_group, executable.FullName, arguments, null, null, [], ProcessPriorityClass.Normal);
			_output = _process.CopyToAsync(_log, CancellationToken.None);
		}

		/// <summary>
		/// Starts a server on a data directory and port and waits for it to be ready.
		/// </summary>
		/// <param name="session">The step's session.</param>
		/// <param name="name">Label of the server in report lines and evidence file names.</param>
		/// <param name="dataDir">Data directory of the server; created when missing.</param>
		/// <param name="port">Port the server listens on.</param>
		/// <param name="extraArguments">Further zenserver arguments.</param>
		/// <returns>The ready server.</returns>
		public static async Task<OwnedServer> StartAsync(Session session, string name, DirectoryReference dataDir, int port, params string[] extraArguments)
		{
			DirectoryReference.CreateDirectory(dataDir);
			OwnedServer server = new(session, name, dataDir, port, extraArguments);
			try
			{
				await RunPhaseAsync(session, $"Zen server start ({name})", () => WaitForServerAsync(name, port));
				return server;
			}
			catch
			{
				await server.DisposeAsync();
				throw;
			}
		}

		/// <summary>
		/// Stops the server in an orderly way.
		/// </summary>
		/// <returns>Completes when the server is stopped.</returns>
		public Task StopAsync()
		{
			return StopServerAsync(_session, _name, _port);
		}

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			_group.Dispose();
			_process.Dispose();
			await _output.ContinueWith(_ => { }, TaskScheduler.Default);
			await _log.DisposeAsync();
		}
	}

	/// <summary>
	/// A capture on a running Zen server, collected into the evidence directory on disposal. A capture that cannot be started or
	/// collected is logged and reported; it does not fail the step.
	/// </summary>
	sealed class ServerTrace : IAsyncDisposable
	{
		/// <summary>
		/// Session of the step that owns the capture.
		/// </summary>
		readonly Session _session;
		/// <summary>
		/// Label of the server in the evidence file name and in messages.
		/// </summary>
		readonly string _name;
		/// <summary>
		/// File in the evidence directory the capture is collected into.
		/// </summary>
		readonly FileReference _output;

		ServerTrace(Session session, string name, FileReference output)
		{
			_session = session;
			_name = name;
			_output = output;
		}

		/// <summary>
		/// Starts a capture on the Zen server on a port.
		/// </summary>
		/// <param name="session">The step's session.</param>
		/// <param name="name">Label of the server in the evidence file name and in messages.</param>
		/// <param name="port">Port of the server.</param>
		/// <param name="dataDir">Data directory of the server; null to ask the server on the port for it.</param>
		/// <returns>The capture; null when the step does not trace, no server listens on the port or the capture did not start.</returns>
		public static async Task<ServerTrace> StartAsync(Session session, string name, int port, DirectoryReference dataDir = null)
		{
			if (session.ZenTraceChannels == null)
			{
				return null;
			}
			if (!IsServerListening(port))
			{
				session.Report.Add($"Trace: no Zen server on port {port} to trace ({name})");
				return null;
			}
			FileReference output = FileReference.Combine(session.EvidenceDir, $"{name}-zenserver.utrace");
			try
			{
				// The data directory names the server to capture; without it the capture takes the only server the machine
				// lists, which need not be the one on this port.
				dataDir ??= await ReadDataDirAsync(port);
				await ZenServerTraceCapture.StartAsync(session.Zen, output, session.ZenTraceChannels, dataDir);
				return new ServerTrace(session, name, output);
			}
			catch (Exception ex)
			{
				Log.Logger.LogWarning(ex, "Unable to trace the {Name} Zen server", name);
				session.Report.Add($"**Trace:** the {name} Zen server is not traced: {ex.Message}");
				try
				{
					// A start that fails after the server took the request leaves a capture this process owns.
					await ZenServerTraceCapture.StopAsync(output);
				}
				catch (Exception stopEx)
				{
					Log.Logger.LogDebug(stopEx, "No capture of the {Name} Zen server to stop", name);
				}
				return null;
			}
		}

		/// <summary>
		/// Asks the Zen server on a port for its data directory.
		/// </summary>
		/// <param name="port">Port of the server.</param>
		/// <returns>The data directory, as the server's status listing names it.</returns>
		static async Task<DirectoryReference> ReadDataDirAsync(int port)
		{
			using HttpClient client = CreateZenClient(port);
			using CancellationTokenSource cancellation = new(s_metadataDeadline);
			using JsonDocument info = JsonDocument.Parse(await GetBytesAsync(client, $"http://localhost:{port}/health/info", "application/json", cancellation.Token));
			string dataRoot = info.RootElement.GetProperty("DataRoot").GetString();
			// On Windows the server reports the extended-length form of the path here and the plain form in its status listing.
			return new DirectoryReference(dataRoot.StartsWith(@"\\?\", StringComparison.Ordinal) ? dataRoot[4..] : dataRoot);
		}

		/// <inheritdoc/>
		public async ValueTask DisposeAsync()
		{
			try
			{
				await ZenServerTraceCapture.StopAsync(_output);
			}
			catch (Exception ex)
			{
				Log.Logger.LogWarning(ex, "Unable to collect the trace of the {Name} Zen server", _name);
				_session.Report.Add($"**Trace:** the trace of the {_name} Zen server is not collected: {ex.Message}");
			}
		}
	}

	/// <summary>
	/// Imports the snapshot of one cook store and requires D1, D2 and D3 of the imported oplog. When the job stages, the store's
	/// loose files are rebuilt in its cook directory as well.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="store">Cook store to import.</param>
	/// <param name="client">HTTP client for the Zen server.</param>
	/// <param name="oplog">Oplog to import into.</param>
	/// <param name="importedCookDir">Cook directory of the imported store.</param>
	/// <param name="port">Port of the server, recorded in the store's marker.</param>
	/// <returns>The attachments the imported oplog references; true marks an object attachment.</returns>
	static async Task<ConcurrentDictionary<IoHash, bool>> ImportCookStoreAsync(Session session, CookStore store, HttpClient client, ZenOplog oplog, DirectoryReference importedCookDir, int port)
	{
		FileReference baselineFile = await VerifyMemberAsync(session, store.BaselineMember, store.BaselineSha256);

		// The marker is both Zen's lifetime marker for the oplog and what staging reads to find it.
		DirectoryReference.CreateDirectory(importedCookDir);
		var marker = new { zenserver = new { islocalhost = true, hostname = "[::1]", hostport = port, projectid = oplog.ProjectId, oplogid = oplog.OplogId } };
		FileReference markerFile = FileReference.Combine(importedCookDir, ProjectStoreMarkerName);
		await File.WriteAllBytesAsync(markerFile.FullName, JsonSerializer.SerializeToUtf8Bytes(marker));

		await RunPhaseAsync(session, $"Snapshot import {store.Platform}", async () =>
		{
			await RunToolAsync(session, session.Zen, $"oplog-create-{store.Platform}", s_metadataDeadline, ["oplog-create", oplog.ProjectId, oplog.OplogId, "--hosturl", oplog.HostUrl]);
			// Builds storage has answered 404 for a blob minutes after the export wrote it, and served it later. Waiting
			// for that keeps the gates behind it reachable; every wait is reported, because it is a storage fault, not a pass.
			for (int attempt = 1; ; attempt++)
			{
				try
				{
					await RunToolAsync(session, session.Zen, $"import-{store.Platform}-{attempt}", s_transferDeadline,
						[
							"oplog-import", oplog.ProjectId, oplog.OplogId, markerFile.FullName, "--clean", "--hosturl", oplog.HostUrl, "--plainprogress",
							.. SnapshotStorageArguments(session.Storage, store.Platform, store.SnapshotId)
						]);
					break;
				}
				// zen exits with the HTTP status of a failed storage request.
				catch (ToolFailedException ex) when (ex.ExitCode == (int)HttpStatusCode.NotFound)
				{
					session.Report.Add($"**Storage fault:** {store.Platform} snapshot import attempt {attempt} got 404 for content the export had written");
					if (attempt == MaxImportAttempts)
					{
						throw;
					}
					Log.Logger.LogWarning("Snapshot import {Platform} attempt {Attempt} got 404 from Builds storage; retrying in {Seconds}s", store.Platform, attempt, s_importRetryDelay.TotalSeconds);
					await Task.Delay(s_importRetryDelay);
				}
			}
		});

		await RunPhaseAsync(session, $"D1 imported {store.Platform}", () => ValidateOplogAsync(session, client, oplog, $"imported-validate.{store.Platform}.json"));

		OplogContents contents = new();
		await RunPhaseAsync(session, $"D2 snapshot equality {store.Platform}", async () =>
		{
			using CancellationTokenSource cancellation = new(s_validationDeadline);
			SortedDictionary<string, string> imported = await DigestOplogAsync(client, oplog, null, contents, cancellation.Token);
			Dictionary<string, string> unmatched = new(imported, StringComparer.Ordinal);
			List<string> differences = [];
			foreach (string line in await File.ReadAllLinesAsync(baselineFile.FullName, cancellation.Token))
			{
				string digest = line[..line.IndexOf(' ')];
				string key = line[(digest.Length + 1)..];
				if (!unmatched.Remove(key, out string importedDigest))
				{
					differences.Add($"missing: {key}");
				}
				else if (importedDigest != digest)
				{
					differences.Add($"changed: {key}");
				}
			}
			differences.AddRange(unmatched.Keys.Select(key => $"extra: {key}"));
			if (differences.Count > 0)
			{
				await File.WriteAllLinesAsync(FileReference.Combine(session.EvidenceDir, $"snapshot-differences.{store.Platform}.txt").FullName, differences, cancellation.Token);
				throw new AutomationException("Imported {0} oplog differs from the source in {1} of {2} ops, first:\n{3}", store.Platform, differences.Count, store.OpCount, String.Join("\n", differences.Take(20)));
			}
		});

		await RunPhaseAsync(session, $"D3 imported bytes {store.Platform}", async () =>
		{
			using CancellationTokenSource cancellation = new(s_validationDeadline);
			(int count, long bytes) = await ReadBackAttachmentsAsync(client, oplog, contents.Attachments, cancellation.Token);
			session.Report.Add($"{store.Platform}: {store.OpCount} ops equal, {count} attachments ({bytes / (1024 * 1024)} MiB) read back");
		});

		if (session.StageTarget != null)
		{
			await RunPhaseAsync(session, $"Loose file reconstruction {store.Platform}", () => MaterializeLooseFilesAsync(session, store, client, oplog, contents, importedCookDir));
		}
		return contents.Attachments;
	}

	/// <summary>
	/// Rebuilds the loose files of an imported cook store in its cook directory and lists them for the staging step.
	/// </summary>
	/// <remarks>
	/// Staging selects some files, localization among them, only when they exist in the cook directory. The source had them there
	/// from the cook; here they are rebuilt from the imported attachments, never copied from the source machine.
	/// </remarks>
	/// <param name="session">The step's session.</param>
	/// <param name="store">Cook store the files belong to.</param>
	/// <param name="client">HTTP client for the Zen server.</param>
	/// <param name="oplog">Imported oplog to read the files from.</param>
	/// <param name="contents">What the imported oplog references.</param>
	/// <param name="importedCookDir">Cook directory of the imported store.</param>
	/// <returns>Completes when the files are written and listed.</returns>
	static async Task MaterializeLooseFilesAsync(Session session, CookStore store, HttpClient client, ZenOplog oplog, OplogContents contents, DirectoryReference importedCookDir)
	{
		using CancellationTokenSource cancellation = new(s_validationDeadline);
		// Several ops can list the same file; it is one file as long as they agree on its content.
		Dictionary<FileReference, IoHash> written = [];
		foreach ((string serverPath, IoHash hash) in contents.Files)
		{
			if (!serverPath.StartsWith(store.CookRoot, StringComparison.OrdinalIgnoreCase))
			{
				continue;
			}
			FileReference target = FileReference.Combine(importedCookDir, serverPath[store.CookRoot.Length..]);
			if (!target.IsUnderDirectory(importedCookDir))
			{
				throw new AutomationException("Imported file entry escapes the cook directory: {0}", serverPath);
			}
			if (written.TryGetValue(target, out IoHash writtenHash))
			{
				if (writtenHash != hash)
				{
					throw new AutomationException("Imported ops disagree on the content of {0}", serverPath);
				}
				continue;
			}
			written.Add(target, hash);
			DirectoryReference.CreateDirectory(target.Directory);
			using HttpResponseMessage response = await SendAsync(client, HttpMethod.Get, $"{oplog.Url}/{hash}", "application/octet-stream", cancellation.Token);
			response.EnsureSuccessStatusCode();
			using (FileStream output = new(target.FullName, FileMode.CreateNew, FileAccess.Write, FileShare.None))
			{
				await response.Content.CopyToAsync(output, cancellation.Token);
			}
		}
		if (written.Count == 0)
		{
			throw new AutomationException("No file entry of the imported {0} oplog lies under its cook root '{1}'", store.Platform, store.CookRoot);
		}
		// The list is what the staging comparison takes for cook-store content, so it also names the files staging fetches
		// from Zen itself.
		IEnumerable<string> cookStoreFiles = written.Keys.Select(file => file.MakeRelativeTo(importedCookDir).Replace('\\', '/'))
			.Concat(contents.AdditionalFilesToStage.Where(path => path.StartsWith(store.CookRoot, StringComparison.OrdinalIgnoreCase)).Select(path => path[store.CookRoot.Length..]));
		await File.WriteAllLinesAsync(LooseFileList(session, store.Platform).FullName, cookStoreFiles.Distinct(StringComparer.OrdinalIgnoreCase), cancellation.Token);
		session.Report.Add($"{store.Platform}: {written.Count} loose files rebuilt from the snapshot");
	}

	/// <summary>
	/// Finds a local port nothing listens on.
	/// </summary>
	/// <returns>The port.</returns>
	static int FindUnusedPort()
	{
		using TcpListener probe = new(IPAddress.Loopback, 0);
		probe.Start();
		return ((IPEndPoint)probe.LocalEndpoint).Port;
	}

	/// <summary>
	/// Creates an HTTP client for the Zen server on a local port. It has no timeout of its own; callers bound each request with a
	/// cancellation token.
	/// </summary>
	/// <param name="port">Port of the server.</param>
	/// <returns>The client.</returns>
	static HttpClient CreateZenClient(int port)
	{
		HttpClient client = ZenUtils.CreateHttpClient($"localhost:{port}");
		client.Timeout = Timeout.InfiniteTimeSpan;
		return client;
	}

	/// <summary>
	/// Sends a request without a body and returns as soon as the response headers are read.
	/// </summary>
	/// <param name="client">HTTP client to send with.</param>
	/// <param name="method">HTTP method.</param>
	/// <param name="url">URL to request.</param>
	/// <param name="accept">Media type to accept.</param>
	/// <param name="cancellationToken">Cancels the request.</param>
	/// <returns>The response, whatever its status.</returns>
	static async Task<HttpResponseMessage> SendAsync(HttpClient client, HttpMethod method, string url, string accept, CancellationToken cancellationToken)
	{
		using HttpRequestMessage request = new(method, url);
		request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue(accept));
		return await client.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancellationToken);
	}

	/// <summary>
	/// Gets a URL and requires a success status.
	/// </summary>
	/// <param name="client">HTTP client to send with.</param>
	/// <param name="url">URL to get.</param>
	/// <param name="accept">Media type to accept.</param>
	/// <param name="cancellationToken">Cancels the request.</param>
	/// <returns>The response body.</returns>
	static async Task<byte[]> GetBytesAsync(HttpClient client, string url, string accept, CancellationToken cancellationToken)
	{
		using HttpResponseMessage response = await SendAsync(client, HttpMethod.Get, url, accept, cancellationToken);
		response.EnsureSuccessStatusCode();
		return await response.Content.ReadAsByteArrayAsync(cancellationToken);
	}

	/// <summary>
	/// D1. Requires the server's own validation of an oplog to report no missing or unreadable data. HTTP success alone is not the
	/// result: the server reports missing data in the body.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="client">HTTP client for the Zen server.</param>
	/// <param name="oplog">Oplog to validate.</param>
	/// <param name="evidenceName">File name the server's answer is kept under in the evidence directory.</param>
	/// <returns>Completes when the oplog has passed.</returns>
	static async Task ValidateOplogAsync(Session session, HttpClient client, ZenOplog oplog, string evidenceName)
	{
		using CancellationTokenSource cancellation = new(s_validationDeadline);
		using HttpResponseMessage response = await SendAsync(client, HttpMethod.Post, $"{oplog.Url}/validate", "application/json", cancellation.Token);
		string body = await response.Content.ReadAsStringAsync(cancellation.Token);
		FileReference resultFile = FileReference.Combine(session.EvidenceDir, evidenceName);
		await File.WriteAllTextAsync(resultFile.FullName, body, cancellation.Token);
		response.EnsureSuccessStatusCode();

		using JsonDocument document = JsonDocument.Parse(body);
		JsonElement root = document.RootElement;
		string[] problemLists = ["UnreadableOps", "MissingFiles", "MissingChunks", "MissingMetas", "MissingAttachments"];
		if (root.GetProperty("HasMissingData").GetBoolean() || root.GetProperty("OpCount").GetInt64() <= 0 || problemLists.Any(name => root.TryGetProperty(name, out JsonElement list) && list.GetArrayLength() > 0))
		{
			throw new AutomationException("Zen reports missing or unreadable data in {0}; see {1}", oplog.Url, resultFile);
		}
	}

	/// <summary>
	/// D2. One digest per op key over the complete op.
	/// </summary>
	/// <param name="client">HTTP client for the Zen server.</param>
	/// <param name="oplog">Oplog to digest.</param>
	/// <param name="looseFileRoot">The source project's root when the oplog has not been exported; null for an imported oplog.</param>
	/// <param name="contents">When given, collects what the ops reference.</param>
	/// <param name="cancellationToken">Cancels the requests.</param>
	/// <returns>The digests as lowercase hex, by op key.</returns>
	static async Task<SortedDictionary<string, string>> DigestOplogAsync(HttpClient client, ZenOplog oplog, DirectoryReference looseFileRoot, OplogContents contents, CancellationToken cancellationToken)
	{
		const int PageSize = 20000;
		SortedDictionary<string, string> digests = new(StringComparer.Ordinal);
		for (int start = 0; ; start += PageSize)
		{
			CbObject page = new(await GetBytesAsync(client, $"{oplog.Url}/entries?start={start}&count={PageSize}", "application/x-ue-cb", cancellationToken));
			int count = 0;
			foreach (CbField entry in page["entries"].AsArray())
			{
				count++;
				CbObject op = entry.AsObject();
				string key = op["key"].AsString();
				using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
				AppendObject(hash, op, looseFileRoot, contents, true);
				if (String.IsNullOrEmpty(key) || !digests.TryAdd(key, Convert.ToHexStringLower(hash.GetHashAndReset())))
				{
					throw new AutomationException("{0} has an op with an empty or repeated key '{1}'", oplog.Url, key);
				}
			}
			if (count < PageSize)
			{
				return digests;
			}
		}
	}

	/// <summary>
	/// Appends an object to a digest in canonical form. Field order within an object is not significant and array order is. A
	/// repeated field name is rejected, not resolved.
	/// </summary>
	/// <param name="hash">Digest to append to.</param>
	/// <param name="value">Object to append.</param>
	/// <param name="looseFileRoot">The source project's root when the oplog has not been exported; null for an imported oplog.</param>
	/// <param name="contents">When given, collects what the object references.</param>
	/// <param name="isOp">Whether the object is an op, whose files array holds file entries.</param>
	static void AppendObject(IncrementalHash hash, CbObject value, DirectoryReference looseFileRoot, OplogContents contents, bool isOp)
	{
		hash.AppendData("{"u8);
		string previous = null;
		foreach ((string name, CbField field) in value.Select(field => (field.Name.ToString(), field)).OrderBy(pair => pair.Item1, StringComparer.Ordinal))
		{
			if (name == previous)
			{
				throw new AutomationException("Op object repeats field '{0}'", name);
			}
			previous = name;
			hash.AppendData(Encoding.UTF8.GetBytes(name));
			hash.AppendData(":"u8);

			if (field.IsObject())
			{
				AppendObject(hash, field.AsObject(), looseFileRoot, contents, false);
			}
			else if (field.IsArray())
			{
				hash.AppendData("["u8);
				foreach (CbField element in field.AsArray())
				{
					if (isOp && name == "files" && element.IsObject())
					{
						AppendFile(hash, element.AsObject(), looseFileRoot, contents);
					}
					else if (element.IsObject())
					{
						AppendObject(hash, element.AsObject(), looseFileRoot, contents, false);
						if (isOp && contents != null && (name == "ufs" || name == "nonufs") && element.AsObject()["serverpath"].IsString())
						{
							contents.AdditionalFilesToStage.Add(element.AsObject()["serverpath"].AsString());
						}
					}
					else
					{
						AppendScalar(hash, element, contents);
						// An array within an array is hashed as it is; what it references still has to be collected.
						if (contents != null && element.IsArray())
						{
							CollectAttachments(element.AsArray(), contents.Attachments);
						}
					}
				}
				hash.AppendData("]"u8);
			}
			else
			{
				AppendScalar(hash, field, contents);
			}
		}
		hash.AppendData("}"u8);
	}

	/// <summary>
	/// Appends a file entry of an op to a digest, in the form the entry has once the oplog is exported.
	/// </summary>
	/// <remarks>
	/// Export with embedded loose files replaces a file entry's zero 'data' hash by a binary attachment of the file's bytes. That
	/// is the only rewrite it makes, so the source side applies the same substitution and nothing else. The substituted entry is
	/// written in AppendObject's canonical form; keep the two in step.
	/// </remarks>
	/// <param name="hash">Digest to append to.</param>
	/// <param name="file">File entry to append.</param>
	/// <param name="looseFileRoot">The source project's root when the oplog has not been exported; null for an imported oplog.</param>
	/// <param name="contents">When given, collects the file and what the entry references.</param>
	static void AppendFile(IncrementalHash hash, CbObject file, DirectoryReference looseFileRoot, OplogContents contents)
	{
		CbField data = file["data"];
		if (looseFileRoot == null || !data.IsHash() || data.AsHash() != IoHash.Zero)
		{
			if (contents != null && data.IsAttachment())
			{
				contents.Files.Add((file["serverpath"].AsString(), data.AsAttachment()));
			}
			AppendObject(hash, file, looseFileRoot, contents, false);
			return;
		}
		FileReference looseFile = FileReference.Combine(looseFileRoot, file["serverpath"].AsString());
		using FileStream stream = FileReference.Open(looseFile, FileMode.Open, FileAccess.Read, FileShare.Read);
		IoHash looseHash = IoHash.Compute(stream);
		contents?.Files.Add((file["serverpath"].AsString(), looseHash));

		hash.AppendData("{"u8);
		foreach ((string name, CbField field) in file.Select(field => (field.Name.ToString(), field)).OrderBy(pair => pair.Item1, StringComparer.Ordinal))
		{
			hash.AppendData(Encoding.UTF8.GetBytes(name));
			hash.AppendData(":"u8);
			if (name == "data")
			{
				hash.AppendData("B"u8);
				hash.AppendData(looseHash.ToByteArray());
			}
			else
			{
				AppendScalar(hash, field, contents);
			}
		}
		hash.AppendData("}"u8);
	}

	/// <summary>
	/// Appends a field that is neither an object nor an array to a digest, with its type.
	/// </summary>
	/// <param name="hash">Digest to append to.</param>
	/// <param name="field">Field to append.</param>
	/// <param name="contents">When given, collects the attachment the field references.</param>
	static void AppendScalar(IncrementalHash hash, CbField field, OplogContents contents)
	{
		if (field.IsAttachment())
		{
			IoHash attachment = field.AsAttachment();
			hash.AppendData(field.IsObjectAttachment() ? "O"u8 : "B"u8);
			hash.AppendData(attachment.ToByteArray());
			if (contents != null)
			{
				AddAttachment(contents.Attachments, field);
			}
		}
		else if (field.IsHash())
		{
			hash.AppendData("H"u8);
			hash.AppendData(field.AsHash().ToByteArray());
		}
		else
		{
			// A field inside a uniform array or object carries no type of its own, and some types have no payload either.
			hash.AppendData([(byte)(field.TypeWithFlags & ~CbFieldType.HasFieldType)]);
			hash.AppendData(field.Memory.Span);
		}
	}

	/// <summary>
	/// D3. Every referenced attachment is read from the server and hashed; an object attachment is then parsed for the attachments
	/// it references in turn.
	/// </summary>
	/// <param name="client">HTTP client for the Zen server.</param>
	/// <param name="oplog">Oplog the attachments belong to.</param>
	/// <param name="attachments">Attachments the ops reference; true marks an object attachment.</param>
	/// <param name="cancellationToken">Cancels the requests.</param>
	/// <returns>The number of attachments read and their size in bytes.</returns>
	static async Task<(int Count, long Bytes)> ReadBackAttachmentsAsync(HttpClient client, ZenOplog oplog, ConcurrentDictionary<IoHash, bool> attachments, CancellationToken cancellationToken)
	{
		HashSet<IoHash> seen = [.. attachments.Keys];
		HashSet<IoHash> parsed = [.. attachments.Where(pair => pair.Value).Select(pair => pair.Key)];
		List<KeyValuePair<IoHash, bool>> pending = [.. attachments];
		int count = 0;
		long bytes = 0;
		while (pending.Count > 0)
		{
			ConcurrentDictionary<IoHash, bool> referenced = new();
			await Parallel.ForEachAsync(pending, new ParallelOptions { MaxDegreeOfParallelism = 8, CancellationToken = cancellationToken }, async (attachment, itemToken) =>
			{
				using HttpResponseMessage response = await SendAsync(client, HttpMethod.Get, $"{oplog.Url}/{attachment.Key}", "application/octet-stream", itemToken);
				if (response.StatusCode != HttpStatusCode.OK && response.StatusCode != HttpStatusCode.NoContent)
				{
					throw new AutomationException("Attachment {0} of {1} returned HTTP {2}", attachment.Key, oplog.Url, (int)response.StatusCode);
				}
				using Stream stream = await response.Content.ReadAsStreamAsync(itemToken);
				using IoHashStream hashing = new(stream);
				if (attachment.Value)
				{
					using MemoryStream raw = new();
					await hashing.CopyToAsync(raw, itemToken);
					if (hashing.Hash == attachment.Key)
					{
						CollectAttachments(new CbObject(raw.ToArray()), referenced);
					}
				}
				else
				{
					await hashing.CopyToAsync(Stream.Null, itemToken);
				}
				if (hashing.Hash != attachment.Key)
				{
					throw new AutomationException("Attachment {0} of {1} reads back as {2}", attachment.Key, oplog.Url, hashing.Hash);
				}
				Interlocked.Increment(ref count);
				Interlocked.Add(ref bytes, hashing.BytesRead);
			});
			// Content already read as binary is read again when an object attachment turns out to reference it as an object.
			pending = referenced.Where(pair => seen.Add(pair.Key) | (pair.Value && parsed.Add(pair.Key))).ToList();
		}
		return (count, bytes);
	}

	/// <summary>
	/// Collects the attachments that fields reference, at any depth.
	/// </summary>
	/// <param name="fields">Fields to search.</param>
	/// <param name="attachments">Receives the attachments; true marks an object attachment.</param>
	static void CollectAttachments(IEnumerable<CbField> fields, ConcurrentDictionary<IoHash, bool> attachments)
	{
		foreach (CbField field in fields)
		{
			if (field.IsObject())
			{
				CollectAttachments(field.AsObject(), attachments);
			}
			else if (field.IsArray())
			{
				CollectAttachments(field.AsArray(), attachments);
			}
			else if (field.IsAttachment())
			{
				AddAttachment(attachments, field);
			}
		}
	}

	/// <summary>
	/// Records the attachment a field references. The same content can be referenced as an object and as binary; it counts
	/// as an object, so that what it references in turn is read back as well.
	/// </summary>
	/// <param name="attachments">Receives the attachment; true marks an object attachment.</param>
	/// <param name="field">Attachment field.</param>
	static void AddAttachment(ConcurrentDictionary<IoHash, bool> attachments, CbField field)
	{
		bool isObject = field.IsObjectAttachment();
		attachments.AddOrUpdate(field.AsAttachment(), isObject, (_, existing) => existing || isObject);
	}

	/// <summary>
	/// Builds the zen arguments that say where a snapshot is stored.
	/// </summary>
	/// <param name="storage">Storage the snapshot is in.</param>
	/// <param name="platform">Cook platform of the snapshot.</param>
	/// <param name="snapshotId">Id the snapshot is stored under.</param>
	/// <returns>The arguments.</returns>
	static IEnumerable<string> SnapshotStorageArguments(Storage storage, string platform, string snapshotId)
	{
		if (storage.StoragePath != null)
		{
			return ["--file", Path.Combine(storage.StoragePath, "snapshots", platform), "--name", snapshotId];
		}
		string[] arguments = ["--builds", storage.Host, "--namespace", storage.Namespace, "--bucket", storage.SnapshotBucket(platform), "--builds-id", snapshotId, "--access-token-env", AccessTokenEnvVar];
		return storage.AssumeHttp2 ? arguments.Append("--assume-http2") : arguments;
	}

	/// <summary>
	/// Builds the zen arguments that give an exported snapshot its build metadata.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="platform">Cook platform of the snapshot.</param>
	/// <returns>The arguments; empty for local file storage.</returns>
	static IEnumerable<string> SnapshotMetadataArguments(Session session, string platform)
	{
		if (session.Storage.StoragePath != null)
		{
			return [];
		}
		return ["--builds-metadata", String.Join(";", BuildMetadata(session, $"zen-validation-{session.Id}-{platform}", platform).Append(new("type", "oplog")).Select(pair => $"{pair.Key}={pair.Value}"))];
	}

	#endregion

	#region Staging

	/// <summary>
	/// Runs the unchanged staging command as a child UAT, the way a BuildGraph Command task does. It stages from the project's own
	/// cook directory. Unbounded: the child cannot be cancelled.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="target">Payload to stage.</param>
	/// <param name="stagingDir">Staging directory.</param>
	/// <returns>The directory of the staged payload.</returns>
	static async Task<DirectoryReference> StageAsync(Session session, StageTarget target, DirectoryReference stagingDir)
	{
		string arguments = $"{target.Arguments} -stagingdirectory=\"{stagingDir}\"";
		if (session.UnrealTraceChannels != null)
		{
			// Staging does not cook, so this traces its UnrealPak runs alone, each to a file named after this one. BuildCookRun
			// takes the first value of an option, so these go ahead of any the stage arguments carry.
			arguments = $"-tracestage -trace={session.UnrealTraceChannels} -tracefile=\"{FileReference.Combine(session.EvidenceDir, $"stage-{target.PayloadName}.utrace")}\" {arguments}";
		}
		await RunPhaseAsync(session, $"Stage {target.PayloadName}", () => Task.Run(() => UatChildCommand.Run("BuildCookRun", arguments)));

		DirectoryReference payloadRoot = DirectoryReference.Combine(stagingDir, target.PayloadName);
		if (!DirectoryReference.Exists(payloadRoot))
		{
			throw new AutomationException("Staging {0} produced no {1}", target.PayloadName, payloadRoot);
		}
		return payloadRoot;
	}

	/// <summary>
	/// D4 container integrity. Every pak must verify and every IoStore container must list and read back with matching chunk
	/// hashes. Writes what they hold, one "&lt;container&gt;:&lt;name&gt; &lt;hash&gt; &lt;size&gt;" line per pak entry and chunk.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="target">Stage target the payload was staged for.</param>
	/// <param name="payloadRoot">Directory of the staged payload.</param>
	/// <param name="cookedDir">Directory that holds the cook directory the payload was staged from, for its crypto keys.</param>
	/// <param name="memberDir">Directory the contents are written to.</param>
	/// <returns>The member name and checksum of the written contents.</returns>
	static async Task<(string Member, string Sha256)> CheckContainersAsync(Session session, StageTarget target, DirectoryReference payloadRoot, DirectoryReference cookedDir, DirectoryReference memberDir)
	{
		FileReference cryptoKeys = FileReference.Combine(cookedDir, target.CookPlatform, session.ProjectFile.GetFileNameWithoutExtension(), "Metadata", "Crypto.json");
		string[] cryptoArguments = FileReference.Exists(cryptoKeys) ? [$"-cryptokeys={cryptoKeys.FullName}"] : [];

		string member = $"stage-contents.{target.PayloadName}.txt";
		FileReference contentsFile = FileReference.Combine(memberDir, member);
		await RunPhaseAsync(session, $"D4 containers {target.PayloadName}", async () =>
		{
			// Only content paks are Unreal pak files; a staged build also carries third-party files with the same extension.
			List<FileReference> paks = DirectoryReference.EnumerateFiles(payloadRoot, "*.pak", SearchOption.AllDirectories).Where(IsContentContainer).Order().ToList();
			List<FileReference> containers = DirectoryReference.EnumerateFiles(payloadRoot, "*.utoc", SearchOption.AllDirectories).Where(IsContentContainer).Order().ToList();
			if (paks.Count == 0 || containers.Count == 0)
			{
				throw new AutomationException("Staged payload {0} has {1} pak files and {2} IoStore containers", target.PayloadName, paks.Count, containers.Count);
			}
			SortedSet<string> contents = new(StringComparer.Ordinal);
			HashSet<string> names = [];
			int pakEntryCount = 0;
			int chunkCount = 0;
			for (int index = 0; index < paks.Count; index++)
			{
				await RunToolAsync(session, session.UnrealPak, $"pak-verify-{target.PayloadName}-{index}", s_validationDeadline, [paks[index].FullName, "-Verify", .. cryptoArguments]);
				FileReference listing = FileReference.Combine(session.EvidenceDir, $"pak-{target.PayloadName}-{index}.csv");
				await RunToolAsync(session, session.UnrealPak, $"pak-list-{target.PayloadName}-{index}", s_validationDeadline, [paks[index].FullName, "-List", "-ExtractToMountPoint", $"-csv={listing.FullName}", .. cryptoArguments]);
				pakEntryCount += await ReadListingAsync(listing, "Filename", $"{PakEntryPrefix}{paks[index].GetFileName()}:", target.PayloadName, contents, names);
			}

			for (int index = 0; index < containers.Count; index++)
			{
				FileReference listing = FileReference.Combine(session.EvidenceDir, $"container-{target.PayloadName}-{index}.csv");
				await RunToolAsync(session, session.UnrealPak, $"container-list-{target.PayloadName}-{index}", s_validationDeadline, [$"-ListContainer={containers[index].FullName}", $"-csv={listing.FullName}", .. cryptoArguments]);
				int listed = await ReadListingAsync(listing, "ChunkId", $"{containers[index].GetFileName()}:", target.PayloadName, contents, names);
				chunkCount += listed;
				if (listed > 0)
				{
					// The reader reports a chunk hash mismatch as a warning and still exits zero.
					await RunToolAsync(session, session.UnrealPak, $"container-read-{target.PayloadName}-{index}", s_validationDeadline,
						["IoStore", "-ProfileReadSpeed", $"-Container={containers[index].FullName}", "-ReadType=Read", "-Validate", "-MaxJobCount=8", .. cryptoArguments], "Read hash mismatch");
				}
			}
			if (chunkCount == 0)
			{
				throw new AutomationException("The IoStore containers of {0} hold no chunks", target.PayloadName);
			}
			await File.WriteAllLinesAsync(contentsFile.FullName, contents);
			session.Report.Add($"{target.PayloadName}: {paks.Count} pak files with {pakEntryCount} entries verified, {containers.Count} containers with {chunkCount} chunks read back");
		});
		return (member, await HashFileAsync(contentsFile));
	}

	/// <summary>
	/// Adds one "&lt;prefix&gt;&lt;name&gt; &lt;hash&gt; &lt;size&gt;" line per row of an UnrealPak csv listing. The prefix names
	/// the pak or container: a build in several chunks can hold the same file or chunk in more than one of them.
	/// </summary>
	/// <param name="listing">Csv listing to read.</param>
	/// <param name="nameColumn">Column that holds the name of an entry.</param>
	/// <param name="prefix">Prefix of every name.</param>
	/// <param name="payload">Name of the payload, for failure messages.</param>
	/// <param name="contents">Receives the lines.</param>
	/// <param name="names">Prefixed names seen so far in the payload; a repeat is rejected.</param>
	/// <returns>The row count.</returns>
	static async Task<int> ReadListingAsync(FileReference listing, string nameColumn, string prefix, string payload, SortedSet<string> contents, HashSet<string> names)
	{
		string[] rows = (await File.ReadAllLinesAsync(listing.FullName)).Where(row => row.Length > 0).ToArray();
		if (rows.Length == 0)
		{
			throw new AutomationException("Listing {0} is empty", listing);
		}
		string[] header = rows[0].Split(',').Select(column => column.Trim()).ToArray();
		int name = Array.IndexOf(header, nameColumn);
		int hash = Array.IndexOf(header, "Hash");
		int size = Array.IndexOf(header, "Size");
		if (name < 0 || hash < 0 || size < 0)
		{
			throw new AutomationException("Listing {0} lacks the {1}, Hash or Size column", listing, nameColumn);
		}
		foreach (string[] row in rows.Skip(1).Select(row => row.Split(',')))
		{
			// The listing is not quoted, so a comma inside a file name would shift the columns read below.
			if (row.Length != header.Length)
			{
				throw new AutomationException("Listing {0} has a row with {1} columns where the header has {2}", listing, row.Length, header.Length);
			}
			string entry = prefix + row[name].Trim();
			if (!names.Add(entry))
			{
				throw new AutomationException("{0} appears twice in one pak or container of {1}", entry, payload);
			}
			contents.Add($"{entry} {row[hash].Trim()} {row[size].Trim()}");
		}
		return rows.Length - 1;
	}

	/// <summary>
	/// Tells whether a staged file lies under a Content/Paks directory, where the content paks and IoStore containers are.
	/// </summary>
	/// <param name="file">Staged file.</param>
	/// <returns>True when it does; false otherwise.</returns>
	static bool IsContentContainer(FileReference file)
	{
		return file.FullName.Replace('\\', '/').Contains("/Content/Paks/", StringComparison.OrdinalIgnoreCase);
	}

	/// <summary>
	/// D4 membership. Containers built independently are not byte-comparable, so the comparison is of what they hold.
	/// </summary>
	/// <remarks>
	/// What staging takes from the cook store must be the same in both: every chunk, every pak entry that is a cook-store file, and
	/// the sets of pak entries and staged file paths. What does not come through Zen is compared for the record only: the content
	/// of files staging generates itself or takes from the workspace, and the presence of files the cooker wrote into the source
	/// cook directory without recording them in the oplog.
	/// </remarks>
	/// <param name="session">The step's session.</param>
	/// <param name="target">Stage target that was staged.</param>
	/// <param name="payload">The source staging of the target, from the handoff.</param>
	/// <param name="store">Cook store the target stages from.</param>
	/// <param name="payloadRoot">Directory of the payload staged from the imported store.</param>
	/// <param name="contentsFile">Contents of the payload staged from the imported store.</param>
	/// <returns>Completes when what staging takes from the cook store is the same in both stagings.</returns>
	static async Task CompareStagingAsync(Session session, StageTarget target, Payload payload, CookStore store, DirectoryReference payloadRoot, FileReference contentsFile)
	{
		FileReference sourceContentsFile = await VerifyMemberAsync(session, payload.ContentsMember, payload.ContentsSha256);
		Dictionary<string, string> sourceContents = ParseContents(await File.ReadAllLinesAsync(sourceContentsFile.FullName));
		Dictionary<string, string> importedContents = ParseContents(await File.ReadAllLinesAsync(contentsFile.FullName));
		HashSet<string> cookStoreFiles = new(await File.ReadAllLinesAsync(LooseFileList(session, target.CookPlatform).FullName), StringComparer.OrdinalIgnoreCase);
		HashSet<string> uncoveredCookFiles = new(await File.ReadAllLinesAsync((await VerifyMemberAsync(session, store.UncoveredMember, store.UncoveredSha256)).FullName), StringComparer.OrdinalIgnoreCase);

		List<string> differences = [];
		List<string> ungated = [];
		int cookStorePakEntries = 0;
		foreach ((string name, string content) in sourceContents)
		{
			// A chunk always comes from the cook store. A pak entry does only if the import rebuilt its file from the snapshot.
			// Pak entries are listed with their mount point, which lies under the root the cook directory mirrors.
			string pakPath = name.StartsWith(PakEntryPrefix, StringComparison.Ordinal) ? name[(name.IndexOf(':', PakEntryPrefix.Length) + 1)..] : null;
			if (pakPath != null && pakPath.StartsWith(PakMountRoot, StringComparison.Ordinal))
			{
				pakPath = pakPath[PakMountRoot.Length..];
			}
			bool fromCookStore = pakPath == null || cookStoreFiles.Contains(pakPath);
			if (pakPath != null && fromCookStore)
			{
				cookStorePakEntries++;
			}

			if (importedContents.TryGetValue(name, out string importedContent))
			{
				if (importedContent == content)
				{
					continue;
				}
				string change = $"changed: {name} (source {content}, imported {importedContent})";
				if (fromCookStore)
				{
					differences.Add(change);
				}
				else
				{
					ungated.Add(change);
				}
			}
			else if (pakPath != null && uncoveredCookFiles.Contains(pakPath))
			{
				ungated.Add($"only in source staging, a cook-directory file that is not in the oplog: {name}");
			}
			else
			{
				differences.Add($"only in source staging: {name}");
			}
		}
		differences.AddRange(importedContents.Keys.Where(name => !sourceContents.ContainsKey(name)).Select(name => $"only in imported staging: {name}"));

		List<FileEntry> sourceFiles = await ReadInventoryMemberAsync(session, payload);
		Dictionary<string, FileEntry> importedFiles = (await InventoryAsync(payloadRoot)).ToDictionary(entry => entry.RelativePath, StringComparer.OrdinalIgnoreCase);
		HashSet<string> sourcePaths = new(sourceFiles.Select(entry => entry.RelativePath), StringComparer.OrdinalIgnoreCase);
		differences.AddRange(sourcePaths.Where(path => !importedFiles.ContainsKey(path)).Select(path => $"file only in source staging: {path}"));
		differences.AddRange(importedFiles.Keys.Where(path => !sourcePaths.Contains(path)).Select(path => $"file only in imported staging: {path}"));
		foreach (FileEntry entry in sourceFiles)
		{
			if (entry.RelativePath.Contains("/Content/Paks/", StringComparison.OrdinalIgnoreCase) || !importedFiles.TryGetValue(entry.RelativePath, out FileEntry imported) || imported.Sha256 == entry.Sha256)
			{
				continue;
			}
			// A file staged outside the containers is from the cook store when the import rebuilt a file of that path.
			if (cookStoreFiles.Contains(entry.RelativePath))
			{
				differences.Add($"changed: file {entry.RelativePath}");
			}
			else
			{
				ungated.Add($"changed: file {entry.RelativePath}");
			}
		}

		await File.WriteAllLinesAsync(FileReference.Combine(session.EvidenceDir, $"staging-content-differences.{payload.Name}.txt").FullName, ungated);
		session.Report.Add($"{payload.Name}: {ungated.Count} pak entries and staged files that do not come from the cook store differ from the source staging (not gated)" + (ungated.Count > 0 ? ": " + String.Join("; ", ungated.Take(8)) : ""));
		if (differences.Count > 0)
		{
			await File.WriteAllLinesAsync(FileReference.Combine(session.EvidenceDir, $"staging-differences.{payload.Name}.txt").FullName, differences);
			throw new AutomationException("Staging {0} from the imported store differs from the source staging in {1} entries, first:\n{2}", payload.Name, differences.Count, String.Join("\n", differences.Take(20)));
		}
		session.Report.Add($"{payload.Name}: {sourceContents.Count} pak entries and chunks, {cookStorePakEntries} of them pak entries of cook-store files, and {sourcePaths.Count} staged files match the source staging");
	}

	/// <summary>
	/// Splits "name hash size" lines into name and "hash size"; a name can itself contain spaces.
	/// </summary>
	/// <param name="lines">Lines of a staged payload's contents.</param>
	/// <returns>The "hash size" of each entry by name.</returns>
	static Dictionary<string, string> ParseContents(string[] lines)
	{
		Dictionary<string, string> contents = new(StringComparer.Ordinal);
		foreach (string line in lines)
		{
			int split = line.LastIndexOf(' ', line.LastIndexOf(' ') - 1);
			contents.Add(line[..split], line[(split + 1)..]);
		}
		return contents;
	}

	/// <summary>
	/// Lists the files of an imported cook store that staging takes from the store, relative to its cook directory: those rebuilt
	/// from the snapshot and those an AdditionalFilesToStage op lists.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="platform">Cook platform of the store.</param>
	/// <returns>The file that holds the list.</returns>
	static FileReference LooseFileList(Session session, string platform)
	{
		return FileReference.Combine(session.ImportedListDir, $"{platform}.loose-files.txt");
	}

	#endregion

	#region Payloads

	/// <summary>
	/// Inventories a directory, writes the inventory as a handoff member and uploads the directory as a payload in a new build.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="name">Payload name.</param>
	/// <param name="root">Directory to upload.</param>
	/// <param name="handoffScratch">Directory the handoff members are assembled in.</param>
	/// <returns>The uploaded payload, without contents.</returns>
	static async Task<Payload> UploadPayloadAsync(Session session, string name, DirectoryReference root, DirectoryReference handoffScratch)
	{
		List<FileEntry> inventory = null;
		await RunPhaseAsync(session, $"Pre-upload inventory {name}", async () => inventory = await InventoryAsync(root));

		string inventoryMember = $"payload-inventory.{name}.json";
		FileReference inventoryFile = FileReference.Combine(handoffScratch, inventoryMember);
		await File.WriteAllBytesAsync(inventoryFile.FullName, JsonSerializer.SerializeToUtf8Bytes(inventory, s_jsonOptions));

		Payload payload = new(name, CbObjectId.NewObjectId().ToString(), CbObjectId.NewObjectId().ToString(), inventoryMember, await HashFileAsync(inventoryFile), null, null);
		Log.Logger.LogInformation("Payload {Name}: build {BuildId}, part {PartId}, {Count} files, {Bytes} bytes", payload.Name, payload.BuildId, payload.PartId, inventory.Count, inventory.Sum(entry => entry.Length));
		await RunPhaseAsync(session, $"Upload {name}", () => UploadBuildAsync(session, name, root, name, inventory, payload.BuildId, payload.PartId));
		return payload;
	}

	/// <summary>
	/// D5. Downloads a payload into an empty target and requires it to equal the uploaded one, then requires a download onto the
	/// damaged target to restore it.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="payload">Payload to download.</param>
	/// <returns>Completes when the payload has passed.</returns>
	static async Task DownloadPayloadAsync(Session session, Payload payload)
	{
		List<FileEntry> inventory = await ReadInventoryMemberAsync(session, payload);
		DirectoryReference coldTarget = DirectoryReference.Combine(session.Root, "cold", payload.Name);
		await RunPhaseAsync(session, $"Cold download {payload.Name}", () => RunToolAsync(session, session.Zen, $"download-{payload.Name}", s_transferDeadline,
			DownloadArguments(session, $"download-{payload.Name}", coldTarget, payload.BuildId, "--build-part-id", payload.PartId, "--force", "--zen-cache-upload=false")));

		await RunPhaseAsync(session, $"D5 distributable equality {payload.Name}", async () =>
		{
			List<FileEntry> downloaded = await InventoryAsync(coldTarget);
			await File.WriteAllBytesAsync(FileReference.Combine(session.EvidenceDir, $"download-inventory.{payload.Name}.json").FullName, JsonSerializer.SerializeToUtf8Bytes(downloaded, s_jsonOptions));
			List<string> differences = CompareInventories(inventory, downloaded);
			if (differences.Count > 0)
			{
				throw new AutomationException("Downloaded payload {0} differs from the uploaded one in {1} files, first:\n{2}", payload.Name, differences.Count, String.Join("\n", differences.Take(20)));
			}
			CheckComparatorDetectsDifferences(downloaded);
			session.Report.Add($"{payload.Name}: {downloaded.Count} files, {downloaded.Sum(entry => entry.Length) / (1024 * 1024)} MiB identical after download");
		});
		// The common download is onto an existing, out-of-date target. One file is removed, one cut short and one added,
		// and a download that keeps the target's content must bring it back to exactly the uploaded build.
		await RunPhaseAsync(session, $"Repair download {payload.Name}", async () =>
		{
			FileEntry removed = inventory[0];
			FileEntry truncated = inventory.Where(entry => entry != removed).MaxBy(entry => entry.Length) ?? removed;
			// A download restores a file's read-only attribute, which the candidate's own binaries carry from the workspace.
			foreach (FileEntry entry in new[] { removed, truncated })
			{
				FileReference.SetAttributes(FileReference.Combine(coldTarget, entry.RelativePath), FileAttributes.Normal);
			}
			FileReference.Delete(FileReference.Combine(coldTarget, removed.RelativePath));
			if (truncated != removed)
			{
				using FileStream stream = new(FileReference.Combine(coldTarget, truncated.RelativePath).FullName, FileMode.Open, FileAccess.Write);
				stream.SetLength(truncated.Length / 2);
			}
			await File.WriteAllTextAsync(FileReference.Combine(coldTarget, "zen-validation-extra-file").FullName, "not part of the build");
			// On the cold download's own CLI state: the repair is a second download of the same target.
			await RunToolAsync(session, session.Zen, $"repair-{payload.Name}", s_transferDeadline,
				DownloadArguments(session, $"download-{payload.Name}", coldTarget, payload.BuildId, "--build-part-id", payload.PartId, "--clean", "--zen-cache-upload=false"));
			List<string> differences = CompareInventories(inventory, await InventoryAsync(coldTarget));
			if (differences.Count > 0)
			{
				throw new AutomationException("Payload {0} differs from the uploaded one in {1} files after the repair download, first:\n{2}", payload.Name, differences.Count, String.Join("\n", differences.Take(20)));
			}
		});
		// A staged payload is large, and the next download needs the space.
		FileUtils.ForceDeleteDirectory(coldTarget);

		if (session.IncludeCachedDownload)
		{
			await DownloadCachedPayloadAsync(session, payload, inventory);
		}
	}

	/// <summary>
	/// Fills an owned, empty Zen build cache with one download, then requires a second download to be served from it and to be
	/// identical.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="payload">Payload to download.</param>
	/// <param name="inventory">Inventory of the uploaded payload.</param>
	/// <returns>Completes when the payload has passed.</returns>
	static async Task DownloadCachedPayloadAsync(Session session, Payload payload, List<FileEntry> inventory)
	{
		int port = FindUnusedPort();
		await using OwnedServer cache = await OwnedServer.StartAsync(session, $"cache-{payload.Name}", DirectoryReference.Combine(session.Root, "cache", payload.Name), port, "--buildstore-enabled");
		string cacheHost = $"--zen-cache-host=http://localhost:{port}";
		DirectoryReference warmTarget = DirectoryReference.Combine(session.Root, "warm", payload.Name);
		await RunPhaseAsync(session, $"Cache warm-up download {payload.Name}", () => RunToolAsync(session, session.Zen, $"warm-{payload.Name}", s_transferDeadline,
			DownloadArguments(session, $"warm-{payload.Name}", warmTarget, payload.BuildId, "--build-part-id", payload.PartId, "--force", cacheHost, "--zen-cache-upload=true")));
		FileUtils.ForceDeleteDirectory(warmTarget);

		DirectoryReference cachedTarget = DirectoryReference.Combine(session.Root, "cached", payload.Name);
		await RunPhaseAsync(session, $"Cached download {payload.Name}", () => RunToolAsync(session, session.Zen, $"cached-{payload.Name}", s_transferDeadline,
			DownloadArguments(session, $"cached-{payload.Name}", cachedTarget, payload.BuildId, "--build-part-id", payload.PartId, "--force", cacheHost, "--zen-cache-upload=false")));
		await RunPhaseAsync(session, $"D5 cached distributable equality {payload.Name}", async () =>
		{
			List<string> differences = CompareInventories(inventory, await InventoryAsync(cachedTarget));
			if (differences.Count > 0)
			{
				throw new AutomationException("Payload {0} downloaded through the cache differs from the uploaded one in {1} files, first:\n{2}", payload.Name, differences.Count, String.Join("\n", differences.Take(20)));
			}
			// Equal bytes do not show where they came from; the CLI's own summary does.
			string[] log = await File.ReadAllLinesAsync(FileReference.Combine(session.EvidenceDir, $"cached-{payload.Name}.log").FullName);
			Match served = log.Select(line => Regex.Match(line, @"Served:\s+\d+ \([^)]*\) from store,\s+(\d+) \(([^)]*)\) from cache")).LastOrDefault(match => match.Success);
			if (served == null || served.Groups[1].Value == "0")
			{
				throw new AutomationException("The cached download of {0} was not served from the cache: {1}", payload.Name, served?.Value ?? "no 'Served:' summary in the log");
			}
			session.Report.Add($"{payload.Name}: {served.Groups[1].Value} chunks ({served.Groups[2].Value}) served from the cache");
		});
		FileUtils.ForceDeleteDirectory(cachedTarget);
		await cache.StopAsync();
	}

	/// <summary>
	/// Uploads exactly the listed files as one part of a new build, then requires the remote listing to hold that part and nothing
	/// else.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="label">Label of the upload in evidence file names and in the build's name.</param>
	/// <param name="root">Directory the files are under.</param>
	/// <param name="partName">Name of the build part.</param>
	/// <param name="files">Files to upload.</param>
	/// <param name="buildId">Id of the build to create.</param>
	/// <param name="partId">Id of the build part to create.</param>
	/// <returns>Completes when the build is uploaded and its remote listing matches.</returns>
	static async Task UploadBuildAsync(Session session, string label, DirectoryReference root, string partName, List<FileEntry> files, string buildId, string partId)
	{
		FileReference manifestFile = FileReference.Combine(session.EvidenceDir, $"upload-manifest.{label}.json");
		Dictionary<string, object> manifest = new()
		{
			["parts"] = new Dictionary<string, object> { [partName] = new { partId, files = files.Select(entry => entry.RelativePath) } }
		};
		await File.WriteAllBytesAsync(manifestFile.FullName, JsonSerializer.SerializeToUtf8Bytes(manifest, s_jsonOptions));

		FileReference metadataFile = FileReference.Combine(session.EvidenceDir, $"upload-metadata.{label}.json");
		await File.WriteAllBytesAsync(metadataFile.FullName, JsonSerializer.SerializeToUtf8Bytes(BuildMetadata(session, $"zen-validation-{session.Id}-{label}", PayloadBucketPlatform), s_jsonOptions));

		await RunToolAsync(session, session.Zen, $"upload-{label}", s_transferDeadline,
			[
				"builds", "upload", root.FullName, .. BuildStorageArguments(session.Storage),
				"--create-build", "--build-id", buildId, "--manifest-path", manifestFile.FullName, "--metadata-path", metadataFile.FullName,
				"--verify", "--plain-progress", .. IsolationArguments(session, $"upload-{label}"), "--zen-cache-upload=false"
			]);

		FileReference remoteFile = FileReference.Combine(session.EvidenceDir, $"remote-build.{label}.json");
		await RunToolAsync(session, session.Zen, $"ls-{label}", s_metadataDeadline,
			[
				"builds", "ls", .. BuildStorageArguments(session.Storage), "--build-id", buildId, "--build-part-id", partId,
				"--result-path", remoteFile.FullName, .. IsolationArguments(session, $"ls-{label}")
			]);

		using JsonDocument document = JsonDocument.Parse(await File.ReadAllBytesAsync(remoteFile.FullName));
		JsonElement listing = document.RootElement;
		JsonElement[] parts = listing.GetProperty("parts").EnumerateArray().ToArray();
		if (!String.Equals(listing.GetProperty("buildId").GetString(), buildId, StringComparison.OrdinalIgnoreCase) || parts.Length != 1 ||
			!String.Equals(parts[0].GetProperty("id").GetString(), partId, StringComparison.OrdinalIgnoreCase) ||
			parts[0].GetProperty("partName").GetString() != partName)
		{
			throw new AutomationException("Remote listing {0} is not exactly build {1} part {2} ({3})", remoteFile, buildId, partId, partName);
		}
		// The listing carries IoHashes, which are not comparable to the inventory's SHA-256; the download gate covers content.
		IEnumerable<(string, long)> remote = parts[0].GetProperty("files").EnumerateArray().Select(file => (file.GetProperty("path").GetString(), file.GetProperty("rawSize").GetInt64())).Order();
		IEnumerable<(string, long)> local = files.Select(entry => (entry.RelativePath, entry.Length)).Order();
		if (!remote.SequenceEqual(local))
		{
			throw new AutomationException("Remote listing {0} does not match the uploaded paths and sizes", remoteFile);
		}
	}

	/// <summary>
	/// Builds the metadata of a build. The cloud host rejects a build without project, branch, baselineBranch and platform.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="name">Name of the build.</param>
	/// <param name="platform">Platform of the build.</param>
	/// <returns>The metadata.</returns>
	static Dictionary<string, string> BuildMetadata(Session session, string name, string platform)
	{
		string baselineBranch = ZenEnvVars.CloudPublishBaselineBranch;
		return new()
		{
			["name"] = name,
			["project"] = session.Storage.Project,
			["branch"] = session.Storage.Branch,
			["baselineBranch"] = String.IsNullOrEmpty(baselineBranch) ? session.Storage.Branch : ICloudStorage.SanitizeBucketValue(baselineBranch),
			["platform"] = platform,
			["job"] = HordeEnvVars.JobId ?? "",
			["step"] = HordeEnvVars.StepId ?? ""
		};
	}

	/// <summary>
	/// Builds the zen arguments that name the storage and bucket of the payload builds.
	/// </summary>
	/// <param name="storage">Storage the builds are in.</param>
	/// <returns>The arguments.</returns>
	static IEnumerable<string> BuildStorageArguments(Storage storage)
	{
		if (storage.StoragePath != null)
		{
			return ["--storage-path", Path.Combine(storage.StoragePath, "builds"), "--namespace", storage.Namespace, "--bucket", storage.PayloadBucket()];
		}
		string[] arguments = ["--url", storage.Host, "--namespace", storage.Namespace, "--bucket", storage.PayloadBucket(), "--access-token-env", AccessTokenEnvVar];
		return storage.AssumeHttp2 ? arguments.Append("--assume-http2") : arguments;
	}

	/// <summary>
	/// Builds the zen arguments of a download that verifies what it wrote and scavenges nothing from other downloads on the
	/// machine.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="phase">Phase whose private CLI state the download uses.</param>
	/// <param name="target">Directory to download into.</param>
	/// <param name="buildId">Id of the build to download.</param>
	/// <param name="selection">The part to download and what to do with the target's own content: --force ignores it, --clean removes
	/// what does not belong to the build.</param>
	/// <returns>The arguments.</returns>
	static string[] DownloadArguments(Session session, string phase, DirectoryReference target, string buildId, params string[] selection)
	{
		return
		[
			"builds", "download", target.FullName, .. BuildStorageArguments(session.Storage), "--build-id", buildId, .. selection,
			"--verify", "--enable-scavenge=false", "--plain-progress", .. IsolationArguments(session, phase)
		];
	}

	/// <summary>
	/// Builds the zen arguments for private CLI state per phase, and no build cache taken from the environment.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="phase">Phase the state belongs to.</param>
	/// <returns>The arguments.</returns>
	static IEnumerable<string> IsolationArguments(Session session, string phase)
	{
		return
		[
			"--zen-folder-path", DirectoryReference.Combine(session.Root, phase + "-state").FullName,
			"--system-dir", DirectoryReference.Combine(session.Root, phase + "-system").FullName,
			"--zen-cache-host-env="
		];
	}

	/// <summary>
	/// Computes the SHA-256 of a file.
	/// </summary>
	/// <param name="file">File to hash.</param>
	/// <returns>The hash as lowercase hex.</returns>
	static async Task<string> HashFileAsync(FileReference file)
	{
		using FileStream stream = FileReference.Open(file, FileMode.Open, FileAccess.Read, FileShare.Read);
		return Convert.ToHexStringLower(await SHA256.HashDataAsync(stream));
	}

	/// <summary>
	/// Lists every file under a directory with its size and SHA-256, ordered by path. A reparse point is rejected.
	/// </summary>
	/// <param name="root">Directory to inventory.</param>
	/// <returns>The files; never empty.</returns>
	static async Task<List<FileEntry>> InventoryAsync(DirectoryReference root)
	{
		// Hidden and system files are part of the distributable; reparse points are reported so they can be rejected, not followed.
		EnumerationOptions options = new() { RecurseSubdirectories = true, AttributesToSkip = 0 };
		List<FileInfo> files = [];
		foreach (FileSystemInfo info in new DirectoryInfo(root.FullName).EnumerateFileSystemInfos("*", options).OrderBy(info => info.FullName, StringComparer.Ordinal))
		{
			if (info.Attributes.HasFlag(FileAttributes.ReparsePoint))
			{
				throw new AutomationException("Payload contains a reparse point: {0}", info.FullName);
			}
			if (info is FileInfo fileInfo)
			{
				files.Add(fileInfo);
			}
		}
		FileEntry[] hashed = new FileEntry[files.Count];
		await Parallel.ForEachAsync(Enumerable.Range(0, files.Count), new ParallelOptions { MaxDegreeOfParallelism = 8 }, async (index, _) =>
		{
			FileReference file = new(files[index]);
			hashed[index] = new FileEntry(file.MakeRelativeTo(root).Replace('\\', '/'), files[index].Length, await HashFileAsync(file));
		});
		List<FileEntry> entries = [.. hashed];
		if (entries.Count == 0)
		{
			throw new AutomationException("No files under {0}", root);
		}
		return entries;
	}

	/// <summary>
	/// Compares two inventories by path, size and checksum; paths compare without regard to case.
	/// </summary>
	/// <param name="expected">Inventory that is required.</param>
	/// <param name="actual">Inventory that was found.</param>
	/// <returns>One line per missing, changed, extra or case-colliding file; empty when the inventories are equal.</returns>
	static List<string> CompareInventories(List<FileEntry> expected, List<FileEntry> actual)
	{
		List<string> differences = [];
		Dictionary<string, FileEntry> unmatched = new(StringComparer.OrdinalIgnoreCase);
		foreach (FileEntry entry in actual)
		{
			if (!unmatched.TryAdd(entry.RelativePath, entry))
			{
				differences.Add($"case-colliding: {entry.RelativePath}");
			}
		}
		foreach (FileEntry entry in expected)
		{
			if (!unmatched.Remove(entry.RelativePath, out FileEntry match))
			{
				differences.Add($"missing: {entry.RelativePath}");
			}
			else if (match.Length != entry.Length || !String.Equals(match.Sha256, entry.Sha256, StringComparison.OrdinalIgnoreCase))
			{
				differences.Add($"changed: {entry.RelativePath}");
			}
		}
		differences.AddRange(unmatched.Keys.Select(path => $"extra: {path}"));
		return differences;
	}

	/// <summary>
	/// A comparator that has only ever reported equality proves nothing, so each run shows it rejecting altered inventories.
	/// </summary>
	/// <param name="inventory">Inventory to alter.</param>
	static void CheckComparatorDetectsDifferences(List<FileEntry> inventory)
	{
		FileEntry first = inventory[0];
		(string Kind, List<FileEntry> Altered)[] cases =
		[
			("changed", [first with { Sha256 = new string('0', first.Sha256.Length) }, .. inventory.Skip(1)]),
			("missing", inventory.Skip(1).ToList()),
			("extra", [.. inventory, new FileEntry("zen-validation-comparator-check", 0, first.Sha256)])
		];
		foreach ((string kind, List<FileEntry> altered) in cases)
		{
			List<string> differences = CompareInventories(inventory, altered);
			if (differences.Count != 1 || !differences[0].StartsWith(kind + ":", StringComparison.Ordinal))
			{
				throw new AutomationException("Inventory comparator did not report exactly one '{0}' difference: {1}", kind, String.Join("; ", differences));
			}
		}
	}

	#endregion

	/// <summary>
	/// Runs a phase and adds its outcome and duration to the step's report.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="name">Name of the phase in the report.</param>
	/// <param name="phase">Work of the phase.</param>
	/// <returns>Completes when the phase has passed.</returns>
	static async Task RunPhaseAsync(Session session, string name, Func<Task> phase)
	{
		Stopwatch timer = Stopwatch.StartNew();
		try
		{
			await phase();
		}
		catch
		{
			session.Report.Add($"{name}: Failed after {timer.Elapsed.TotalSeconds:F1}s");
			throw;
		}
		session.Report.Add($"{name}: Passed in {timer.Elapsed.TotalSeconds:F1}s");
		Log.Logger.LogInformation("Zen validation phase '{Phase}' passed in {Seconds:F1}s", name, timer.Elapsed.TotalSeconds);
	}

	/// <summary>
	/// Runs a tool with its output logged and kept in the evidence directory, and requires it to exit with zero within a deadline.
	/// </summary>
	/// <param name="session">The step's session.</param>
	/// <param name="tool">Executable to run.</param>
	/// <param name="phase">Names the log file and the failure.</param>
	/// <param name="deadline">Time the tool is given.</param>
	/// <param name="arguments">Arguments of the tool.</param>
	/// <param name="forbiddenOutput">Names text that fails the run when a tool prints it, for tools that report a failure and still
	/// exit zero.</param>
	/// <returns>Completes when the tool has exited with zero.</returns>
	static async Task RunToolAsync(Session session, FileReference tool, string phase, TimeSpan deadline, string[] arguments, string forbiddenOutput = null)
	{
		// A traced tool writes a trace named like its log.
		FileReference traceFile = FileReference.Combine(session.EvidenceDir, phase + ".utrace");
		if (tool == session.Zen && session.ZenTraceChannels != null)
		{
			// zen takes these ahead of its command.
			arguments = [$"--trace={session.ZenTraceChannels}", $"--tracefile={traceFile}", .. arguments];
		}
		else if (tool == session.UnrealPak && session.UnrealTraceChannels != null)
		{
			arguments = [.. arguments, $"-trace={session.UnrealTraceChannels}", $"-tracefile={traceFile}"];
		}
		string commandLine = CommandLineArguments.Join(arguments);
		Log.Logger.LogInformation("Running {Tool} {Arguments}", tool, commandLine);

		Dictionary<string, string> environment = ManagedProcess.GetCurrentEnvVars();
		if (session.Storage is { StoragePath: null })
		{
			environment[AccessTokenEnvVar] = ZenEnvVars.CloudDataCacheAccessToken;
		}

		using CancellationTokenSource cancellation = new(deadline);
		using ManagedProcessGroup group = new();
		using ManagedProcess process = new(group, tool.FullName, commandLine, null, environment, [], ProcessPriorityClass.Normal);
		using StreamWriter log = new(FileReference.Combine(session.EvidenceDir, phase + ".log").FullName);
		bool forbiddenSeen = false;
		try
		{
			// The tool's own retry and progress lines must not be matched as build errors; the exit code decides.
			Log.WriteLine(LogEventType.Console, "<-- Suspend Log Parsing -->");
			for (string line = await process.ReadLineAsync(cancellation.Token); line != null; line = await process.ReadLineAsync(cancellation.Token))
			{
				await log.WriteLineAsync(line);
				Log.Logger.LogInformation("{Line}", line);
				forbiddenSeen |= forbiddenOutput != null && line.Contains(forbiddenOutput, StringComparison.OrdinalIgnoreCase);
			}
			await process.WaitForExitAsync(cancellation.Token);
		}
		catch (OperationCanceledException)
		{
			throw new AutomationException("{0} exceeded its {1}-second deadline", phase, deadline.TotalSeconds);
		}
		finally
		{
			Log.WriteLine(LogEventType.Console, "<-- Resume Log Parsing -->");
		}
		if (process.ExitCode != 0 || forbiddenSeen)
		{
			throw new ToolFailedException(process.ExitCode, $"{phase} failed: exit code {process.ExitCode}" + (forbiddenSeen ? $", output contains '{forbiddenOutput}'" : ""));
		}
	}
}
