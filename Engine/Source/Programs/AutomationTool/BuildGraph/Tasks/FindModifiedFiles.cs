// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a task that finds the files modified by a change or a range of changes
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
		/// The last change of a range that starts at MinChange; zero for no upper bound (in Lore mode, the synced change).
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
	/// Finds the files modified by a change or a range of changes that match a list of path specs, and optionally writes them to a file.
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
			ModifiedFilesRange range;
			if (CommandUtils.LoreEnabled)
			{
				range = ModifiedFilesRange.ParseLore(_parameters.Change, _parameters.MinChange, _parameters.MaxChange);
			}
			else
			{
				int change = ParseChangeNumber(_parameters.Change, $"Change '{_parameters.Change}' is not a Perforce changelist number");
				int minChange = ParseChangeNumber(_parameters.MinChange, $"MinChange '{_parameters.MinChange}' is not a changelist number");
				range = ModifiedFilesRange.FromPerforceChanges(change, minChange, _parameters.MaxChange);
			}
			await ModifiedFiles.FindAsync(_parameters.Path.Split(";"), range, _parameters.Output, Logger);
		}

		/// <summary>
		/// Parses a Perforce change parameter.
		/// </summary>
		/// <param name="value">The parameter's value</param>
		/// <param name="errorMessage">The error to throw if the value is not a number</param>
		/// <returns>The change number, or zero if the value is empty</returns>
		static int ParseChangeNumber(string value, string errorMessage)
		{
			int change = 0;
			if (!string.IsNullOrEmpty(value) && !int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out change))
			{
				throw new AutomationException(errorMessage);
			}
			return change;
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
