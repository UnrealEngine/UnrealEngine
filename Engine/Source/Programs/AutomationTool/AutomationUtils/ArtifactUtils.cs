// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Symbols;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

#nullable enable

namespace AutomationTool;

/// <summary>
/// Shared library for uploading artifacts to Horde, optionally with a linked summary report. Callable directly from
/// C# BuildGraph scripts, as well as from the BuildGraph &lt;CreateArtifact&gt; and &lt;Horde-CreateSummaryArtifact&gt; tasks.
/// </summary>
public partial class CommandUtils
{
	/// <summary>
	/// Uploads a set of files to Horde as a new artifact.
	/// </summary>
	/// <param name="name">Name of the artifact</param>
	/// <param name="type">The artifact type. Determines the permissions and expiration policy for the artifact.</param>
	/// <param name="baseDir">Base path for the uploaded files. All files must be under this directory, and are stored in the artifact relative to it.</param>
	/// <param name="files">Files to include in the artifact</param>
	/// <param name="description">Description for the artifact. Will be shown through the Horde dashboard.</param>
	/// <param name="streamId">Stream containing the artifact. Defaults to the stream of the current Horde job.</param>
	/// <param name="commitId">Commit for the uploaded artifact. Defaults to the current changelist (requires running with -P4).</param>
	/// <param name="keys">Queryable keys for the artifact. Keys identifying the current Horde job and step are added automatically.</param>
	/// <param name="metadata">Other metadata for the artifact</param>
	/// <param name="symbols">Whether to add aliases for symbol files</param>
	/// <param name="dedupe">Whether to reuse blobs from the previous artifact with the same name and type in the stream</param>
	/// <param name="hordeClient">Horde client to upload with. Defaults to the ambient client from <see cref="ServiceProvider"/>.</param>
	/// <param name="cancellationToken">Cancellation token for the operation</param>
	/// <returns>The completed artifact</returns>
	public static async Task<IArtifact> CreateArtifactAsync(ArtifactName name, ArtifactType type, DirectoryReference baseDir, IEnumerable<FileReference> files, string? description = null, StreamId? streamId = null, CommitId? commitId = null, IEnumerable<string>? keys = null, IEnumerable<string>? metadata = null, bool symbols = false, bool dedupe = false, IHordeClient? hordeClient = null, CancellationToken cancellationToken = default)
	{
		List<string> artifactKeys = keys?.ToList() ?? new List<string>();
		List<string> artifactMetadata = metadata?.ToList() ?? new List<string>();

		// Add keys for the job that's executing
		string? jobId = HordeEnvVars.JobId;
		if (!String.IsNullOrEmpty(jobId))
		{
			artifactKeys.Add($"job:{jobId}");

			string? stepId = HordeEnvVars.StepId;
			if (!String.IsNullOrEmpty(stepId))
			{
				artifactKeys.Add($"job:{jobId}/step:{stepId}");
			}
		}

		// Figure out the current change and stream id
		if (streamId == null)
		{
			string? streamIdEnvVar = HordeEnvVars.StreamId;
			if (String.IsNullOrEmpty(streamIdEnvVar))
			{
				throw new AutomationException($"Missing {HordeEnvKeys.StreamId} environment variable; unable to determine current stream.");
			}
			streamId = new StreamId(streamIdEnvVar);
		}

		if (commitId == null)
		{
			int change = CurrentHordeChange;
			if (change <= 0)
			{
				throw new AutomationException("Unknown changelist. Please run with -P4 or -Lore.");
			}
			commitId = CommitId.FromPerforceChange(change);
		}

		// Validate the files to include
		List<FileReference> fileList = files.ToList();

		bool validFiles = true;
		foreach (FileReference file in fileList)
		{
			if (!file.IsUnderDirectory(baseDir))
			{
				Logger.LogError("Artifact file {File} is not under {BaseDir}", file, baseDir);
				validFiles = false;
			}
		}

		if (!validFiles)
		{
			throw new AutomationException($"Unable to create artifact {name} with given file list.");
		}

		// Find the total file size
		long totalSize = fileList.Sum(x => x.ToFileInfo().Length);

		// Create the new artifact
		hordeClient ??= ServiceProvider.GetRequiredService<IHordeClient>();
		IArtifactBuilder artifact = await hordeClient.Artifacts.CreateAsync(name, type, description, streamId.Value, commitId, artifactKeys, artifactMetadata, cancellationToken);
		Logger.LogInformation("Creating artifact {ArtifactId} '{ArtifactName}' ({ArtifactType}) from {NumFiles} files ({TotalSize:n1}mb). Namespace: {NamespaceId}, ref {RefName} ({Link})", artifact.Id, name, type, fileList.Count, totalSize / (1024.0 * 1024.0), artifact.NamespaceId, artifact.RefName, new Uri(hordeClient.ServerUrl, $"/api/v1/storage/{artifact.NamespaceId}/refs/{artifact.RefName}").ToString());

		// Upload the files
		Stopwatch timer = Stopwatch.StartNew();

		IHashedBlobRef<DirectoryNode> rootRef;
		await using (IBlobWriter blobWriter = artifact.CreateBlobWriter())
		{
			if (dedupe)
			{
				await using DedupeBlobWriter dedupeWriter = new DedupeBlobWriter(blobWriter);
				try
				{
					IArtifact? prevArtifact = await hordeClient.Artifacts.FindAsync(streamId, maxCommitId: commitId, name: name, type: type, cancellationToken: cancellationToken).FirstOrDefaultAsync(x => x.CommitId != commitId, cancellationToken);
					if (prevArtifact == null)
					{
						Logger.LogInformation("Could not find a previous artifact; dedupe will be disabled");
					}
					else if (prevArtifact.NamespaceId != artifact.NamespaceId)
					{
						Logger.LogInformation("Previous artifact {ArtifactId} is from namespace {PrevNamespaceId}, not {NamespaceId}. Will disable dedupe.", artifact.Id, prevArtifact.NamespaceId, artifact.NamespaceId);
					}
					else
					{
						Logger.LogInformation("Caching blobs from previous artifact ({ArtifactId})", prevArtifact.Id);
						await dedupeWriter.AddToCacheAsync(prevArtifact.Content, cancellationToken);
					}
				}
				catch (RefNameNotFoundException ex)
				{
					Logger.LogInformation(ex, "Unable to read ref for previous artifact ({RefName}).", ex.Name);
				}
				catch (Exception ex) when (ex is not OperationCanceledException)
				{
					Logger.LogInformation(ex, "Unable to read previous artifact: {Message}", ex.Message);
				}

				rootRef = await dedupeWriter.AddFilesAsync(baseDir, fileList, cancellationToken: cancellationToken);

				StorageStats stats = dedupeWriter.GetStats();
				Logger.LogInformation("Stats:");
				stats.Print(Logger);
			}
			else
			{
				rootRef = await blobWriter.AddFilesAsync(baseDir, fileList, cancellationToken: cancellationToken);
			}
		}
		double uploadTimeSecs = timer.Elapsed.TotalSeconds;

		// Tag any uploaded symbols
		if (symbols)
		{
			// Find all the hashes
			ConcurrentBag<(IBlobRef Blob, string Alias)> aliases = new ConcurrentBag<(IBlobRef Blob, string Alias)>();
			await Parallel.ForEachAsync(fileList, cancellationToken, (file, token) => ComputeArtifactSymbolAliasAsync(baseDir, file, rootRef, aliases, token));

			// Add them to the artifact
			foreach ((IBlobRef blob, string alias) in aliases)
			{
				await artifact.AddAliasAsync(alias, blob, cancellationToken: cancellationToken);
			}
		}

		// Finalize the artifact
		IArtifact completedArtifact = await artifact.CompleteAsync(rootRef, cancellationToken);
		Logger.LogInformation("Uploaded artifact {ArtifactId} in {Time:n1}s ({Rate:n1}mb/s, {RateMbps:n1}mbps)", artifact.Id, timer.Elapsed.TotalSeconds, totalSize / (uploadTimeSecs * 1024.0 * 1024.0), (totalSize * 8.0) / (uploadTimeSecs * 1024.0 * 1024.0));
		return completedArtifact;
	}

