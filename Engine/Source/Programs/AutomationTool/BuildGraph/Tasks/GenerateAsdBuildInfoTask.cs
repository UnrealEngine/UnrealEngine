// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Text.Json;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for generating the shared ASD publication identity before generating or packaging a SODB.
	/// </summary>
	public class GenerateAsdBuildInfoTaskParameters
	{
		/// <summary>Application identity recorded in the SODB metadata.</summary>
		[TaskParameter]
		public string ArtifactId { get; set; }

		/// <summary>Build version recorded in the SODB metadata, never used in the public path.</summary>
		[TaskParameter]
		public string BuildVersion { get; set; }

		/// <summary>Fixed S3 prefix beneath which a cryptographically random directory is generated.</summary>
		[TaskParameter]
		public string UploadRoot { get; set; }

		/// <summary>Output file outside the SODB directory, which generatesodb cleans.</summary>
		[TaskParameter]
		public string OutputFile { get; set; }

		/// <summary>
		/// Optional build info metadata file: a JSON object holding ASD.ManifestPath, the CDN-relative path of the default
		/// manifest (&lt;base&gt;/manifest.json under the base path written to ASD.ini). PostBuild's MetadataJsonFilename
		/// attaches it to the posted build so the store can find the PSDBs, since the random upload path cannot be
		/// derived from the build. Library manifests are fetched by the game, not the store.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string BuildMetadataFile { get; set; }

		/// <summary>
		/// Optional .uproject. When set, this task owns the project's ASD.ini: it writes it when WriteClientConfig is set
		/// and deletes it otherwise. Lets packaging stage the config before SODB generation.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Project { get; set; }

		/// <summary>HTTPS endpoint returning the ordered CDN roots, written into ASD.ini. Required with WriteClientConfig.</summary>
		[TaskParameter(Optional = true)]
		public string DistributionPointsUrl { get; set; }

		/// <summary>Write ASD.ini (needs Project). Set this on builds that publish PSDBs.</summary>
		[TaskParameter(Optional = true)]
		public bool WriteClientConfig { get; set; } = false;

		/// <summary>
		/// Publish per shader library (AsdBuildInfo.PerLibrary). Decided only here: SODB generation, compile, upload and
		/// ASD.ini read it from the build info.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool PerLibrary { get; set; } = false;

		/// <summary>Tag carrying the identity to downstream nodes.</summary>
		[TaskParameter(Optional = true, ValidationType = TaskParameterValidationType.TagList)]
		public string Tag { get; set; }
	}

	/// <summary>
	/// Generates a new random publication path. Run in a separate node so retries of SODB generation,
	/// packaging or publication reuse its saved build product instead of generating another client URL.
	/// </summary>
	[TaskElement("GenerateAsdBuildInfo", typeof(GenerateAsdBuildInfoTaskParameters))]
	public class GenerateAsdBuildInfoTask : BgTaskImpl
	{
		readonly GenerateAsdBuildInfoTaskParameters _parameters;

		/// <summary>Construct the task.</summary>
		public GenerateAsdBuildInfoTask(GenerateAsdBuildInfoTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <inheritdoc/>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			if (_parameters.WriteClientConfig && string.IsNullOrEmpty(_parameters.Project))
			{
				throw new AutomationException("GenerateAsdBuildInfo WriteClientConfig needs Project.");
			}

			AsdBuildInfo buildInfo = AsdBuildInfo.CreateWithRandomUploadPath(_parameters.ArtifactId, _parameters.BuildVersion, _parameters.UploadRoot,
				_parameters.PerLibrary);
			FileReference outputFile = ResolveFile(_parameters.OutputFile);
			DirectoryReference.CreateDirectory(outputFile.Directory);
			await buildInfo.WriteAsync(outputFile);
			List<FileReference> outputFiles = new List<FileReference> { outputFile };

			if (!string.IsNullOrEmpty(_parameters.BuildMetadataFile))
			{
				FileReference metadataFile = ResolveFile(_parameters.BuildMetadataFile);
				DirectoryReference.CreateDirectory(metadataFile.Directory);
				Dictionary<string, string> metadata = new Dictionary<string, string>
				{
					["ASD.ManifestPath"] = AsdToolUtils.GetCdnBasePath(buildInfo.UploadPath) + "/manifest.json",
				};
				await FileReference.WriteAllTextAsync(metadataFile, JsonSerializer.Serialize(metadata));
				outputFiles.Add(metadataFile);
			}

			// ASD.ini is a build product only: it lives outside the SODB directory and must not enter the tag.
			if (!string.IsNullOrEmpty(_parameters.Project))
			{
				FileReference projectFile = ResolveFile(_parameters.Project);
				if (_parameters.WriteClientConfig)
				{
					buildProducts.Add(await AsdToolUtils.WriteClientConfigAsync(projectFile, buildInfo, _parameters.DistributionPointsUrl));
				}
				else
				{
					AsdToolUtils.DeleteClientConfig(projectFile);
				}
			}

			buildProducts.UnionWith(outputFiles);
			foreach (string tagName in FindTagNamesFromList(_parameters.Tag))
			{
				FindOrAddTagSet(tagNameToFileSet, tagName).UnionWith(outputFiles);
			}
		}

		/// <inheritdoc/>
		public override void Write(XmlWriter writer) => Write(writer, _parameters);

		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames() { yield break; }

		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames() => FindTagNamesFromList(_parameters.Tag);
	}
}
