// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Xml;
using UnrealBuildBase;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for the submit task
	/// </summary>
	public class ReconcileTaskParameters
	{
		/// <summary>
		/// The description for the submitted changelist.
		/// </summary>
		[TaskParameter]
		public string Description { get; set; }

		/// <summary>
		/// The files to reconcile
		/// </summary>
		[TaskParameter(Optional = true, ValidationType = TaskParameterValidationType.FileSpec)]
		public string Files { get; set; }

		/// <summary>
		/// The directories to reconcile, semi colon delimited, relative p4 syntax
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Directories { get; set; }

		/// <summary>
		/// Optional Perforce-style typemap applied to the reconciled files before submit, so that
		/// specific paths get a chosen filetype (for example, to set the execute bit on Unix binaries).
		/// Each entry is "&lt;filetype&gt; &lt;file pattern&gt;"; entries are delimited by ';' or newlines.
		/// Example: "binary+x //.../bin/...". Later entries take precedence, matching 'p4 typemap'.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string TypeMap { get; set; }

		/// <summary>
		/// The workspace name. If specified, a new workspace will be created using the given stream and root directory to submit the files. If not, the current workspace will be used.
		/// </summary>
		[TaskParameter(Optional=true)]
		public string Workspace { get; set; }

		/// <summary>
		/// The stream for the workspace -- defaults to the current stream. Ignored unless the Workspace attribute is also specified.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Stream { get; set; }

		/// <summary>
		/// Branch for the workspace (legacy P4 depot path). May not be used in conjunction with Stream.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Branch { get; set; }

		/// <summary>
		/// Root directory for the stream. If not specified, defaults to the current root directory.
		/// </summary>
		[TaskParameter(Optional = true)]
		public DirectoryReference RootDir { get; set; }

		/// <summary>
		/// Force the submit to happen -- even if a resolve is needed (always accept current version).
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool Force { get; set; }

		/// <summary>
		/// Allow verbose P4 output (spew).
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool P4Verbose { get; set; }

		/// <summary>
		/// Runs a reconcile preview, does not submit.
		/// </summary>
		[TaskParameter(Optional = false)]
		public bool Preview { get; set; }
	}

	/// <summary>
	/// Creates a new changelist and reconciles a set of files to submit to a Perforce stream.
	/// </summary>
	[TaskElement("Reconcile", typeof(ReconcileTaskParameters))]
	public class ReconcileTask : BgTaskImpl
	{
		/// <summary>
		/// Parameters for the task
		/// </summary>
		readonly ReconcileTaskParameters _parameters;

		/// <summary>
		/// Construct a version task
		/// </summary>
		/// <param name="parameters">Parameters for this task</param>
		public ReconcileTask(ReconcileTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <summary>
		/// Execute the task.
		/// </summary>
		/// <param name="job">Information about the current job</param>
		/// <param name="buildProducts">Set of build products produced by this node.</param>
		/// <param name="tagNameToFileSet">Mapping from tag names to the set of files they include</param>
		public override Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			HashSet<FileReference> files = ResolveFilespec(Unreal.RootDirectory, _parameters.Files ?? String.Empty, tagNameToFileSet);
			if (files.Count == 0 && String.IsNullOrEmpty(_parameters.Directories))
			{
				throw new AutomationException("No file(s) or directory path(s) specified to reconcile.");
			}

			if (!CommandUtils.AllowSubmit)
			{
				Logger.LogWarning("Submitting to Perforce is disabled by default. Run with the -submit argument to allow.");
			}

			if (CommandUtils.LoreEnabled)
			{
				// Lore has no pending changelist: the commit reconciles the files and directories on disk and pushes them through a side workspace
				List<string> lorePaths = files.Select(x => x.FullName).ToList();
				foreach (string directory in SplitDelimitedList(_parameters.Directories ?? ""))
				{
					string directoryPath = directory.Trim();
					bool bWildcard = directoryPath.EndsWith("...", StringComparison.Ordinal);
					if (bWildcard)
					{
						directoryPath = directoryPath.Substring(0, directoryPath.Length - 3);
					}

					if (bWildcard && directoryPath.Length > 0 && !directoryPath.EndsWith('/') && !directoryPath.EndsWith('\\'))
					{
						// "win-..." is a prefix wildcard: it matches the existing directories and files whose names start with "win-"
						FileReference prefix = new FileReference(directoryPath);
						string pattern = prefix.GetFileName() + "*";
						lorePaths.AddRange(CommandUtils.FindDirectories(true, pattern, false, prefix.Directory.FullName));
						lorePaths.AddRange(CommandUtils.FindFiles(pattern, false, prefix.Directory.FullName));
					}
					else
					{
						lorePaths.Add(new DirectoryReference(directoryPath.TrimEnd('/', '\\')).FullName);
					}
				}
				if (CommandUtils.AllowSubmit && !_parameters.Preview)
				{
					CommandUtils.SourceControl.CommitFiles(lorePaths, _parameters.Description, new CommitOptions { Stream = _parameters.Stream, Branch = _parameters.Branch, Workspace = _parameters.Workspace, RootDir = _parameters.RootDir, TypeMap = _parameters.TypeMap, DeleteMissing = true });
				}
				else
				{
					Logger.LogInformation("Reconcile preview: nothing committed for {Paths}", String.Join(" ", lorePaths));
				}
				return Task.CompletedTask;
			}
			
			try
			{
				// Get the connection that we're going to submit with
				P4Connection submitP4 = CommandUtils.P4;
				if (_parameters.Workspace != null)
				{
					// Create a brand new workspace
					P4ClientInfo client = new P4ClientInfo();
					client.Owner = CommandUtils.P4Env.User;
					client.Host = Environment.MachineName;
					client.RootPath = _parameters.RootDir.FullName ?? Unreal.RootDirectory.FullName;
					client.Name = $"{_parameters.Workspace}_{Regex.Replace(client.Host, "[^a-zA-Z0-9]", "-")}_{ContentHash.MD5((CommandUtils.P4Env.ServerAndPort ?? "").ToUpperInvariant())}";
					client.Options = P4ClientOption.NoAllWrite | P4ClientOption.Clobber | P4ClientOption.NoCompress | P4ClientOption.Unlocked | P4ClientOption.NoModTime | P4ClientOption.RmDir;
					client.LineEnd = P4LineEnd.Local;
					if (!String.IsNullOrEmpty(_parameters.Branch))
					{
						client.View.Add(new KeyValuePair<string, string>($"{_parameters.Branch}/...", "/..."));
					}
					else
					{
						client.Stream = _parameters.Stream ?? CommandUtils.P4Env.Branch;
					}
					CommandUtils.P4.CreateClient(client, AllowSpew: _parameters.P4Verbose);

					// Create a new connection for it
					submitP4 = new P4Connection(client.Owner, client.Name);
				}

				StringBuilder p4Path = new StringBuilder();
				p4Path.Append(String.Join(" ", files));
				p4Path.Append(String.Join(" ", SplitDelimitedList(_parameters.Directories)));

				// Scan the relevant portion of our workspace for any changes.
				if (CommandUtils.AllowSubmit && !_parameters.Preview)
				{
					int newCL = submitP4.CreateChange(Description: _parameters.Description.Replace("\\n", "\n", StringComparison.Ordinal));
					submitP4.Reconcile(newCL, p4Path.ToString());

					int filesChanged = submitP4.ChangeFiles(newCL, out bool bPending).Count;
					if (filesChanged == 0)
					{
						// No files were changed, so we'll log this, delete our temporary P4 changelist, and early exit this method
						Logger.LogInformation("No changes to submit.");
						submitP4.DeleteChange(newCL);
					}
					else
					{
						// Apply the optional typemap (e.g. set binary+x on executables) before submitting.
						ApplyTypeMap(submitP4, newCL);

						// Submit it
						submitP4.Submit(newCL, out int submittedCL, Force: _parameters.Force);
						if (submittedCL <= 0)
						{
							throw new AutomationException("Submit failed.");
						}

						Logger.LogInformation("Submitted in changelist {SubmittedCL}", submittedCL);
					}
				}
				else
				{
					submitP4.ReconcilePreview(p4Path.ToString());
				}
			}
			catch (P4Exception ex)
			{
				Logger.LogError(KnownLogEvents.Systemic_Perforce, "{Message}", ex.Message);
				throw new AutomationException(ex.ErrorCode, ex, ex.Message) { OutputFormat = AutomationExceptionOutputFormat.Silent };
			}
			return Task.CompletedTask;
		}

		/// <summary>
		/// Applies a Perforce-style typemap to files already open in the changelist, using
		/// 'p4 reopen -t' so matching paths get the requested filetype (for example binary+x). Typing
		/// failures (such as a pattern matching files open for delete) are logged and skipped rather
		/// than aborting the submit.
		/// </summary>
		void ApplyTypeMap(P4Connection p4, int changelist)
		{
			if (String.IsNullOrEmpty(_parameters.TypeMap))
			{
				return;
			}

			foreach (string rawEntry in _parameters.TypeMap.Split(';', StringSplitOptions.RemoveEmptyEntries))
			{
				string entry = rawEntry.Trim();
				if (entry.Length == 0)
				{
					continue;
				}

				int split = entry.IndexOf(' ', StringComparison.Ordinal);
				string fileType = (split < 0) ? entry : entry.Substring(0, split).Trim();
				string pattern = (split < 0) ? "" : entry.Substring(split + 1).Trim();
				if (fileType.Length == 0 || pattern.Length == 0)
				{
					throw new AutomationException("Invalid TypeMap entry '{0}': expected '<filetype> <file pattern>'.", entry);
				}

				try
				{
					p4.Reopen(changelist, String.Format("-t \"{0}\" \"{1}\"", fileType, pattern), AllowSpew: _parameters.P4Verbose);
				}
				catch (P4Exception ex)
				{
					Logger.LogWarning("Could not apply typemap entry '{FileType} {Pattern}': {Message}", fileType, pattern, ex.Message);
				}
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
			return FindTagNamesFromFilespec(_parameters.Files);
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
