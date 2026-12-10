// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using System.Xml;
using AutomationUtils;
using EpicGames.Core;

#nullable enable

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a <see cref="RetrieveCloudArtifactTask"/>.
	/// </summary>
	public class RetrieveCloudArtifactTaskParameters
	{
		/// <summary>
		/// Stream containing the artifact
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? StreamId { get; set; } = null!;

		/// <summary>
		/// Change number for the artifact
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Commit { get; set; }

		/// <summary>
		/// Requires that the current synced commit is the same as the artifacts commit
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool? RequireMatchingCommit { get; set; }

		/// <summary>Name of the artifact. Optional when RequiredBuildParts picks the artifact.</summary>
		[TaskParameter(Optional = true)]
		public string Name { get; set; } = null!;

		/// <summary>
		/// Optional filter to require the artifact to be in build group
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? BuildGroup { get; set; } = null!;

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
		/// Output directory for 
		/// </summary>
		[TaskParameter]
		public string? OutputDir { get; set; }

		/// <summary>
		/// The platform the artifact is created for
		/// </summary>
		[TaskParameter]
		public string Platform { get; set; } = null!;

		/// <summary>
		/// The path to the uproject this artifact is created for, this is optional if UAT is run with the -project option
		/// </summary>
		[TaskParameter(Optional = true)]
		public FileReference? Project { get; set; } = null!;

		/// <summary>
		/// Optional override for the hostname to use to connect to cloud storage
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Host { get; set; }

		/// <summary>
		/// Optional override for the namespace to use, can also be set via environment variables and is defaulted from the BuildNamespace in the StorageServers ini
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Namespace { get; set; }

		/// <summary>
		/// Optional override for the baseline branch to use, defaulted from the StorageServers ini
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? BaselineBranch { get; set; }

		/// <summary>
		/// The access token to use
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? AccessToken { get; set; }

		/// <summary>
		/// Fetch the access token in-process instead of requiring the OidcToken executable
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool FetchAccessTokenInProcess { get; set; } = false;

		/// <summary>
		/// Opt-in: reapply Host/Namespace/BaselineBranch env var overrides after reading the project ini
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool ReapplyEnvHostOverride { get; set; } = false;

		/// <summary>
		/// Set this to use the latest match if multiple artifacts are possible matches
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool AllowMultipleMatches { get; set; } = false;

		/// <summary>
		/// Enable to use multipart endpoints if valuable
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool AllowMultipart { get; set; } = false;

		/// <summary>
		/// Set the explicit http version to use. None to use http handshaking.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string HttpVersion { get; set; } = "None";

		/// <summary>
		/// Increase the number of worker threads used by zen, may cause machine to be less responsive but will generally improve download times
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool BoostWorkers { get; set; } = false;

		/// <summary>
		/// Enable to create an Unreal Insights trace of the download process
		/// </summary>
		public bool EnableTracing { get; set; } = true;

		/// <summary>
		/// Optional pattern(s) to download from the artifact, if omitted the entire artifact is downloaded
		/// </summary>
		[TaskParameter(Optional = true, ValidationType = TaskParameterValidationType.FileSpec)]
		public string? Include { get; set; } = null;

		/// <summary>
		/// Optional pattern(s) to exclude from the copy for example, Engine/NoCopy*.txt)
		/// </summary>
		[TaskParameter(Optional = true, ValidationType = TaskParameterValidationType.FileSpec)]
		public string? Exclude { get; set; } = null;

		/// <summary>
		/// Whether to append downloads to an existing directory (true) or to clear the directory before download (false)
		/// Set this to true if you want to download an artifact to a directory, then download an additional artifact from another without wiping state between
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool Append { get; set; } = false;

		/// <summary>
		/// Delete all data in target folder that is not part of the downloaded content
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool Clean { get; set; } = false;

		/// <summary>
		/// Optional semicolon separated list of build parts to download, if not specified only the default part is downloaded. Use * to download everything.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? BuildParts { get; set; } = null;

		/// <summary>
		/// Optional semicolon separated list of build parts to download when the build has them, in addition to the build parts defined in the BuildParts parameter. Unlike BuildParts, a part listed here that the build does not contain is skipped rather than failing the download.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? OptionalBuildParts { get; set; } = null;

		/// <summary>Optional semicolon separated list of build parts the artifact's metadata must list, such as a configuration part ("Test"). Picks the artifact when Name is not set; downloaded along with BuildParts.</summary>
		[TaskParameter(Optional = true)]
		public string? RequiredBuildParts { get; set; } = null;

		/// <summary>Name of the artifact to download, with BuildParts only, when none has RequiredBuildParts.</summary>
		[TaskParameter(Optional = true)]
		public string? LegacyName { get; set; } = null;
	}

	/// <summary>
	/// Retrieves an artifact from Cloud DDC
	/// </summary>
	[TaskElement("RetrieveCloudArtifact", typeof(RetrieveCloudArtifactTaskParameters))]
	public class RetrieveCloudArtifactTask : BgTaskImpl
	{
		readonly RetrieveCloudArtifactTaskParameters _parameters;

		/// <summary>
		/// Parameters for the task.
		/// </summary>
		protected RetrieveCloudArtifactTaskParameters Parameters => _parameters;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="parameters">Parameters for this task.</param>
		public RetrieveCloudArtifactTask(RetrieveCloudArtifactTaskParameters parameters)
			=> _parameters = parameters;

		/// <summary>
		/// ExecuteAsync the task.
		/// </summary>
		/// <param name="job">Information about the current job.</param>
		/// <param name="buildProducts">Set of build products produced by this node.</param>
		/// <param name="tagNameToFileSet">Mapping from tag names to the set of files they include.</param>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			string? defaultProject = job.OwnerCommand?.ParseParamValue("Project");
			FileReference? defaultProjectFile = null;
			if (defaultProject != null && File.Exists(defaultProject))
			{
				defaultProjectFile = new FileReference(defaultProject);
			}

			StringSplitOptions keySplitOptions = StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries;
			await CloudArtifactRetrieveUtils.RetrieveCloudArtifactAsync(new CloudArtifactRetrieveOptions
			{
				Project = _parameters.Project != null ? _parameters.Project : defaultProjectFile,
				Type = _parameters.Type,
				Platform = _parameters.Platform,
				OutputDir = ResolveDirectory(_parameters.OutputDir),
				Name = _parameters.Name,
				BuildGroup = _parameters.BuildGroup,
				Keys = (_parameters.Keys ?? String.Empty).Split(';', keySplitOptions).ToList(),
				StreamId = _parameters.StreamId,
				BranchOverride = job.OwnerCommand?.ParseParamValue("Branch"),
				RequireMatchingCommit = _parameters.RequireMatchingCommit.GetValueOrDefault(true),
				Commit = _parameters.Commit,
				AllowMultipleMatches = _parameters.AllowMultipleMatches,
				Host = _parameters.Host,
				Namespace = _parameters.Namespace,
				BaselineBranch = _parameters.BaselineBranch,
				AccessToken = _parameters.AccessToken,
				FetchAccessTokenInProcess = _parameters.FetchAccessTokenInProcess,
				ReapplyEnvHostOverride = _parameters.ReapplyEnvHostOverride,
				HttpVersion = _parameters.HttpVersion,
				AllowMultipart = _parameters.AllowMultipart,
				BoostWorkers = _parameters.BoostWorkers,
				EnableTracing = _parameters.EnableTracing,
				Include = SplitDelimitedList(_parameters.Include ?? String.Empty),
				Exclude = SplitDelimitedList(_parameters.Exclude ?? String.Empty),
				Append = _parameters.Append,
				Clean = _parameters.Clean,
				BuildParts = _parameters.BuildParts != null ? SplitDelimitedList(_parameters.BuildParts) : null,
				OptionalBuildParts = SplitDelimitedList(_parameters.OptionalBuildParts ?? String.Empty),
				RequiredBuildParts = SplitDelimitedList(_parameters.RequiredBuildParts ?? String.Empty),
				LegacyName = String.IsNullOrEmpty(_parameters.LegacyName) ? null : _parameters.LegacyName,
			});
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
