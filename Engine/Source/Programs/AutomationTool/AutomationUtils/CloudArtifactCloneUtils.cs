// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using AutomationTool;
using EpicGames.Core;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Streams;
using EpicGames.Horde.Utilities;
using EpicGames.ProjectStore;
using EpicGames.Serialization;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

#nullable enable

namespace AutomationUtils;

/// <summary>
/// Settings for <see cref="CloudArtifactCloneUtils.CloneCloudArtifactAsync"/>: which artifact to copy, how to reach
/// cloud storage, and what to change in the copy.
/// </summary>
public sealed record CloudArtifactCloneOptions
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

	/// <summary>Name of the artifact. Null matches any name.</summary>
	public string? Name { get; init; }

	/// <summary>Build group the artifact must be in. Null matches any group.</summary>
	public string? BuildGroup { get; init; }

	/// <summary>Stream containing the artifact. Null uses the Horde job's stream.</summary>
	public string? StreamId { get; init; }

	/// <summary>Cloud storage host. Null uses the cloud publish host environment variable, then the ini.</summary>
	public string? Host { get; init; }

	/// <summary>Cloud storage namespace. Null uses the cloud publish namespace environment variable, then ini.</summary>
	public string? Namespace { get; init; }

	/// <summary>Access token. Null uses the cloud data cache access token environment variable.</summary>
	public string? AccessToken { get; init; }

	/// <summary>
	/// Explicit http version, such as "http2-only". "None" uses the cloud publish http version environment variable,
	/// or http handshaking when that is not set.
	/// </summary>
	public string HttpVersion { get; init; } = "None";

	/// <summary>Namespace of the new build. Null keeps the namespace of the source build.</summary>
	public string? NewBuildNamespace { get; init; }

	/// <summary>Bucket of the new build. Null keeps the bucket of the source build.</summary>
	public string? NewBuildBucket { get; init; }

	/// <summary>Project name of the new build. Null keeps the source value; update the bucket to match.</summary>
	public string? NewProject { get; init; }

	/// <summary>Platform of the new build. Null keeps the source value; update the bucket to match.</summary>
	public string? NewPlatform { get; init; }

	/// <summary>Branch of the new build. Null keeps the source value; update the bucket to match.</summary>
	public string? NewBranch { get; init; }

	/// <summary>Type of the new build. Null keeps the source value; update the bucket to match.</summary>
	public string? NewType { get; init; }

	/// <summary>Build parts to clone. Null clones all parts, except for a build found by RequiredBuildParts.</summary>
	public IReadOnlyCollection<string>? BuildParts { get; init; }

	/// <summary>Build parts the build's metadata must list, such as a configuration part ("Test"). Picks the build when Name is not set; cloned in addition to BuildParts (the default part when not set).</summary>
	public IReadOnlyCollection<string> RequiredBuildParts { get; init; } = [];

	/// <summary>Name of the artifact to clone with BuildParts only when no build has RequiredBuildParts. Null fails the clone.</summary>
	public string? LegacyName { get; init; }

	/// <summary>Build parts to clone along with RequiredBuildParts when the build has them, such as "metadata". Missing parts are skipped.</summary>
	public IReadOnlyCollection<string> OptionalBuildParts { get; init; } = [];
}

/// <summary>
/// Shared library for copying cloud artifacts.
/// </summary>
public static class CloudArtifactCloneUtils
{
	private static ILogger Logger => Log.Logger;

	/// <summary>
	/// Copies the newest cloud artifact matching the options into a new build. At least one of
	/// <see cref="CloudArtifactCloneOptions.NewBuildNamespace"/> or
	/// <see cref="CloudArtifactCloneOptions.NewBuildBucket"/> must be set. Logs an error and returns without copying
	/// when no project is given.
	/// </summary>
	public static async Task CloneCloudArtifactAsync(CloudArtifactCloneOptions options)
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

