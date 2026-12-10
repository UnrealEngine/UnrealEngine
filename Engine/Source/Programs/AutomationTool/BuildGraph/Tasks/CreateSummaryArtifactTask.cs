// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;
using EpicGames.Horde.Artifacts;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Streams;

#nullable enable

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a <see cref="CreateSummaryArtifactTask"/>.
	/// Inherits all parameters from <see cref="CreateArtifactTaskParameters"/> and adds report fields.
	/// </summary>
	public class CreateSummaryArtifactTaskParameters : CreateArtifactTaskParameters
	{
		/// <summary>
		/// Where to display the report
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Scope { get; set; } = "Job";

		/// <summary>
		/// Name for the Horde report, shown on the job dashboard. Also used as the base filename
		/// for the .md and .report.json files written to the log folder.
		/// </summary>
		[TaskParameter]
		public string ReportName { get; set; } = null!;

		/// <summary>
		/// Dashboard placement for the report. Defaults to "Summary".
		/// </summary>
		[TaskParameter(Optional = true)]
		public string ReportPlacement { get; set; } = "Summary";

		/// <summary>
		/// Markdown text body for the report. Supports two substitution tokens:
		///   {ArtifactId} — replaced with the uploaded artifact's id.
		///   {HordeUrl}   — replaced with the Horde server base URL (from UE_HORDE_URL env var).
		/// Example: "[View Report]({HordeUrl}/api/v2/artifacts/{ArtifactId}/browse/report.html)"
		/// </summary>
		[TaskParameter]
		public string ReportText { get; set; } = null!;
	}

	/// <summary>
	/// Uploads an artifact to Horde and writes a job-summary report containing a direct link to the artifact.
	/// This task is a thin BuildGraph entrypoint: it parses the XML parameters, then delegates to
	/// <see cref="CommandUtils.CreateSummaryArtifactAsync"/>, which is also callable directly from C# BuildGraph scripts.
	/// </summary>
	[TaskElement("Horde-CreateSummaryArtifact", typeof(CreateSummaryArtifactTaskParameters))]
	public class CreateSummaryArtifactTask : BgTaskImpl
	{
		readonly CreateSummaryArtifactTaskParameters _summaryParameters;
		readonly ArtifactName _name;
		readonly ArtifactType _type;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="parameters">Parameters for this task.</param>
		public CreateSummaryArtifactTask(CreateSummaryArtifactTaskParameters parameters)
		{
			_summaryParameters = parameters;
			_name = new ArtifactName(parameters.Name);
			_type = new ArtifactType(parameters.Type);
		}

		/// <inheritdoc/>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			DirectoryReference baseDir = ResolveDirectory(_summaryParameters.BaseDir);
			List<FileReference> files = ResolveFilespec(baseDir, _summaryParameters.Files, tagNameToFileSet).ToList();

			StreamId? streamId = String.IsNullOrEmpty(_summaryParameters.StreamId) ? null : new StreamId(_summaryParameters.StreamId);
			CommitId? commitId = String.IsNullOrEmpty(_summaryParameters.Commit) ? null : new CommitId(_summaryParameters.Commit);
			List<string> keys = (_summaryParameters.Keys ?? String.Empty).Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).ToList();
			List<string> metadata = (_summaryParameters.Metadata ?? String.Empty).Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries).ToList();

			await CommandUtils.CreateSummaryArtifactAsync(_name, _type, baseDir, files, _summaryParameters.ReportName, _summaryParameters.ReportText, _summaryParameters.Scope, _summaryParameters.ReportPlacement, _summaryParameters.Description, streamId, commitId, keys, metadata, _summaryParameters.Symbols, _summaryParameters.Dedupe);
		}

		/// <inheritdoc/>
		public override void Write(XmlWriter writer) => Write(writer, _summaryParameters);

		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames() => FindTagNamesFromFilespec(_summaryParameters.Files);

		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames() => Enumerable.Empty<string>();
	}
}
