// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a task that compiles a C# project
	/// </summary>
	public class FindModifiedFilesTaskParameters
	{
		/// <summary>
		///  List of file specifications separated by semicolon (default is ...)
		/// </summary>
		[TaskParameter(Optional = true, ValidationType = TaskParameterValidationType.FileSpec)]
		public string Path { get; set; } = "...";

		/// <summary>
		/// The change to find the files of: a change number, or in Lore mode also the job's preflight commit id (a revision signature).
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Change { get; set; } = "";

		/// <summary>
		/// The first change of a range: a change number, or in Lore mode also a commit id (Horde's last-pass commit).
		/// </summary>
		[TaskParameter(Optional = true)]
		public string MinChange { get; set; } = "";

		/// <summary>
		/// The configuration to compile.
		/// </summary>
		[TaskParameter(Optional = true)]
		public int MaxChange { get; set; }

		/// <summary>
		/// The file to write to
		/// </summary>
		[TaskParameter(Optional = true)]
		public FileReference Output { get; set; }
	}

	/// <summary>
	/// Compiles C# project files, and their dependencies.
	/// </summary>
	[TaskElement("FindModifiedFiles", typeof(FindModifiedFilesTaskParameters))]
	public class FindModifiedFilesTask : BgTaskImpl
	{
		/// <summary>
		/// Parameters for the task
		/// </summary>
		readonly FindModifiedFilesTaskParameters _parameters;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="parameters">Parameters for this task</param>
		public FindModifiedFilesTask(FindModifiedFilesTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <summary>
		/// ExecuteAsync the task.
		/// </summary>
		/// <param name="job">Information about the current job</param>
		/// <param name="buildProducts">Set of build products produced by this node.</param>
		/// <param name="tagNameToFileSet">Mapping from tag names to the set of files they include</param>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			if (CommandUtils.LoreEnabled)
			{
				await ExecuteLoreAsync();
				return;
			}

			int perforceChange = 0;
			if (!String.IsNullOrEmpty(_parameters.Change) && !Int32.TryParse(_parameters.Change, NumberStyles.Integer, CultureInfo.InvariantCulture, out perforceChange))
			{
				throw new AutomationException($"Change '{_parameters.Change}' is not a Perforce changelist number");
			}
			int minChange = 0;
			if (!String.IsNullOrEmpty(_parameters.MinChange) && !Int32.TryParse(_parameters.MinChange, NumberStyles.Integer, CultureInfo.InvariantCulture, out minChange))
			{
				throw new AutomationException($"MinChange '{_parameters.MinChange}' is not a changelist number");
			}

			using IPerforceConnection connection = await PerforceConnection.CreateAsync(CommandUtils.P4Settings, Log.Logger);

			SortedSet<string> allLocalFiles = new SortedSet<string>();
			foreach (string path in _parameters.Path.Split(";"))
			{
				StringBuilder filter = new StringBuilder($"//{connection.Settings.ClientName}/{path}");
				if (perforceChange > 0)
				{
					filter.Append($"@={perforceChange}");
				}
				else if (minChange > 0)
				{
					if (_parameters.MaxChange > 0)
					{
						filter.Append($"@{minChange},{_parameters.MaxChange}");
					}
					else
					{
						filter.Append($"@>={minChange}");
					}
				}
				else
				{
					throw new AutomationException("Change or MinChange must be specified to FindModifiedFiles task");
				}

				StreamRecord streamRecord = await connection.GetStreamAsync(CommandUtils.P4Env.Branch, true);
				PerforceViewMap viewMap = PerforceViewMap.Parse(streamRecord.View);

				HashSet<string> localFiles = new HashSet<string>();

				List<FilesRecord> files = await connection.FilesAsync(FilesOptions.None, filter.ToString());
				foreach (FilesRecord file in files)
				{
					string localFile;
					if (viewMap.TryMapFile(file.DepotFile, StringComparison.OrdinalIgnoreCase, out localFile))
					{
						localFiles.Add(localFile);
					}
					else
					{
						Logger.LogInformation("Unable to map {DepotFile} to workspace; skipping.", file.DepotFile);
					}
				}

				Logger.LogInformation("Found {NumFiles} modified files matching {Filter}", localFiles.Count, filter.ToString());
				foreach (string localFile in localFiles)
				{
					Logger.LogInformation("  {LocalFile}", localFile);
				}
				allLocalFiles.UnionWith(localFiles);
			}

			await WriteOutputAsync(allLocalFiles);
		}

		/// <summary>
		/// Lore mode: the files changed by revision Change, by the job's preflight (Change is its commit id), or by revisions MinChange..MaxChange of the workspace branch,
		/// that match each path spec. Paths are repo-relative and deletes are included, as in p4 files.
		/// </summary>
		async Task ExecuteLoreAsync()
		{
			List<string> changedFiles = new List<string>();
			bool isChangeNumber = Int32.TryParse(_parameters.Change, NumberStyles.Integer, CultureInfo.InvariantCulture, out int change);
			bool isMinChangeNumber = Int32.TryParse(_parameters.MinChange, NumberStyles.Integer, CultureInfo.InvariantCulture, out int minChange);
			if (isChangeNumber && change > 0)
			{
				changedFiles.AddRange(GetRevisionFiles(change));
			}
			else if (!isChangeNumber && !String.IsNullOrEmpty(_parameters.Change))
			{
				// Not a change number: the preflight commit id (a revision signature), which names the job's preflight
				changedFiles.AddRange(Lore.Features.GetPreflightFiles().Select(file => new FileReference(file).MakeRelativeTo(UnrealBuildBase.Unreal.RootDirectory).Replace('\\', '/')));
			}
			else if (isMinChangeNumber && minChange > 0)
			{
				// Each change up to the synced one with its own delta (a move also lists its source as a delete); MinChange and MaxChange are change numbers, like CurrentChangelist
				int syncedChange = CommandUtils.CurrentChangelist;
				int maxChange = (_parameters.MaxChange > 0) ? Math.Min(_parameters.MaxChange, syncedChange) : syncedChange;
				if (maxChange >= minChange)
				{
					foreach (ChangeInfo info in CommandUtils.SourceControl.GetChanges(CommandUtils.CurrentDepotBranch + "/...", FirstChange: minChange, LastChange: maxChange))
					{
						changedFiles.AddRange(GetRevisionFiles(Int32.Parse(info.Id, CultureInfo.InvariantCulture)));
					}
				}
			}
			else if (!isMinChangeNumber && !String.IsNullOrEmpty(_parameters.MinChange))
			{
				// A commit id, which may be on another branch: revision numbers are per branch, so the range is walked by signature
				int syncedChange = CommandUtils.CurrentChangelist;
				int maxChange = (_parameters.MaxChange > 0) ? Math.Min(_parameters.MaxChange, syncedChange) : syncedChange;
				foreach (string file in Lore.Features.GetFilesChangedSince(_parameters.MinChange, maxChange))
				{
					changedFiles.Add(new FileReference(file).MakeRelativeTo(UnrealBuildBase.Unreal.RootDirectory).Replace('\\', '/'));
				}
			}
			else
			{
				throw new AutomationException("Change or MinChange must be specified to FindModifiedFiles task");
			}

			SortedSet<string> allLocalFiles = new SortedSet<string>();
			foreach (string path in _parameters.Path.Split(";"))
			{
				// P4 path spec relative to the workspace root: "..." matches any depth, "*" within one path segment
				Regex pattern = new Regex("^" + Regex.Escape(path.Replace('\\', '/').TrimStart('/')).Replace(@"\.\.\.", ".*", StringComparison.Ordinal).Replace(@"\*", "[^/]*", StringComparison.Ordinal) + "$", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
				HashSet<string> localFiles = changedFiles.Where(file => pattern.IsMatch(file)).ToHashSet();

				Logger.LogInformation("Found {NumFiles} modified files matching {Filter}", localFiles.Count, path);
				foreach (string localFile in localFiles)
				{
					Logger.LogInformation("  {LocalFile}", localFile);
				}
				allLocalFiles.UnionWith(localFiles);
			}

			await WriteOutputAsync(allLocalFiles);
		}

		/// <summary>The branch-relative paths a change number's own delta touches (a move also lists its source as a delete).</summary>
		static IEnumerable<string> GetRevisionFiles(int change)
		{
			string depotBranch = CommandUtils.CurrentDepotBranch;
			return CommandUtils.SourceControl.GetChange(SourceRevision.AtChange(change)).Files.Select(file => file.Path.Substring(depotBranch.Length + 1));
		}

		async Task WriteOutputAsync(SortedSet<string> allLocalFiles)
		{
			Logger.LogInformation("Found {NumFiles} total modified files", allLocalFiles.Count);
			if (_parameters.Output != null)
			{
				await FileReference.WriteAllLinesAsync(_parameters.Output, allLocalFiles);
				Logger.LogInformation("Written {OutputFile}", _parameters.Output);
			}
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
			//			return FindTagNamesFromFilespec(Parameters.Project);
			return Enumerable.Empty<string>();
		}

		/// <summary>
		/// Find all the tags which are modified by this task
		/// </summary>
		/// <returns>The tag names which are modified by this task</returns>
		public override IEnumerable<string> FindProducedTagNames()
		{
			return Enumerable.Empty<string>();
			/*			foreach (string TagName in FindTagNamesFromList(Parameters.Tag))
						{
							yield return TagName;
						}

						foreach (string TagName in FindTagNamesFromList(Parameters.TagReferences))
						{
							yield return TagName;
						}*/
		}
	}
}
