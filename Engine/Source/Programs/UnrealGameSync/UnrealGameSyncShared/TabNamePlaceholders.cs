// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.RegularExpressions;

namespace UnrealGameSync
{
	/// <summary>
	/// Expands {Stream}, {WorkspaceName}, {WorkspaceRoot} and {ProjectFile} in a custom tab name with the text the
	/// matching tab label type shows. A ":short" suffix keeps only the last part of the path, so
	/// "{WorkspaceRoot:short}: {Stream:short}" gives "Branch: Main". Names are case-insensitive. An unknown
	/// placeholder or suffix, such as {Branch} or {Stream:long}, stays as typed.
	/// </summary>
	public static class TabNamePlaceholders
	{
		static readonly Regex s_placeholderRegex = new Regex(@"\{(\w+)(?::(\w+))?\}", RegexOptions.CultureInvariant);

		/// <param name="customName">The name the user typed.</param>
		/// <param name="streamName">The stream path, such as //Project/Main, or null for a workspace without a stream.</param>
		/// <param name="workspaceName">The Perforce client name.</param>
		/// <param name="workspaceRoot">The full path of the workspace root directory.</param>
		/// <param name="projectFile">The full path of the opened project file.</param>
		public static string Expand(string customName, string? streamName, string workspaceName, string workspaceRoot, string projectFile)
		{
			return s_placeholderRegex.Replace(customName, match =>
			{
				string? modifier = match.Groups[2].Success ? match.Groups[2].Value : null;
				bool useShortForm = modifier != null && modifier.Equals("short", StringComparison.OrdinalIgnoreCase);
				if (modifier != null && !useShortForm)
				{
					return match.Value;
				}

				string placeholder = match.Groups[1].Value;
				if (placeholder.Equals("Stream", StringComparison.OrdinalIgnoreCase))
				{
					// Not every workspace has a stream; expand to nothing rather than leaving the placeholder visible.
					string stream = streamName ?? String.Empty;
					return useShortForm ? stream.Substring(stream.LastIndexOf('/') + 1) : stream;
				}
				if (placeholder.Equals("WorkspaceName", StringComparison.OrdinalIgnoreCase))
				{
					return workspaceName;
				}
				if (placeholder.Equals("WorkspaceRoot", StringComparison.OrdinalIgnoreCase))
				{
					if (useShortForm)
					{
						// A drive root such as C:\ has no folder name, so show the whole root.
						string folderName = Path.GetFileName(Path.TrimEndingDirectorySeparator(workspaceRoot));
						return folderName.Length > 0 ? folderName : workspaceRoot;
					}
					return workspaceRoot;
				}
				if (placeholder.Equals("ProjectFile", StringComparison.OrdinalIgnoreCase))
				{
					return useShortForm ? Path.GetFileName(projectFile) : projectFile;
				}
				return match.Value;
			});
		}
	}
}
