// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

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
		// Unlike ISourceControl.CommitFiles, this has always skipped quietly when submitting is not allowed
		if (files.Count > 0 && !AllowSubmit)
		{
			Logger.LogWarning("{Target} is disabled by default. Run with the -submit argument to allow.", LoreEnabled ? "Committing to Lore" : "Submitting to Perforce");
			return null;
		}

		return SourceControl.CommitFiles(files.Select(x => x.FullName).ToList(), description, new CommitOptions { FileType = fileType, Workspace = workspace, Stream = stream, Branch = branch, RootDir = rootDir, RevertUnchanged = revertUnchanged, Force = force, Verbose = p4Verbose });
	}
}