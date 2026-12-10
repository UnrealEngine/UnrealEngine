// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;
using UnrealBuildTool;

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
		/// Explicit ue.projectstore marker for a selected Zen shader cook. When omitted, use the recorded
		/// shader mode in Saved/Cooked/CookPlatform to select Zen libraries or ordinary archives.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string ProjectStore { get; set; }

		/// <summary>
		/// Publication identity from GenerateAsdBuildInfo, copied into the SODB output as ASDBuild.json.
		/// The file must be outside the SODB output directory, which generatesodb cleans.
		/// </summary>
		[TaskParameter]
		public string BuildInfoFile { get; set; }

		/// <summary>
		/// Shader library assignment the pak (IoStore staging, -WriteShaderLibraryAssignment) writes. Required when the build
		/// info is per library (AsdBuildInfo.PerLibrary), and only then: writes one SODB per shader library plus the default
		/// group instead of a single SODB.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string LibraryAssignmentFile { get; set; }

		/// <summary>
		/// Also write partial programs into the SODB.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool AllPartial { get; set; } = false;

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
			FileReference projectFile = ResolveFile(_parameters.Project);
			FileReference buildInfoFile = ResolveFile(_parameters.BuildInfoFile);
			if (buildInfoFile.IsUnderDirectory(AsdToolUtils.GetSodbDir(projectFile)))
			{
				throw new AutomationException("GenerateAsdSodb BuildInfoFile must be outside the SODB output directory, which generatesodb cleans.");
			}
			AsdBuildInfo buildInfo = AsdBuildInfo.Read(buildInfoFile);
			FileReference projectStore = string.IsNullOrEmpty(_parameters.ProjectStore) ? null : ResolveFile(_parameters.ProjectStore);
			if (projectStore == null)
			{
				DirectoryReference cookedDir = DirectoryReference.Combine(projectFile.Directory, "Saved", "Cooked", _parameters.CookPlatform);
				FileReference shaderSettings = FileReference.Combine(cookedDir, projectFile.GetFileNameWithoutAnyExtensions(), "Metadata", "CookedSettings_ShaderLibrary.txt");
				// Marker existence does not identify shader mode: ordinary shaders can also use a Zen package store.
				// Cooks predating shader-mode settings retain the ordinary archive path.
				if (FileReference.Exists(shaderSettings))
				{
					using ConfigHierarchy settings = new ConfigHierarchy(new[] { new ConfigFile(shaderSettings) });
					if (!settings.GetString("ShaderLibraryOutput", "Mode", out string mode)
						|| (mode != "ZenChunks" && mode != "Ordinary" && mode != "Disabled"))
					{
						throw new AutomationException("Invalid shader output mode in {0}.", shaderSettings);
					}
					if (mode == "ZenChunks")
					{
						projectStore = FileReference.Combine(cookedDir, "ue.projectstore");
					}
				}
			}

			AsdGenerateSodbResult result = await AsdToolUtils.GenerateSodbAsync(
				projectFile,
				_parameters.CookPlatform,
				_parameters.ExeFilename,
				buildInfo,
				projectStore: projectStore,
				libraryAssignmentFile: string.IsNullOrEmpty(_parameters.LibraryAssignmentFile) ? null : ResolveFile(_parameters.LibraryAssignmentFile),
				allPartial: _parameters.AllPartial);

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