	/// <summary>
	/// Uploads a set of files to Horde as a new artifact, then creates a Horde report (for example, on the job summary)
	/// whose text can link to the uploaded artifact.
	/// </summary>
	/// <param name="name">Name of the artifact</param>
	/// <param name="type">The artifact type. Determines the permissions and expiration policy for the artifact.</param>
	/// <param name="baseDir">Base path for the uploaded files. All files must be under this directory, and are stored in the artifact relative to it.</param>
	/// <param name="files">Files to include in the artifact</param>
	/// <param name="reportName">Name for the Horde report, shown on the job dashboard. Also used as the base filename for the report files.</param>
	/// <param name="reportText">
	/// Markdown text for the report. Supports two substitution tokens:
	///   {ArtifactId} - replaced with the uploaded artifact's id.
	///   {HordeUrl}   - replaced with the Horde server base URL (from the UE_HORDE_URL environment variable), without a trailing slash.
	/// Example: "[View Report]({HordeUrl}/api/v2/artifacts/{ArtifactId}/browse/report.html)"
	/// </param>
	/// <param name="reportScope">Where to display the report</param>
	/// <param name="reportPlacement">Dashboard placement for the report</param>
	/// <param name="description">Description for the artifact. Will be shown through the Horde dashboard.</param>
	/// <param name="streamId">Stream containing the artifact. Defaults to the stream of the current Horde job.</param>
	/// <param name="commitId">Commit for the uploaded artifact. Defaults to the current changelist (requires running with -P4).</param>
	/// <param name="keys">Queryable keys for the artifact. Keys identifying the current Horde job and step are added automatically.</param>
	/// <param name="metadata">Other metadata for the artifact</param>
	/// <param name="symbols">Whether to add aliases for symbol files</param>
	/// <param name="dedupe">Whether to reuse blobs from the previous artifact with the same name and type in the stream</param>
	/// <param name="hordeClient">Horde client to upload with. Defaults to the ambient client from <see cref="ServiceProvider"/>.</param>
	/// <param name="reportDir">Directory to write the report files to. Defaults to the log folder, where Horde picks them up.</param>
	/// <param name="cancellationToken">Cancellation token for the operation</param>
	/// <returns>The completed artifact</returns>
	public static async Task<IArtifact> CreateSummaryArtifactAsync(ArtifactName name, ArtifactType type, DirectoryReference baseDir, IEnumerable<FileReference> files, string reportName, string reportText, string reportScope = "Job", string reportPlacement = "Summary", string? description = null, StreamId? streamId = null, CommitId? commitId = null, IEnumerable<string>? keys = null, IEnumerable<string>? metadata = null, bool symbols = false, bool dedupe = false, IHordeClient? hordeClient = null, DirectoryReference? reportDir = null, CancellationToken cancellationToken = default)
	{
		IArtifact artifact = await CreateArtifactAsync(name, type, baseDir, files, description, streamId, commitId, keys, metadata, symbols, dedupe, hordeClient, cancellationToken);

		// Substitute tokens in the caller-supplied report text.
		string hordeUrl = (HordeEnvVars.HordeUrl?.ToString() ?? "").TrimEnd('/');
		string text = reportText
			.Replace("{ArtifactId}", artifact.Id.ToString(), StringComparison.Ordinal)
			.Replace("{HordeUrl}", hordeUrl, StringComparison.Ordinal);

		await CreateHordeReportAsync(reportName, reportScope, reportPlacement, text, reportDir, cancellationToken);

		Logger.LogInformation("Written summary report '{Name}' for artifact {ArtifactId}", reportName, artifact.Id);
		return artifact;
	}

