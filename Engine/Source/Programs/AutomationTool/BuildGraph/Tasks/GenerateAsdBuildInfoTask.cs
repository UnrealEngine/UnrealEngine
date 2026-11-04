// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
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
			AsdBuildInfo buildInfo = AsdBuildInfo.CreateWithRandomUploadPath(_parameters.ArtifactId, _parameters.BuildVersion, _parameters.UploadRoot);
			FileReference outputFile = ResolveFile(_parameters.OutputFile);
			DirectoryReference.CreateDirectory(outputFile.Directory);
			await buildInfo.WriteAsync(outputFile);
			buildProducts.Add(outputFile);
			foreach (string tagName in FindTagNamesFromList(_parameters.Tag))
			{
				FindOrAddTagSet(tagNameToFileSet, tagName).Add(outputFile);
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
