// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

#nullable enable

namespace AutomationTool;

/// <summary>
/// Shared library for creating a changelist and submitting files to Perforce. Callable directly from
/// C# BuildGraph scripts, as well as from the BuildGraph &lt;Submit&gt; task.
/// </summary>
public partial class CommandUtils
{
	/// <summary>
	/// Creates a new changelist and submits a set of files to a Perforce stream.
	/// </summary>
	/// <param name="files">The files to submit.</param>
	/// <param name="description">The description for the submitted changelist.</param>
	/// <param name="fileType">The Perforce file type for the submitted files (for example, binary+FS32).</param>
	/// <param name="workspace">The workspace name. If specified, a new workspace will be created using the given stream and root directory to submit the files. If not, the current workspace will be used.</param>
	/// <param name="stream">The stream for the workspace -- defaults to the current stream. Ignored unless <paramref name="workspace"/> is also specified.</param>
	/// <param name="branch">Branch for the workspace (legacy P4 depot path). May not be used in conjunction with <paramref name="stream"/>.</param>
	/// <param name="rootDir">Root directory for the stream. If not specified, defaults to the current root directory.</param>
	/// <param name="revertUnchanged">Whether to revert unchanged files before attempting to submit.</param>
	/// <param name="force">Force the submit to happen -- even if a resolve is needed (always accept current version).</param>
	/// <param name="p4Verbose">Allow verbose P4 output (spew).</param>
	/// <returns>The submitted changelist number, or null if there was nothing to submit (no files given, submitting is disabled via -submit, or the changelist ended up empty after reverting unchanged files).</returns>
	public static int? SubmitFiles(IReadOnlyCollection<FileReference> files, string description, string? fileType = null, string? workspace = null, string? stream = null, string? branch = null, DirectoryReference? rootDir = null, bool revertUnchanged = false, bool force = false, bool p4Verbose = false)
	{
		if (files.Count == 0)
		{
			Logger.LogInformation("No files to submit.");
			return null;
		}

		if (!AllowSubmit)
		{
			Logger.LogWarning("Submitting to Perforce is disabled by default. Run with the -submit argument to allow.");
			return null;
		}

		try
		{
			// Get the connection that we're going to submit with
			P4Connection submitP4 = P4;
			if (workspace != null)
			{
				// Create a brand new workspace
				P4ClientInfo client = new P4ClientInfo();
				client.Owner = P4Env.User;
				client.Host = Unreal.MachineName;
				client.RootPath = rootDir?.FullName ?? Unreal.RootDirectory.FullName;
				client.Name = $"{workspace}_{Regex.Replace(client.Host, "[^a-zA-Z0-9]", "-")}_{ContentHash.MD5((P4Env.ServerAndPort ?? "").ToUpperInvariant())}";
				client.Options = P4ClientOption.NoAllWrite | P4ClientOption.Clobber | P4ClientOption.NoCompress | P4ClientOption.Unlocked | P4ClientOption.NoModTime | P4ClientOption.RmDir;
				client.LineEnd = P4LineEnd.Local;
				if (!String.IsNullOrEmpty(branch))
				{
					client.View.Add(new KeyValuePair<string, string>($"{branch}/...", $"/..."));
				}
				else
				{
					client.Stream = stream ?? P4Env.Branch;
				}
				P4.CreateClient(client, AllowSpew: p4Verbose);

				// Create a new connection for it
				submitP4 = new P4Connection(client.Owner, client.Name);
			}

			// Create a new changelist for it
			int newCl = submitP4.CreateChange(Description: description.Replace("\\n", "\n", StringComparison.Ordinal));
			foreach (FileReference file in files)
			{
				submitP4.Revert(String.Format("-k \"{0}\"", file.FullName), AllowSpew: p4Verbose);
				submitP4.Sync(String.Format("-k \"{0}\"", file.FullName), AllowSpew: p4Verbose);
				submitP4.Add(newCl, String.Format("\"{0}\"", file.FullName));
				submitP4.Edit(newCl, String.Format("\"{0}\"", file.FullName), AllowSpew: p4Verbose);
				if (fileType != null)
				{
					submitP4.P4(String.Format("reopen -t \"{0}\" \"{1}\"", fileType, file.FullName), AllowSpew: p4Verbose);
				}
			}

			// Revert any unchanged files
			if (revertUnchanged)
			{
				submitP4.RevertUnchanged(newCl);
				if (submitP4.TryDeleteEmptyChange(newCl))
				{
					Logger.LogInformation("No files to submit; ignored.");
					return null;
				}
			}

			// Submit it
			submitP4.Submit(newCl, out int submittedCl, Force: force);
			if (submittedCl <= 0)
			{
				throw new AutomationException("Submit failed.");
			}

			Logger.LogInformation("Submitted in changelist {SubmittedCL}", submittedCl);
			return submittedCl;
		}
		catch (P4Exception ex)
		{
			Logger.LogError(KnownLogEvents.Systemic_Perforce, "{Message}", ex.Message);
			throw new AutomationException(ex.ErrorCode, ex, "{0}", ex.Message) { OutputFormat = AutomationExceptionOutputFormat.Silent };
		}
	}
}