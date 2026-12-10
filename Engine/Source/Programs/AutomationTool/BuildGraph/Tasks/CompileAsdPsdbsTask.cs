// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a task that runs ASDTool setupcompilejobs then compilepsdbs.
	/// </summary>
	public class CompileAsdPsdbsTaskParameters
	{
		/// <summary>
		/// Path to the .uproject. All ASD paths are derived from its directory and name.
		/// </summary>
		[TaskParameter]
		public string Project { get; set; }

		/// <summary>
		/// Cook platform the SODB was cooked for, for example Windows or WindowsClient.
		/// </summary>
		[TaskParameter]
		public string CookPlatform { get; set; }

		/// <summary>
		/// Exe filename string the SODB was generated with.
		/// </summary>
		[TaskParameter]
		public string ExeFilename { get; set; }

		/// <summary>
		/// Source build identity recorded in the compiled PSDBs.
		/// </summary>
		[TaskParameter]
		public string BuildVersion { get; set; }

		/// <summary>
		/// Compile profile to run: a name from the central ASDCompileProfiles.json in the AutoSDK, or from ProjectProfileFile.
		/// </summary>
		[TaskParameter]
		public string Profile { get; set; }

		/// <summary>
		/// Optional project compile profile file that adds profile names to the central file. A name defined in both is an error.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string ProjectProfileFile { get; set; }

		/// <summary>
		/// ASD compiler plugin store directory (holds ASDCompilerPlugins.json). Defaults to the AutoSDK copy
		/// under UE_SDKS_ROOT.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string PluginDir { get; set; }

		/// <summary>
		/// Fetch cached PSOs from DDC but never put compiled ones.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool DdcFetchOnly { get; set; } = false;

		/// <summary>
		/// PSDB payload delivery: File or BPT. When empty, ASDTool uses the baseline manifest's delivery, else File.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string PsdbDelivery { get; set; }

		/// <summary>
		/// Shader library assignment the pak (IoStore staging, -WriteShaderLibraryAssignment) writes: the file the SODBs were
		/// generated with. Only for a per-library build: the install-on-demand libraries it lists then publish their PSDB
		/// entries as an install-on-demand container (one blob per shader group) instead of a PSDB file.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string LibraryAssignmentFile { get; set; }

		/// <summary>
		/// Write an Insights trace of the compile.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool EnableAsdTrace { get; set; } = false;

		/// <summary>
		/// Insights trace path. Defaults to ASDTool.utrace in the PSDB directory when EnableAsdTrace is set.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string TraceFile { get; set; }
	}

	/// <summary>
	/// Runs ASDTool setupcompilejobs then compilepsdbs through AsdToolUtils.
	/// </summary>
	[TaskElement("CompileAsdPsdbs", typeof(CompileAsdPsdbsTaskParameters))]
	public class CompileAsdPsdbsTask : BgTaskImpl
	{
		readonly CompileAsdPsdbsTaskParameters _parameters;

		/// <summary>
		/// Construct a CompileAsdPsdbs task.
		/// </summary>
		/// <param name="parameters">Parameters for this task</param>
		public CompileAsdPsdbsTask(CompileAsdPsdbsTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <inheritdoc/>
		public override Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			FileReference projectFile = ResolveFile(_parameters.Project);

			FileReference traceFile = null;
			if (_parameters.EnableAsdTrace)
			{
				traceFile = string.IsNullOrEmpty(_parameters.TraceFile)
					? FileReference.Combine(AsdToolUtils.GetPsdbDir(projectFile), "ASDTool.utrace")
					: ResolveFile(_parameters.TraceFile);
			}

			AsdToolUtils.CompilePsdbs(
				projectFile,
				_parameters.CookPlatform,
				_parameters.ExeFilename,
				_parameters.BuildVersion,
				_parameters.Profile,
				traceFile,
				string.IsNullOrEmpty(_parameters.PluginDir) ? null : ResolveDirectory(_parameters.PluginDir),
				projectProfileFile: string.IsNullOrEmpty(_parameters.ProjectProfileFile) ? null : ResolveFile(_parameters.ProjectProfileFile),
				ddcFetchOnly: _parameters.DdcFetchOnly,
				psdbDelivery: _parameters.PsdbDelivery,
				libraryAssignmentFile: string.IsNullOrEmpty(_parameters.LibraryAssignmentFile) ? null : ResolveFile(_parameters.LibraryAssignmentFile));

			return Task.CompletedTask;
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
			yield break;
		}
	}
}
