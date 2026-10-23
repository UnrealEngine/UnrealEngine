// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a task that runs ASDTool generatesodb and writes the files it produces.
	/// </summary>
	public class GenerateAsdSodbTaskParameters
	{
		/// <summary>
		/// Path to the .uproject. All ASD paths are derived from its directory and name.
		/// </summary>
		[TaskParameter]
		public string Project { get; set; }

		/// <summary>
		/// Cook platform whose cooked output feeds the SODB, for example Windows or WindowsClient.
		/// </summary>
		[TaskParameter]
		public string CookPlatform { get; set; }

		/// <summary>
		/// Exe filename string baked into the SODB.
		/// </summary>
		[TaskParameter]
		public string ExeFilename { get; set; }

		/// <summary>
		/// Optional CDN-relative manifest path for callers that do not derive it from UploadPath.
		/// If both this and UploadPath are supplied when required, they must identify the same manifest.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string ManifestPath { get; set; }

		/// <summary>
		/// HTTPS endpoint returning the ordered CDN roots, written into ASD.ini. Required when a manifest path is generated.
		/// See DownloadPSDBManifest in ASDPSDBDownload.h for the response format.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string DistributionPointsUrl { get; set; }

		/// <summary>
		/// Require a manifest path, deriving it from UploadPath when available. Set this on builds that
		/// publish, where a missing path would otherwise ship a build with no manifest and no warning.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool RequireManifestPath { get; set; } = false;

		/// <summary>
		/// Project identity written into ASDBuild.json (schemaVersion 1).
		/// </summary>
		[TaskParameter(Optional = true)]
		public string ArtifactId { get; set; }

		/// <summary>
		/// Build version written into ASDBuild.json.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string BuildVersion { get; set; }

		/// <summary>
		/// S3 key prefix written into ASDBuild.json as uploadPath.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string UploadPath { get; set; }

		/// <summary>
		/// Tag to apply to the files produced by this task.
		/// </summary>
		[TaskParameter(Optional = true, ValidationType = TaskParameterValidationType.TagList)]
		public string Tag { get; set; }
	}

	/// <summary>
	/// Runs ASDTool generatesodb through AsdToolUtils.
	/// </summary>
	[TaskElement("GenerateAsdSodb", typeof(GenerateAsdSodbTaskParameters))]
	public class GenerateAsdSodbTask : BgTaskImpl
	{
		readonly GenerateAsdSodbTaskParameters _parameters;

		/// <summary>
		/// Construct a GenerateAsdSodb task.
		/// </summary>
		/// <param name="parameters">Parameters for this task</param>
		public GenerateAsdSodbTask(GenerateAsdSodbTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <inheritdoc/>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			string manifestPath = _parameters.ManifestPath;
			if (_parameters.RequireManifestPath)
			{
				if (!string.IsNullOrEmpty(_parameters.UploadPath))
				{
					string derivedManifestPath = AsdToolUtils.GetCdnManifestPath(_parameters.UploadPath);
					if (!string.IsNullOrEmpty(manifestPath) && manifestPath != derivedManifestPath)
					{
						throw new AutomationException("GenerateAsdSodb ManifestPath must match the path derived from UploadPath.");
					}
					manifestPath = derivedManifestPath;
				}

				if (string.IsNullOrEmpty(manifestPath))
				{
					throw new AutomationException("GenerateAsdSodb requires an UploadPath or ManifestPath when RequireManifestPath is set. Check the ASD delivery settings for this branch.");
				}
			}

			AsdGenerateSodbResult result = await AsdToolUtils.GenerateSodbAsync(
				ResolveFile(_parameters.Project),
				_parameters.CookPlatform,
				_parameters.ExeFilename,
				manifestPath,
				_parameters.DistributionPointsUrl,
				_parameters.ArtifactId,
				_parameters.BuildVersion,
				_parameters.UploadPath);

			if (result.IniFile != null)
			{
				buildProducts.Add(result.IniFile);
			}

			foreach (string tagName in FindTagNamesFromList(_parameters.Tag))
			{
				FindOrAddTagSet(tagNameToFileSet, tagName).UnionWith(result.OutputFiles);
			}
			buildProducts.UnionWith(result.OutputFiles);
		}

		/// <inheritdoc/>
		public override void Write(XmlWriter writer)
		{
			Write(writer, _parameters);
		}

		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			yield break;
		}

		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames()
		{
			return FindTagNamesFromList(_parameters.Tag);
		}
	}
}
