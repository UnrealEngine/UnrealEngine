// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Jobs;
using EpicGames.Horde.Jobs.Templates;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Polly;
using Polly.Retry;

#nullable enable

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a <see cref="CreateArtifactTask"/>.
	/// </summary>
	public class RetrieveArtifactTaskParameters
	{
		/// <summary>
		/// Stream containing the artifact
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Stream { get; set; } = null!;

		/// <summary>
		/// Change number for the artifact
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Commit { get; set; }

		/// <summary>
		/// Maximum commit for the artifact
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? MaxCommit { get; set; }

		/// <summary>
		/// Name of the artifact
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Name { get; set; } = null!;

		/// <summary>
		/// The artifact type. Determines the permissions and expiration policy for the artifact.
		/// </summary>
		[TaskParameter]
		public string Type { get; set; } = null!;

		/// <summary>
		/// Keys for the artifact
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Keys { get; set; } = null!;

		/// <summary>
		/// Semicolon-separated list of Horde template IDs. Determines what job to query artifacts for.
		/// Grabs the most recent job across those templates in the commit range.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? TemplateIds { get; set; }

		/// <summary>
		/// Whether or not to check preflight jobs for artifacts within the CL range.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool IncludePreflight { get; set; }

		/// <summary>
		/// Output directory for where the artifacts get put into.
		/// </summary>
		[TaskParameter]
		public string? OutputDir { get; set; }

		/// <summary>
		/// Whether or not to throw an error if the artifact was not found
		/// </summary>
		/// <remarks>For backwards compatibility defaults to true</remarks>
		[TaskParameter(Optional = true)]
		public bool ErrorIfNotFound { get; set; } = true;

		/// <summary>
		/// Append the environment variable UE_HORDE_JOBID to the artifact query
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool ScopeToJobId { get; set; }

		/// <summary>
		/// For temp-storage/step-output artifacts, preserve the source layout by stripping the top-level "block-*"
		/// wrapper directory, extracting its contents directly into OutputDir
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool PreserveSourceLayout { get; set; }

		/// <summary>
		/// For temp-storage/step-output artifacts, skip candidates whose content contains only tag manifests and no
		/// "block-*" content directory, selecting the first match that actually carries build products. Useful when
		/// multiple templates publish an artifact with the same name/type/keys but only one contains the outputs.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool RequireContentBlock { get; set; }

		/// <summary>
		/// Whether to flush each extracted file's mapped writes to disk as it completes (Windows only), so a later step can load
		/// extracted DLLs/EXEs safely. If unspecified, files are flushed unless the UE_HORDE_DISABLE_EXTRACT_FLUSH environment
		/// variable is set to 1.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool? FlushOutput { get; set; } = null;
	}

	/// <summary>
	/// Retrieves an artifact from Horde
	/// </summary>
	[TaskElement("RetrieveArtifact", typeof(RetrieveArtifactTaskParameters))]
	public class RetrieveArtifactTask : BgTaskImpl
	{
		readonly RetrieveArtifactTaskParameters _parameters;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="parameters">Parameters for this task.</param>
		public RetrieveArtifactTask(RetrieveArtifactTaskParameters parameters)
			=> _parameters = parameters;

		/// <inheritdoc/>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			if (!String.IsNullOrEmpty(_parameters.Commit) && !String.IsNullOrEmpty(_parameters.MaxCommit))
			{
				throw new AutomationException("Cannot specify both Commit and MaxCommit parameters for retrieving an artifact.");
			}

			// Figure out the current change and stream id
			StreamId streamId;
			if (!String.IsNullOrEmpty(_parameters.Stream))
			{
				streamId = new StreamId(_parameters.Stream);
			}
			else
			{
				string? streamIdEnvVar = HordeEnvVars.StreamId;
				if (!String.IsNullOrEmpty(streamIdEnvVar))
				{
					streamId = new StreamId(streamIdEnvVar);
				}
				else
				{
					throw new AutomationException($"Missing {HordeEnvKeys.StreamId} environment variable; unable to determine current stream.");
				}
			}

			// Get the current commit id
			CommitId? minCommitId = null;
			CommitId maxCommitId;
			if (!String.IsNullOrEmpty(_parameters.MaxCommit))
			{
				maxCommitId = new CommitId(_parameters.MaxCommit);
			}
			else if (!String.IsNullOrEmpty(_parameters.Commit))
			{
				minCommitId = maxCommitId = new CommitId(_parameters.Commit);
			}
			else
			{
				int change = CommandUtils.CurrentHordeChange;
				if (change > 0)
				{
					minCommitId = maxCommitId = CommitId.FromPerforceChange(change);
				}
				else
				{
					throw new AutomationException("Unknown changelist. Please run with -P4 or -Lore.");
				}
			}

			// Other parameters
			ArtifactName? name = null;
			if (!String.IsNullOrEmpty(_parameters.Name))
			{
				name = new ArtifactName(_parameters.Name);
			}

			ArtifactType type = new ArtifactType(_parameters.Type);
			List<string> keys = (_parameters.Keys ?? String.Empty).Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).ToList();

			if (_parameters.ScopeToJobId)
			{
				string? jobIdEnvVar = HordeEnvVars.JobId;
				if (!String.IsNullOrEmpty(jobIdEnvVar))
				{
					keys.Add($"job:{jobIdEnvVar}");
				}
			}

			IHordeClient hordeClient = CommandUtils.ServiceProvider.GetRequiredService<IHordeClient>();

			List<TemplateId> templateIds = [.. (_parameters.TemplateIds ?? String.Empty)
				.Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries)
				.Select(x => new TemplateId(x))];

			// If a job key is not specified, check any template IDs and find matching jobs to retrieve artifacts from.
			GetJobResponse? baseJob = null;
			List<GetJobResponse> candidateJobs = new List<GetJobResponse>();
			if (templateIds.Count > 0 && !keys.Any(x => x.StartsWith("job:", StringComparison.OrdinalIgnoreCase)))
			{
				List<GetJobResponse> jobs = await hordeClient.CreateHttpClient().GetJobsAsync(
					streamId,
					templateIds,
					new List<string> { "id", "change", "state", "templateId" },
					minCommitId,
					maxCommitId,
					includePreflight: _parameters.IncludePreflight);

				candidateJobs = jobs.Where(x => x.State != JobState.Waiting).ToList();
				if (candidateJobs.Count == 0)
				{
					throw new AutomationException($"No job in template IDs '{String.Join(";", templateIds)}' found in '{streamId}' within range {minCommitId}-{maxCommitId}.");
				}
			}

			DirectoryReference outputDir = ResolveDirectory(_parameters.OutputDir);

			// Format the list of search parameters
			List<string> arguments = new List<string>();
			arguments.Add($"Stream: {streamId}");
			if (minCommitId == maxCommitId)
			{
				arguments.Add($"Commit: {maxCommitId}");
			}
			else if (minCommitId != null)
			{
				arguments.Add($"MinCommit: {minCommitId}");
				arguments.Add($"MaxCommit: {maxCommitId}");
			}
			else
			{
				arguments.Add($"MaxCommit: {maxCommitId}");
			}
			if (name != null)
			{
				arguments.Add($"Name: {name}");
			}
			arguments.Add($"Type: {type}");
			if (keys.Count > 0)
			{
				arguments.Add($"Keys: {String.Join(" ", keys.Select(x => $"\"{x}\""))}");
			}

			string argumentsList = String.Join(", ", arguments);
			Logger.LogInformation("Locating artifact ({Arguments})", argumentsList);

			// Find the new artifact
			RefNameNotFoundException? refNotFound = null;
			async Task<(IArtifact? Artifact, int MatchCount)> FindArtifactAsync(List<string> searchKeys)
			{
				IArtifact? found;
				if (_parameters.RequireContentBlock)
				{
					// Skip artifacts that only hold tag manifests (no "block-*" content directory), newest first.
					found = null;
					int candidateCount = 0;
					await foreach (IArtifact candidate in hordeClient.Artifacts.FindAsync(streamId, minCommitId, maxCommitId, name, type, searchKeys))
					{
						DirectoryNode candidateRoot;
						try
						{
							candidateRoot = await ReadContentWithRetryAsync(candidate, Logger, CancellationToken.None);
						}
						catch (RefNameNotFoundException ex)
						{
							// The artifact record exists but its content was never (or not yet) uploaded; try the next match.
							Logger.LogInformation("Skipping artifact {ArtifactId} (commit {Commit}); content is not available: {Message}", candidate.Id, candidate.CommitId, ex.Message);
							refNotFound ??= ex;
							continue;
						}

						candidateCount++;
						if (candidateRoot.Directories.Any(x => ArtifactBlockLayout.IsBlockDirectoryName(x.Name)))
						{
							found = candidate;
							break;
						}

						Logger.LogInformation("Skipping artifact {ArtifactId} (commit {Commit}); no 'block-*' content directory found.", candidate.Id, candidate.CommitId);
					}

					return (found, found == null ? candidateCount : 0);
				}

				found = await hordeClient.Artifacts.FindAsync(streamId, minCommitId, maxCommitId, name, type, searchKeys, 1).FirstOrDefaultAsync();
				return (found, 0);
			}

			IArtifact? artifact;
			int tagOnlyCount = 0;
			if (candidateJobs.Count > 0)
			{
				// Prefer the newest job that actually has the artifact; a job still running may not have published it yet.
				artifact = null;
				foreach (GetJobResponse candidateJob in candidateJobs)
				{
					List<string> jobKeys = [.. keys, $"job:{candidateJob.Id}"];
					IArtifact? jobArtifact;
					int jobTagOnlyCount;
					(jobArtifact, jobTagOnlyCount) = await FindArtifactAsync(jobKeys);
					artifact = jobArtifact;
					tagOnlyCount += jobTagOnlyCount;
					if (artifact != null)
					{
						baseJob = candidateJob;
						break;
					}
					Logger.LogInformation("No artifact from template ID '{Template}' job '{JobId}' (state {State}).", candidateJob.TemplateId, candidateJob.Id, candidateJob.State);
				}

				baseJob ??= candidateJobs[0];
				Logger.LogInformation("Template ID '{Template}' resolved to job '{JobId}'.", baseJob.TemplateId, baseJob.Id);
				keys.Add($"job:{baseJob.Id}");
			}
			else
			{
				(artifact, tagOnlyCount) = await FindArtifactAsync(keys);
			}

			if (artifact == null && refNotFound != null)
			{
				throw refNotFound;
			}

			if (artifact == null && tagOnlyCount > 0)
			{
				throw new AutomationException($"RequireContentBlock is set, but none of the {tagOnlyCount} artifact(s) matching the given criteria contained a 'block-*' content directory (all were tag-only outputs).");
			}

			if (artifact == null)
			{
				string message = "Unable to find any artifact matching given criteria.";

				// If we pull a running job that doesn't have the artifacts available, add the job to the log.
				if (baseJob != null)
				{
					Uri jobUrl = new Uri(hordeClient.ServerUrl, $"job/{baseJob.Id}");
					message += $" Template ID '{baseJob.TemplateId}' resolved to job '{baseJob.Id}' (state {baseJob.State}): {jobUrl}";
				}

				if (_parameters.ErrorIfNotFound)
				{
					throw new AutomationException(message);
				}
				else
				{
					Logger.LogInformation("{Message}", message);
				}
				return;
			}

			Logger.LogInformation("Found artifact {ArtifactId}", artifact.Id);

			// Extract the files
			Stopwatch timer = Stopwatch.StartNew();
			ExtractOptions options = new ExtractOptions { Progress = new ExtractStatsLogger(Logger), FlushOutput = _parameters.FlushOutput ?? !String.Equals(HordeEnvVars.DisableExtractFlush, "1", StringComparison.Ordinal) };

			if (_parameters.PreserveSourceLayout)
			{
				DirectoryNode root = await ReadContentWithRetryAsync(artifact, Logger, CancellationToken.None);
				List<DirectoryEntry> blockDirs = root.Directories
					.Where(x => ArtifactBlockLayout.IsBlockDirectoryName(x.Name))
					.ToList();

				if (blockDirs.Count == 0)
				{
					Logger.LogInformation("PreserveSourceLayout set, but no 'block-*' directory found; extracting artifact as-is.");
					await artifact.Content.ExtractAsync(outputDir.ToDirectoryInfo(), options, Logger, CancellationToken.None);
				}
				else
				{
					foreach (DirectoryEntry blockDir in blockDirs)
					{
						Logger.LogInformation("Stripping wrapper directory '{BlockDir}' into {OutputDir}", blockDir.Name, outputDir);
						await blockDir.Handle.ExtractAsync(outputDir.ToDirectoryInfo(), options, Logger, CancellationToken.None);
					}
				}
			}
			else
			{
				await artifact.Content.ExtractAsync(outputDir.ToDirectoryInfo(), options, Logger, CancellationToken.None);
			}

			Logger.LogInformation("Retrieved artifact {ArtifactId} in {Time:n1}s", artifact.Id, timer.Elapsed.TotalSeconds);
		}

		/// <summary>
		/// Reads an artifact's content root, retrying on transient RefNameNotFoundException from the eventually-consistent ref index.
		/// </summary>
		static async Task<DirectoryNode> ReadContentWithRetryAsync(IArtifact artifact, ILogger logger, CancellationToken cancellationToken)
		{
			const int MaxAttempts = 5;
			AsyncRetryPolicy retryPolicy = Policy
				.Handle<RefNameNotFoundException>()
				.WaitAndRetryAsync(MaxAttempts - 1, attempt => TimeSpan.FromSeconds(attempt), (ex, delay, attempt, context) =>
					logger.LogInformation(ex, "Content ref '{RefName}' for artifact {ArtifactId} not found (attempt {Attempt}/{MaxAttempts}); retrying in {Delay:n0}s.", ((RefNameNotFoundException)ex).Name, artifact.Id, attempt, MaxAttempts, delay.TotalSeconds));

			return await retryPolicy.ExecuteAsync(ct => artifact.Content.ReadBlobAsync(ct).AsTask(), cancellationToken);
		}

		/// <inheritdoc/>
		public override void Write(XmlWriter writer)
			=> Write(writer, _parameters);

		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames()
			=> Enumerable.Empty<string>();

		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames()
			=> Enumerable.Empty<string>();
	}
}
