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
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Storage;
using EpicGames.ProjectStore;
using EpicGames.Serialization;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

#nullable enable

namespace AutomationUtils;

/// <summary>
/// Settings for <see cref="CloudArtifactRetrieveUtils.RetrieveCloudArtifactAsync"/>: which artifact to download, how to
/// reach cloud storage, and where and how to download it.
/// </summary>
public sealed record CloudArtifactRetrieveOptions
{
	/// <summary>
	/// The uproject the artifact was created for. Its name is the artifact's project, and when the file exists its
	/// ini files supply the cloud storage settings.
	/// </summary>
	public FileReference? Project { get; init; }

	/// <summary>The artifact type.</summary>
	public required string Type { get; init; }

	/// <summary>The platform the artifact was created for.</summary>
	public required string Platform { get; init; }

	/// <summary>Directory to download the artifact to.</summary>
	public required DirectoryReference OutputDir { get; init; }

	/// <summary>Name of the artifact. Null matches any name.</summary>
	public string? Name { get; init; }

	/// <summary>Build group the artifact must be in. Null matches any group.</summary>
	public string? BuildGroup { get; init; }

	/// <summary>Keys the artifact must have one of. Empty matches any keys.</summary>
	public IReadOnlyList<string> Keys { get; init; } = [];

	/// <summary>Stream containing the artifact. Null uses the branch being built.</summary>
	public string? StreamId { get; init; }

	/// <summary>Depot branch to use in place of the one being built when StreamId is null.</summary>
	public string? BranchOverride { get; init; }

	/// <summary>Only match an artifact with the required commit: Commit, or the synced Perforce change.</summary>
	public bool RequireMatchingCommit { get; init; } = true;

	/// <summary>Commit to match when RequireMatchingCommit is set. Null uses the synced change.</summary>
	public string? Commit { get; init; }

	/// <summary>Use the newest artifact when several match; otherwise several matches is an error.</summary>
	public bool AllowMultipleMatches { get; init; }

	/// <summary>Cloud storage host. Null uses the cloud publish host environment variable, then the ini.</summary>
	public string? Host { get; init; }

	/// <summary>Cloud storage namespace. Null uses the cloud publish namespace environment variable, then ini.</summary>
	public string? Namespace { get; init; }

	/// <summary>Baseline branch. Null uses the ini.</summary>
	public string? BaselineBranch { get; init; }

	/// <summary>Access token. Null uses the cloud data cache access token environment variable.</summary>
	public string? AccessToken { get; init; }

	/// <summary>Fetch the access token in-process instead of requiring the OidcToken executable.</summary>
	public bool FetchAccessTokenInProcess { get; init; }

	/// <summary>Reapply the host, namespace and baseline branch environment variables after reading the ini.</summary>
	public bool ReapplyEnvHostOverride { get; init; }

	/// <summary>
	/// Explicit http version, such as "http2-only". "None" uses the cloud publish http version environment variable,
	/// or http handshaking when that is not set.
	/// </summary>
	public string HttpVersion { get; init; } = "None";

	/// <summary>Use multipart endpoints where useful.</summary>
	public bool AllowMultipart { get; init; }

	/// <summary>Use more zen worker threads. Always on for build machines.</summary>
	public bool BoostWorkers { get; init; }

	/// <summary>Write an Unreal Insights trace of the download to the AutomationTool log folder.</summary>
	public bool EnableTracing { get; init; } = true;

	/// <summary>Patterns, relative to OutputDir, of the files to download. Empty downloads everything.</summary>
	public IReadOnlyList<string> Include { get; init; } = [];

	/// <summary>Patterns, relative to OutputDir, of files not to download.</summary>
	public IReadOnlyList<string> Exclude { get; init; } = [];

	/// <summary>Add to the existing contents of OutputDir instead of clearing it first.</summary>
	public bool Append { get; init; }

	/// <summary>Delete files in OutputDir that are not part of the downloaded content.</summary>
	public bool Clean { get; init; }

