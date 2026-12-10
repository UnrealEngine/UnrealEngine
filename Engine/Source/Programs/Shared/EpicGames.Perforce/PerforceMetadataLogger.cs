// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace EpicGames.Perforce
{
	/// <summary>
	/// Logger which adds Perforce depot path and changelist information to file annotations
	/// </summary>
	public class PerforceMetadataLogger : SourceFileMetadataLogger
	{
		class ClientView
		{
			public readonly DirectoryReference BaseDir;
			public readonly PerforceViewMap ViewMap;
			public readonly int Change;

			public ClientView(DirectoryReference baseDir, PerforceViewMap viewMap, int change)
			{
				BaseDir = baseDir;
				ViewMap = viewMap;
				Change = change;
			}
		}

		readonly List<ClientView> _clients = [];

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inner"></param>
		public PerforceMetadataLogger(ILogger inner)
			: base(inner)
		{
		}

		/// <summary>
		/// Adds a new client to be included in the mapping
		/// </summary>
		/// <param name="baseDir">Base directory for the client</param>
		/// <param name="depotPath">Depot path for the workspace mapping, in the form //foo/bar...</param>
		/// <param name="change">Changelist for the client</param>
		public void AddClientView(DirectoryReference baseDir, string depotPath, int change)
		{
			PerforceViewMap viewMap = new();
			viewMap.Entries.Add(new PerforceViewMapEntry(true, depotPath, "..."));
			AddClientView(baseDir, viewMap, change);
		}

		/// <summary>
		/// Adds a new client to be included in the mapping
		/// </summary>
		public void AddClientView(DirectoryReference baseDir, PerforceViewMap viewMap, int change)
		{
			_clients.Add(new ClientView(baseDir, viewMap.Invert(), change));
		}

		/// <inheritdoc/>
		protected override void AppendAnnotations(string file, StringBuilder annotations)
		{
			foreach (ClientView client in _clients)
			{
				if (TryAppendRelativePath(client.BaseDir, file, annotations, out string relativePath))
				{
					if (client.ViewMap.TryMapFile(relativePath, StringComparison.OrdinalIgnoreCase, out string depotFile))
					{
						depotFile = $"{depotFile}@{client.Change}";
						annotations.Append($",\"depotPath\":\"{JsonEncodedText.Encode(depotFile)}\"");
						break;
					}
				}
			}
		}
	}
}
