// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/// Parameters for a <see cref="CloneCloudArtifactTask"/>.
	/// </summary>
	public class CloneCloudArtifactTaskParameters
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
		/// Name of the artifact
		/// </summary>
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
		/// The access token to use
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? AccessToken { get; set; }

		/// <summary>
		/// Set the explicit http version to use. None to use http handshaking.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string HttpVersion { get; set; } = "None";

		/// <summary>
		/// The namespace that the new build should be, optional - will use the same namespace as the build is in if omitted
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? NewBuildNamespace { get; set; }

		/// <summary>
		/// The bucket used by the new build, optional - will use the same bucket as the build is in if omitted
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? NewBuildBucket { get; set; }

		/// <summary>
		/// The project name used by the build, retains the value of the old build if not specified. Note that you need to also update the bucket explicitly to match your conventions.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? NewProject { get; set; }

		/// <summary>
		/// The platform used by the build, retains the value of the old build if not specified. Note that you need to also update the bucket explicitly to match your conventions.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? NewPlatform { get; set; }

		/// <summary>
		/// The branch name used by the build, retains the value of the old build if not specified. Note that you need to also update the bucket explicitly to match your conventions.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? NewBranch { get; set; }

		/// <summary>
		/// The type used by the build, retains the value of the old build if not specified. Note that you need to also update the bucket explicitly to match your conventions.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? NewType { get; set; }

		/// <summary>Optional semicolon separated list of build parts to clone. If omitted, all parts are cloned (only the default part for an artifact found by RequiredBuildParts).</summary>
		[TaskParameter(Optional = true)]
		public string? BuildParts { get; set; }

		/// <summary>Optional semicolon separated list of build parts the artifact's metadata must list, such as a configuration part ("Test"). Picks the artifact when Name is not set; cloned along with BuildParts.</summary>
		[TaskParameter(Optional = true)]
		public string? RequiredBuildParts { get; set; }

		/// <summary>Name of the artifact to clone, with BuildParts only, when none has RequiredBuildParts.</summary>
		[TaskParameter(Optional = true)]
		public string? LegacyName { get; set; }

		/// <summary>Optional semicolon separated list of build parts to clone along with RequiredBuildParts when the artifact has them, such as "metadata".</summary>
		[TaskParameter(Optional = true)]
		public string? OptionalBuildParts { get; set; }
	}

	/// <summary>
	/// Copies an artifact from Cloud DDC into a new artifact
	/// </summary>
	[TaskElement("CloneCloudArtifact", typeof(CloneCloudArtifactTaskParameters))]
	public class CloneCloudArtifactTask : BgTaskImpl
	{
		private readonly CloneCloudArtifactTaskParameters _parameters;

		/// <summary>
		/// Parameters for the task.
		/// </summary>
		protected CloneCloudArtifactTaskParameters Parameters => _parameters;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="parameters">Parameters for this task.</param>
		public CloneCloudArtifactTask(CloneCloudArtifactTaskParameters parameters)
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

			await CloudArtifactCloneUtils.CloneCloudArtifactAsync(new CloudArtifactCloneOptions
			{
				Project = _parameters.Project != null ? _parameters.Project : defaultProjectFile,
				Type = _parameters.Type,
				Platform = _parameters.Platform,
				Name = _parameters.Name,
				BuildGroup = _parameters.BuildGroup,
				StreamId = _parameters.StreamId,
				BranchOverride = job.OwnerCommand?.ParseParamValue("Branch"),
				Host = _parameters.Host,
				Namespace = _parameters.Namespace,
				AccessToken = _parameters.AccessToken,
				HttpVersion = _parameters.HttpVersion,
				NewBuildNamespace = _parameters.NewBuildNamespace,
				NewBuildBucket = _parameters.NewBuildBucket,
				NewProject = _parameters.NewProject,
				NewPlatform = _parameters.NewPlatform,
				NewBranch = _parameters.NewBranch,
				NewType = _parameters.NewType,
				BuildParts = _parameters.BuildParts != null ? SplitDelimitedList(_parameters.BuildParts) : null,
				RequiredBuildParts = SplitDelimitedList(_parameters.RequiredBuildParts ?? string.Empty),
				LegacyName = string.IsNullOrEmpty(_parameters.LegacyName) ? null : _parameters.LegacyName,
				OptionalBuildParts = SplitDelimitedList(_parameters.OptionalBuildParts ?? string.Empty),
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