	static async ValueTask ComputeArtifactSymbolAliasAsync(DirectoryReference baseDir, FileReference file, IBlobRef<DirectoryNode> rootRef, ConcurrentBag<(IBlobRef, string)> aliases, CancellationToken cancellationToken)
	{
		string? hash = await SymStore.GetHashAsync(file, Logger, cancellationToken);
		if (hash != null)
		{
			string path = file.MakeRelativeTo(baseDir);

			FileEntry? fileEntry = await FindArtifactFileAsync(rootRef, path, cancellationToken);
			if (fileEntry == null)
			{
				Logger.LogWarning("Unable to find file {Path} in uploaded data.", path);
			}
			else
			{
				string fileName = file.GetFileName().ToUpperInvariant();
				string alias = $"sym:{fileName}/{hash}/{fileName}";
				Logger.LogInformation("Adding symbol alias: {Alias}", alias);
				aliases.Add((fileEntry.Target, alias));
			}
		}
	}

	static async Task<FileEntry?> FindArtifactFileAsync(IBlobRef<DirectoryNode> rootDir, string path, CancellationToken cancellationToken)
	{
		string[] fragments = path.Split('/', '\\');
		if (fragments.Length == 0)
		{
			return null;
		}

		IBlobRef<DirectoryNode> directoryRef = rootDir;
		for (int idx = 0; ; idx++)
		{
			DirectoryNode directory = await directoryRef.ReadBlobAsync(cancellationToken);
			if (idx + 1 < fragments.Length)
			{
				if (directory.TryGetDirectoryEntry(fragments[idx], out DirectoryEntry? directoryEntry))
				{
					directoryRef = directoryEntry.Handle;
				}
				else
				{
					return null;
				}
			}
			else
			{
				if (directory.TryGetFileEntry(fragments[idx], out FileEntry? fileEntry))
				{
					return fileEntry;
				}
				else
				{
					return null;
				}
			}
		}
	}
}