	/// <summary>Build parts to download; "*" downloads all of them. Null downloads the default part.</summary>
	public IReadOnlyCollection<string>? BuildParts { get; init; }

	/// <summary>Build parts to download when the build has them, in addition to the build parts defined in the BuildParts variable. Unlike BuildParts, a part listed here that the build does not contain is skipped rather than failing the download.</summary>
	public IReadOnlyCollection<string> OptionalBuildParts { get; init; } = [];

	/// <summary>Build parts the build's metadata must list, such as a configuration part ("Test"). Picks the build when Name is not set; downloaded in addition to BuildParts (the default part when not set).</summary>
	public IReadOnlyCollection<string> RequiredBuildParts { get; init; } = [];

	/// <summary>Name of the artifact to download with BuildParts only when no build has RequiredBuildParts. Null fails the download.</summary>
	public string? LegacyName { get; init; }
}

/// <summary>The build part names CreateCloudArtifact writes into each build's metadata, used to find a build by its parts.</summary>
public static class CloudArtifactBuildParts
{
	/// <summary>Metadata key holding the build's part names.</summary>
	public const string MetadataKey = "buildparts";

	/// <summary>Formats part names for the metadata.</summary>
	public static string Format(IEnumerable<string> partNames) => String.Join(";", partNames);

	/// <summary>The part names in a build's metadata, or empty when it has none.</summary>
	public static IReadOnlyList<string> Get(CbObject metadata)
	{
		string value = metadata.FindIgnoreCase(MetadataKey).AsString();
		return value.Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
	}

	/// <summary>Whether a build's metadata lists every one of the parts.</summary>
	public static bool HasAll(CbObject metadata, IEnumerable<string> partNames)
	{
		IReadOnlyList<string> buildParts = Get(metadata);
		return partNames.All(part => buildParts.Contains(part, StringComparer.OrdinalIgnoreCase));
	}
}

/// <summary>
/// Shared library for downloading cloud artifacts.
/// </summary>
public static class CloudArtifactRetrieveUtils
{
	private static ILogger Logger => Log.Logger;

	/// <summary>
	/// Gets the depot branch that names the buckets of the build's own cloud artifacts.
	/// </summary>
	/// <param name="branchOverride">Depot branch to use in place of the one being built. Null or empty uses the build's own branch.</param>
	/// <returns>The depot path of the branch, or null when the build has none.</returns>
	public static string? GetDepotBranch(string? branchOverride)
	{
		string? branch = branchOverride;
		if (String.IsNullOrEmpty(branch))
		{
			// A Lore branch reports the depot branch it mirrors, whose bucket belongs to that branch's own builds.
			if (CommandUtils.LoreEnabled)
			{
				return null;
			}
			branch = CommandUtils.P4Enabled ? CommandUtils.P4Env.Branch : CommandUtils.GetEnvVar(EnvVarNames.BuildRootP4);
		}
		return branch != null && branch.StartsWith("//", StringComparison.Ordinal) ? branch : null;
	}