		// Figure out the current change and stream id
		StreamId streamId;
		if (!String.IsNullOrEmpty(options.StreamId))
		{
			streamId = new StreamId(options.StreamId);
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

		await cloudStorage.Reconfigure(storageOptions =>
		{
			if (projectPath != null && File.Exists(projectPath.FullName))
			{
				// initialize from the explicitly defined project name property for backwards compatibility reasons, this is usually read by the -ProjectFile argument to UAT
				storageOptions.ReadFromIni(projectPath);
			}
		});

		await cloudStorage.LoginAsync(unattended: true, optionsOverride);

		string? name = null;
		if (!String.IsNullOrEmpty(options.Name))
		{
			name = options.Name;
		}

		if (String.IsNullOrEmpty(options.NewBuildNamespace) && String.IsNullOrEmpty(options.NewBuildBucket))
		{
			throw new AutomationException("You need to specify at least one of NewBuildNamespace or NewBuildBucket to copy a build");
		}

		ArtifactType type = new ArtifactType(options.Type);

		string branch = ICloudStorage.SanitizeBucketValue(streamId.ToString());

		// Queries the platform's builds, matching nameToMatch when it is not null
		CbObject BuildQuery(string? nameToMatch)
		{
			CloudStorageQueryBuilder queryBuilder = new();
			queryBuilder.Equals("platform", ICloudStorage.SanitizeBucketValue(platform));

			if (nameToMatch != null)
			{
				queryBuilder.Equals("name", nameToMatch);
			}

			if (!String.IsNullOrEmpty(options.BuildGroup))
			{
				queryBuilder.Equals("buildgroup", options.BuildGroup);
			}

			queryBuilder.Equals("type", type.ToString());
			return queryBuilder.Done();
		}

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
				matchingBuilds = candidates.Where(build => CloudArtifactBuildParts.HasAll(build.Metadata, options.RequiredBuildParts)).ToList();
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

			if (matchingBuilds.Count != 1)
			{
				Logger.LogWarning("More then one matching artifact given criteria, using the latest build which is {BuildId}", matchingBuilds.First().BuildId);
			}

			foundBuild = matchingBuilds.First();
		}

		IReadOnlyCollection<string>? buildParts = options.BuildParts;
		if (useRequiredBuildParts && !(buildParts?.Contains("*") ?? false))
		{
			// Clones the requested, required and available optional parts of a build found by RequiredBuildParts
			IReadOnlyList<string> foundParts = CloudArtifactBuildParts.Get(foundBuild.Metadata);
			IReadOnlyCollection<string> requestedParts = (buildParts == null || buildParts.Count == 0) ? ["default"] : buildParts;
			List<string> partsToClone = [.. requestedParts, .. options.RequiredBuildParts.Where(part => !requestedParts.Contains(part, StringComparer.OrdinalIgnoreCase))];
			partsToClone.AddRange(options.OptionalBuildParts.Where(part => foundParts.Contains(part, StringComparer.OrdinalIgnoreCase) && !partsToClone.Contains(part, StringComparer.OrdinalIgnoreCase)));
			buildParts = partsToClone;
			Logger.LogInformation("Cloning the build parts {Parts} of {BuildName}", String.Join(", ", partsToClone), foundBuild.Name);
		}

		Logger.LogInformation("Copy artifact {BuildId} from bucket {BucketId}", foundBuild.BuildId, foundBuild.BucketId);
		await cloudStorage.CloneBuildAsync(foundBuild.BucketId, foundBuild.BuildId, new CloudBuildCloneBuildOptions
		{
			NewBuildNamespace = options.NewBuildNamespace,
			NewBuildBucket = options.NewBuildBucket,
			NewProject = options.NewProject,
			NewPlatform = options.NewPlatform,
			NewBranch = options.NewBranch,
			NewType	= options.NewType,
			IncludedBuildParts = buildParts,
			AssumeHttp2 = String.Equals(httpVersion, "http2-only", StringComparison.OrdinalIgnoreCase)
		}, optionsOverride: optionsOverride);
	}
}
