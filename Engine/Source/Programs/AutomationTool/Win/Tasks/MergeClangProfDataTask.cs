// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using AutomationTool.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.Versioning;
using System.Text;
using System.Threading.Tasks;
using System.Xml;
using UnrealBuildBase;
using UnrealBuildTool;

namespace Win.Automation
{
	/// <summary>
	/// Parameters for a task that merges raw Clang PGO profiles (.profraw) into an indexed profile (.profdata).
	/// </summary>
	public class MergeClangProfDataTaskParameters
	{
		/// <summary>
		/// List of input .profraw files (semicolon separated; may include tags and wildcards).
		/// </summary>
		[TaskParameter]
		public string Files;

		/// <summary>
		/// Path to the output .profdata file.
		/// </summary>
		[TaskParameter]
		public string Output;

		/// <summary>
		/// The compiler whose toolchain provides llvm-profdata. The merged output must be produced by an
		/// llvm-profdata that matches the compiler-rt runtime linked into the instrumented binary, so this
		/// must be the compiler that the profiled target was built with.
		/// </summary>
		[TaskParameter]
		public string Compiler;

		/// <summary>
		/// Optional version of the compiler toolchain to select. Defaults to the same preferred version that
		/// the toolchain search would select for compilation.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string CompilerVersion;

		/// <summary>
		/// Additional arguments to pass to llvm-profdata merge.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Arguments;
	}

	/// <summary>
	/// Merges raw Clang PGO profiles (.profraw) into an indexed profile (.profdata) using the llvm-profdata
	/// from the toolchain resolved by the same search that UnrealBuildTool uses for compilation.
	/// </summary>
	[TaskElement("MergeClangProfData", typeof(MergeClangProfDataTaskParameters))]
	public class MergeClangProfDataTask : SpawnTaskBase
	{
		/// <summary>
		/// Parameters for this task
		/// </summary>
		MergeClangProfDataTaskParameters Parameters;

		/// <summary>
		/// Construct a merge task
		/// </summary>
		/// <param name="InParameters">Parameters for the task</param>
		public MergeClangProfDataTask(MergeClangProfDataTaskParameters InParameters)
		{
			Parameters = InParameters;
		}

		/// <summary>
		/// Execute the task.
		/// </summary>
		/// <param name="Job">Information about the current job</param>
		/// <param name="BuildProducts">Set of build products produced by this node.</param>
		/// <param name="TagNameToFileSet">Mapping from tag names to the set of files they include</param>
		[SupportedOSPlatform("windows")]
		public override async Task ExecuteAsync(JobContext Job, HashSet<FileReference> BuildProducts, Dictionary<string, HashSet<FileReference>> TagNameToFileSet)
		{
			List<FileReference> InputFiles = ResolveFilespec(Unreal.RootDirectory, Parameters.Files, TagNameToFileSet).ToList();
			if (InputFiles.Count == 0)
			{
				throw new AutomationException("No input files found matching '{0}'", Parameters.Files);
			}

			List<FileReference> MissingFiles = InputFiles.Where(x => !FileReference.Exists(x)).ToList();
			if (MissingFiles.Count > 0)
			{
				throw new AutomationException("Missing input file(s): {0}", String.Join(", ", MissingFiles));
			}

			WindowsCompiler Compiler;
			if (!Enum.TryParse(Parameters.Compiler, true, out Compiler) || !Compiler.IsClang())
			{
				throw new AutomationException("Compiler '{0}' is not a valid Clang compiler", Parameters.Compiler);
			}

			VersionNumber ToolChainVersion;
			DirectoryReference ToolChainDir;
			if (!WindowsExports.TryGetToolChainDir(Compiler, Parameters.CompilerVersion, UnrealArch.X64, Logger, out ToolChainVersion, out ToolChainDir, out _))
			{
				throw new AutomationException("Unable to find a {0} toolchain{1}", Compiler, String.IsNullOrEmpty(Parameters.CompilerVersion) ? "" : $" matching version '{Parameters.CompilerVersion}'");
			}

			FileReference ProfDataTool = FileReference.Combine(WindowsExports.GetClangToolPath(Compiler, ToolChainDir), "llvm-profdata.exe");
			if (!FileReference.Exists(ProfDataTool))
			{
				throw new AutomationException("{0} does not exist in {1} toolchain {2} ({3})", ProfDataTool, Compiler, ToolChainVersion, ToolChainDir);
			}
			Logger.LogInformation("Merging {NumFiles} raw profile(s) with {ProfDataTool} ({Compiler} {ToolChainVersion})", InputFiles.Count, ProfDataTool, Compiler, ToolChainVersion);

			FileReference OutputFile = ResolveFile(Parameters.Output);
			DirectoryReference.CreateDirectory(OutputFile.Directory);

			StringBuilder Arguments = new StringBuilder();
			Arguments.AppendFormat("merge -o \"{0}\"", OutputFile);
			if (!String.IsNullOrEmpty(Parameters.Arguments))
			{
				Arguments.AppendFormat(" {0}", Parameters.Arguments);
			}
			foreach (FileReference InputFile in InputFiles)
			{
				Arguments.AppendFormat(" \"{0}\"", InputFile);
			}

			await ExecuteAsync(ProfDataTool.FullName, Arguments.ToString());

			BuildProducts.Add(OutputFile);
		}

		/// <summary>
		/// Output this task out to an XML writer.
		/// </summary>
		public override void Write(XmlWriter Writer)
		{
			Write(Writer, Parameters);
		}

		/// <summary>
		/// Find all the tags which are used as inputs to this task
		/// </summary>
		/// <returns>The tag names which are read by this task</returns>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			return FindTagNamesFromFilespec(Parameters.Files);
		}

		/// <summary>
		/// Find all the tags which are modified by this task
		/// </summary>
		/// <returns>The tag names which are modified by this task</returns>
		public override IEnumerable<string> FindProducedTagNames()
		{
			yield break;
		}
	}
}
