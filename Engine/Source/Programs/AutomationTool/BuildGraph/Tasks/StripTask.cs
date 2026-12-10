// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.ExceptionServices;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildTool;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a task that strips symbols from a set of files
	/// </summary>
	public class StripTaskParameters
	{
		/// <summary>
		/// The platform toolchain to strip binaries.
		/// </summary>
		[TaskParameter]
		public UnrealTargetPlatform Platform { get; set; }

		/// <summary>
		/// The directory to find files in.
		/// </summary>
		[TaskParameter(Optional = true)]
		public DirectoryReference BaseDir { get; set; }

		/// <summary>
		/// List of file specifications separated by semicolons (for example, Engine/.../*.pdb), or the name of a tag set.
		/// </summary>
		[TaskParameter(ValidationType = TaskParameterValidationType.FileSpec)]
		public string Files { get; set; }

		/// <summary>
		/// Output directory for the stripped files. Defaults to the input path, overwriting the input files.
		/// </summary>
		[TaskParameter(Optional = true)]
		public DirectoryReference OutputDir { get; set; }

		/// <summary>
		/// Tag to be applied to build products of this task.
		/// </summary>
		[TaskParameter(Optional = true, ValidationType = TaskParameterValidationType.TagList)]
		public string Tag { get; set; }

		/// <summary>
		/// Whether all symbols should be stripped. Not relevant to all platforms.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool StripAll { get; set; }

		/// <summary>
		/// Whether a failure to strip a file fails the task. When false, the failure is logged as a warning and the file is left out of the outputs and tags.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool ErrorOnFailure { get; set; } = true;

		/// <summary>
		/// Maximum number of files to strip at the same time. 0 (the default) uses every available core, 1 strips one file at a time. Only
		/// takes effect for platforms that support parallel stripping; other platforms always strip serially.
		/// </summary>
		[TaskParameter(Optional = true)]
		public int MaxParallelism { get; set; }
	}

	/// <summary>
	/// Strips debugging information from a set of files.
	/// </summary>
	[TaskElement("Strip", typeof(StripTaskParameters))]
	public class StripTask : BgTaskImpl
	{
		readonly StripTaskParameters _parameters;

		/// <summary>
		/// Construct a spawn task
		/// </summary>
		/// <param name="parameters">Parameters for the task</param>
		public StripTask(StripTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <summary>
		/// ExecuteAsync the task.
		/// </summary>
		/// <param name="job">Information about the current job</param>
		/// <param name="buildProducts">Set of build products produced by this node.</param>
		/// <param name="tagNameToFileSet">Mapping from tag names to the set of files they include</param>
		public override Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			// Get the base directory
			DirectoryReference baseDir = _parameters.BaseDir;

			// Get the output directory
			DirectoryReference outputDir = _parameters.OutputDir;

			// Find the matching files
			FileReference[] sourceFiles = ResolveFilespec(baseDir, _parameters.Files, tagNameToFileSet).OrderBy(x => x.FullName).ToArray();

			// Create the matching target files
			FileReference[] targetFiles = sourceFiles.Select(x => FileReference.Combine(outputDir, x.MakeRelativeTo(baseDir))).ToArray();

			// Let the platform resolve its tools and shared state once, before any worker runs. Nothing to prepare if there is nothing to strip.
			Platform targetPlatform = Platform.GetPlatform(_parameters.Platform);
			int numFiles = sourceFiles.Length;
			if (numFiles > 0)
			{
				try
				{
					targetPlatform.PrepareForSymbolStripping(_parameters.StripAll);
				}
				catch (Exception ex) when (!_parameters.ErrorOnFailure)
				{
					Logger.LogWarning(ex, "Failed to prepare for stripping symbols: {Message}. Continuing without stripping.", ex.Message);
					numFiles = 0;
				}
			}

			int maxParallelism = 1;
			if (targetPlatform.SupportsParallelStripping)
			{
				maxParallelism = _parameters.MaxParallelism > 0 ? _parameters.MaxParallelism : Environment.ProcessorCount;

				// A file that is written as another file's output while that one is still being read would race, so strip serially in that case
				HashSet<FileReference> sources = [.. sourceFiles];
				for (int idx = 0; idx < sourceFiles.Length && maxParallelism > 1; idx++)
				{
					if (targetFiles[idx] != sourceFiles[idx] && sources.Contains(targetFiles[idx]))
					{
						Logger.LogInformation("Stripping serially: {Target} is both an output and an input", targetFiles[idx].FullName);
						maxParallelism = 1;
					}
				}
			}

			// Run the stripping command. The results only feed sets (tags and build products), so their order doesn't matter.
			ConcurrentBag<FileReference> strippedFiles = new ConcurrentBag<FileReference>();
			try
			{
				Parallel.For(0, numFiles, new ParallelOptions { MaxDegreeOfParallelism = maxParallelism }, idx =>
				{
					DirectoryReference.CreateDirectory(targetFiles[idx].Directory);
					if (sourceFiles[idx] == targetFiles[idx])
					{
						Logger.LogInformation("Stripping symbols: {Arg0}", sourceFiles[idx].FullName);
					}
					else
					{
						Logger.LogInformation("Stripping symbols: {Arg0} -> {Arg1}", sourceFiles[idx].FullName, targetFiles[idx].FullName);
					}

					try
					{
						if (_parameters.StripAll)
						{
							targetPlatform.StripAllSymbols(sourceFiles[idx], targetFiles[idx]);
						}
						else
						{
							targetPlatform.StripSymbols(sourceFiles[idx], targetFiles[idx]);
						}
					}
					catch (Exception ex) when (!_parameters.ErrorOnFailure)
					{
						Logger.LogWarning(ex, "Failed to strip symbols from {File}: {Message}. Continuing without it.", sourceFiles[idx].FullName, ex.Message);
						return;
					}
					strippedFiles.Add(targetFiles[idx]);
				});
			}
			catch (AggregateException ex) when (ex.InnerExceptions.Count > 0)
			{
				// Surface the original failure, as the serial loop did
				ExceptionDispatchInfo.Capture(ex.InnerExceptions[0]).Throw();
				throw;
			}

			// Apply the optional tag to the build products
			foreach (string tagName in FindTagNamesFromList(_parameters.Tag))
			{
				FindOrAddTagSet(tagNameToFileSet, tagName).UnionWith(strippedFiles);
			}

			// Add the target files to the set of build products
			buildProducts.UnionWith(strippedFiles);
			return Task.CompletedTask;
		}

		/// <summary>
		/// Output this task out to an XML writer.
		/// </summary>
		public override void Write(XmlWriter writer)
		{
			Write(writer, _parameters);
		}

		/// <summary>
		/// Find all the tags which are used as inputs to this task
		/// </summary>
		/// <returns>The tag names which are read by this task</returns>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			return FindTagNamesFromFilespec(_parameters.Files);
		}

		/// <summary>
		/// Find all the tags which are modified by this task
		/// </summary>
		/// <returns>The tag names which are modified by this task</returns>
		public override IEnumerable<string> FindProducedTagNames()
		{
			return FindTagNamesFromList(_parameters.Tag);
		}
	}

	public static partial class StandardTasks
	{
		/// <summary>
		/// Strips symbols from a set of files.
		/// </summary>
		/// <param name="files"></param>
		/// <param name="platform">The platform toolchain to strip binaries.</param>
		/// <param name="baseDir">The directory to find files in.</param>
		/// <param name="outputDir">Output directory for the stripped files. Defaults to the input path, overwriting the input files.</param>
		/// <returns></returns>
		public static async Task<FileSet> StripAsync(FileSet files, UnrealTargetPlatform platform, DirectoryReference baseDir = null, DirectoryReference outputDir = null)
		{
			StripTaskParameters parameters = new StripTaskParameters();
			parameters.Platform = platform;
			parameters.BaseDir = baseDir;
			parameters.Files = String.Join(";", files.Flatten().Values.Select(x => x.FullName));
			parameters.OutputDir = outputDir;
			return await ExecuteAsync(new StripTask(parameters));
		}
	}
}