	/// <summary>
	/// Finds the cloud artifact matching the options and downloads it. Logs an error and returns without downloading
	/// when no project is given.
	/// </summary>
	public static async Task RetrieveCloudArtifactAsync(CloudArtifactRetrieveOptions options)
	{
		FileReference? projectPath = options.Project;
		string? project = projectPath?.GetFileNameWithoutExtension();
		if (projectPath == null || !File.Exists(projectPath.FullName))
		{
			// if the project is not an uproject that exists we can not scan for inis
			projectPath = null;
			Logger.LogInformation("\'{Project}\' is not a valid file. Not parsing ini files, config needs to be explicitly provided.", project);
		}

		if (project == null)
		{
			Logger.LogError("Project is null and no ProjectFile set for build graph. Unable to determine project for this upload.");
			return;
		}
		string platform = options.Platform;

		ICloudStorage? cloudStorage = CommandUtils.ServiceScope.ServiceProvider.GetService<ICloudStorage>();
		CloudBuildOptionsOverride optionsOverride = new CloudBuildOptionsOverride();

		if (cloudStorage == null)
		{
			// TODO: If this actually happens we could likely initialize cloud storage ourselves
			throw new NotImplementedException("Failed to retrieve ICloudStorage from service provider, unable to continue");
		}

		string branch = ICloudStorage.GetBucketStream(options.StreamId, GetDepotBranch(options.BranchOverride));

		string? cloudHostEnvVar = ZenEnvVars.CloudPublishHost;
		
		if (!String.IsNullOrEmpty(options.Host))
		{
			optionsOverride.OverrideHost = options.Host;
		}
		else if (!String.IsNullOrEmpty(cloudHostEnvVar))
		{
			optionsOverride.OverrideHost = cloudHostEnvVar;
		}

		string? cloudDefaultNamespaceEnv = ZenEnvVars.CloudPublishNamespace;
			
		if (!String.IsNullOrEmpty(options.Namespace))
		{
			optionsOverride.NamespaceId = new NamespaceId(options.Namespace);
		}
		else if (!String.IsNullOrEmpty(cloudDefaultNamespaceEnv))
		{
			optionsOverride.NamespaceId = new NamespaceId(cloudDefaultNamespaceEnv);
		}

		string httpVersion = options.HttpVersion;
		if (String.IsNullOrEmpty(httpVersion) || httpVersion == "None")
		{
			string? httpVersionEnvironmentVariable = ZenEnvVars.CloudPublishHttpVersion;
			if (!String.IsNullOrEmpty(httpVersionEnvironmentVariable))
			{
				httpVersion = httpVersionEnvironmentVariable;
			}
		}

		if (!String.IsNullOrEmpty(options.AccessToken))
		{
			optionsOverride.AccessToken = options.AccessToken;
		}
		else
		{
			string? cloudAccessTokenEnvVar = ZenEnvVars.CloudDataCacheAccessToken;
			if (!String.IsNullOrEmpty(cloudAccessTokenEnvVar))
			{
				optionsOverride.AccessToken = cloudAccessTokenEnvVar;
			}
		}

		// Get the current commit id
		CommitId? requiredCommitId = null;
		if (options.RequireMatchingCommit)
		{
			// the commit needs to match, check the commit option or fallback to P4 in case it has not been specified
			if (!String.IsNullOrEmpty(options.Commit))
			{
				requiredCommitId = new CommitId(options.Commit);
			}
			else
			{
				try
				{
					int change = CommandUtils.CurrentHordeChange;
					if (change > 0)
					{
						requiredCommitId = CommitId.FromPerforceChange(change);
					}
				}
				catch (AutomationException)
				{
					// not an error to run without p4
				}
			}
		}

		await cloudStorage.Reconfigure(storageOptions =>
		{
			if (projectPath != null && File.Exists(projectPath.FullName))
			{
				// initialize from the explicitly defined project name property for backwards compatibility reasons, this is usually read by the -ProjectFile argument to UAT
				storageOptions.ReadFromIni(projectPath);
				if (options.ReapplyEnvHostOverride)
				{
					storageOptions.ReadFromEnv();
				}
			}

			if (!String.IsNullOrEmpty(options.Host))
			{
				storageOptions.Host = options.Host;
			}

			if (!String.IsNullOrEmpty(options.Namespace))
			{
				storageOptions.NamespaceId = options.Namespace;
			}

			if (!String.IsNullOrEmpty(options.BaselineBranch))
			{
				storageOptions.BaselineBranch = options.BaselineBranch;
			}

			if (options.FetchAccessTokenInProcess)
			{
				storageOptions.FetchAccessTokenInProcess = true;
			}
		});

		await cloudStorage.LoginAsync(unattended: true, optionsOverride);

		string? name = null;
		if (!String.IsNullOrEmpty(options.Name))
		{
			name = options.Name;
		}

		ArtifactType type = new ArtifactType(options.Type);
		IReadOnlyList<string> keys = options.Keys;

		// Queries the platform's builds, matching nameToMatch when it is not null
		CbObject BuildQuery(string? nameToMatch)
		{
			CloudStorageQueryBuilder queryBuilder = new();
			queryBuilder.Equals("platform", ICloudStorage.SanitizeBucketValue(platform));

			if (requiredCommitId != null)
			{
				queryBuilder.Equals("commit", requiredCommitId.ToString());
			}

			if (nameToMatch != null)
			{
				queryBuilder.Equals("name", nameToMatch);
			}

			if (!String.IsNullOrEmpty(options.BuildGroup))
			{
				queryBuilder.Equals("buildgroup", options.BuildGroup);
			}

			queryBuilder.Equals("type", type.ToString());

			if (keys.Count > 0)
			{
				queryBuilder.In("keys", keys);
			}
			return queryBuilder.Done();
		}

		DirectoryReference outputDir = options.OutputDir;

		List<FilePattern>? includeFilter = null;
		if (options.Include.Count > 0)
		{
			includeFilter = new List<FilePattern>();

			foreach (string filter in options.Include)
			{
				includeFilter.Add(new FilePattern(outputDir, filter));
			}
		}

		List<FilePattern>? excludeFilter = null;
		if (options.Exclude.Count > 0)
		{
			excludeFilter = new List<FilePattern>();
			foreach (string filter in options.Exclude)
			{
				excludeFilter.Add(new FilePattern(outputDir, filter));
			}
		}

		CbObjectId artifact;
		FindBuildResponse foundBuild;
		bool useRequiredBuildParts = options.RequiredBuildParts.Count > 0;
		
		{
			async Task<List<FindBuildResponse>> FindBuildsAsync(string? nameToMatch, int limit)
			{
				CbObject queryObject = BuildQuery(nameToMatch);
				return await cloudStorage.FindBuildsAsync(project.ToLowerInvariant(), type: type.ToString(), branch: branch, queryObject, searchOptions: new CloudBuildSearchOptions {Limit = limit}, optionsOverride: optionsOverride, cancellationToken: CancellationToken.None).ToListAsync();
			}

			List<FindBuildResponse> matchingBuilds;
			if (useRequiredBuildParts)
			{
				// Keeps the candidates whose metadata lists every required part
				List<FindBuildResponse> candidates = await FindBuildsAsync(name, 100);
				matchingBuilds = [];
				foreach (FindBuildResponse candidate in candidates.Where(build => CloudArtifactBuildParts.HasAll(build.Metadata, options.RequiredBuildParts)))
				{
					// Keep the builds whose contents have the parts
					BuildContents contents = await cloudStorage.ListBuildContentsAsync(candidate.BucketId, candidate.BuildId, ICloudStorage.AllBuildPartsFilter, optionsOverride: optionsOverride);
					if (options.RequiredBuildParts.All(part => contents.Parts.Keys.Contains(part, StringComparer.OrdinalIgnoreCase)))
					{
						matchingBuilds.Add(candidate);
					}
				}
				Logger.LogInformation("{Count} of {CandidateCount} artifacts have the build parts {Parts}: {Builds}", matchingBuilds.Count, candidates.Count, String.Join(", ", options.RequiredBuildParts),
					String.Join(", ", candidates.Select(build => $"{build.Name} [{String.Join(";", CloudArtifactBuildParts.Get(build.Metadata))}]")));
				if (matchingBuilds.Count == 0 && options.LegacyName != null)
				{
					Logger.LogInformation("No artifact has the build parts {Parts}; looking for an older artifact named {LegacyName}", String.Join(", ", options.RequiredBuildParts), options.LegacyName);
					matchingBuilds = await FindBuildsAsync(options.LegacyName, 2);
					useRequiredBuildParts = false;
				}
			}
			else
			{
				matchingBuilds = await FindBuildsAsync(name, 2);
			}

			if (matchingBuilds.Count == 0)
			{
				string partsText = options.RequiredBuildParts.Count > 0 ? $" with the build parts {String.Join(", ", options.RequiredBuildParts)}" : "";
				throw new AutomationException($"Unable to find any artifact{partsText} matching given criteria in namespace {cloudStorage.GetCurrentNamespace(optionsOverride)} for project \"{project}\" and type \"{type}\" using criteria: {BuildQuery(name).ToJson()}");
			}

			if (!options.AllowMultipleMatches && matchingBuilds.Count != 1)
			{
				throw new AutomationException("More then one matching artifact given criteria, set \"AllowMultipleMatches\" option if you want to use the newest matching artifact or refine the search");
			}

			foundBuild = matchingBuilds.First();
			artifact = foundBuild.BuildId;
		}

		FileReference? traceFile = null;
		if (options.EnableTracing)
		{
			// this is automatically uploaded by Horde as it's in the Saved folder
			traceFile = FileReference.Combine(Unreal.RootDirectory, $"Engine/Programs/AutomationTool/Saved/Logs/build-download-{artifact}.utrace");
		}

		IReadOnlyCollection<string>? buildParts = options.BuildParts;
		if (useRequiredBuildParts && !(buildParts?.Contains("*") ?? false))
		{
			IReadOnlyCollection<string> requestedParts = (buildParts == null || buildParts.Count == 0) ? ["default"] : buildParts;
			IReadOnlyList<string> foundParts = CloudArtifactBuildParts.Get(foundBuild.Metadata);
			buildParts = [.. requestedParts, .. foundParts.Where(part => options.RequiredBuildParts.Contains(part, StringComparer.OrdinalIgnoreCase) && !requestedParts.Contains(part, StringComparer.OrdinalIgnoreCase))];
		}
		if (options.OptionalBuildParts.Count > 0 && !(buildParts?.Contains("*") ?? false))
		{
			BuildContents contents = await cloudStorage.ListBuildContentsAsync(foundBuild.BucketId, foundBuild.BuildId, ICloudStorage.AllBuildPartsFilter, optionsOverride: optionsOverride);
			List<string> presentParts = options.OptionalBuildParts.Where(part => contents.Parts.Keys.Any(name => String.Equals(name, part, StringComparison.OrdinalIgnoreCase))).ToList();
			List<string> absentParts = options.OptionalBuildParts.Except(presentParts).ToList();
			Logger.LogInformation("Optional build parts: {Present} present, {Absent} not in this build (or not readable by this caller)", presentParts.Count > 0 ? String.Join(", ", presentParts) : "none", absentParts.Count > 0 ? String.Join(", ", absentParts) : "none");
			if (presentParts.Count > 0)
			{
				buildParts = [.. ((buildParts == null || buildParts.Count == 0) ? ["default"] : buildParts).Concat(presentParts).Distinct(StringComparer.OrdinalIgnoreCase)];
			}
		}

		Logger.LogInformation("Downloading artifact {BuildId} from bucket {BucketId}", foundBuild.BuildId, foundBuild.BucketId);
		await cloudStorage.DownloadBuildAsync(foundBuild.BucketId, foundBuild.BuildId, outputDir, includeFilter, excludeFilter, new CloudBuildDownloadOptions
			{
				AllowMultipart = options.AllowMultipart, 
				AssumeHttp2 = String.Equals(httpVersion, "http2-only", StringComparison.OrdinalIgnoreCase),
				BoostWorkers = CommandUtils.IsBuildMachine || options.BoostWorkers,
				// boost worker memory if boosting workers as well
				BoostWorkerMemory = CommandUtils.IsBuildMachine || options.BoostWorkers,
				TraceFile = traceFile,
				Append = options.Append,
				Clean = options.Clean,
				IncludedBuildParts = buildParts,
		}, optionsOverride: optionsOverride);
	}
}
