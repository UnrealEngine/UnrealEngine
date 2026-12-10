// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using EpicGames.Core;

namespace UnrealGameSync;

/// <summary>
/// The changes a workspace was synced to, kept in its .ugs folder, so that the build list marks the changes this workspace
/// synced. The metadata server records syncs by user, so it can't tell the workspaces of a user apart, and
/// <see cref="WorkspaceState"/> only keeps the current change.
/// </summary>
public static class WorkspaceSyncHistory
{
	/// <summary>
	/// The most changes the file keeps: the newest ones
	/// </summary>
	public const int MaxChanges = 1000;

	/// <summary>
	/// How many times to try to open the file while another client has it open for an update
	/// </summary>
	const int MaxOpenAttempts = 100;

	/// <summary>
	/// The HRESULT code of a file another process has open
	/// </summary>
	const int ErrorSharingViolation = 32;

	/// <summary>
	/// What the file holds
	/// </summary>
	sealed class SyncHistoryFile
	{
		/// <summary>
		/// The changes, oldest first
		/// </summary>
		public List<int>? Changes { get; set; }
	}

	/// <summary>
	/// The file of the history of a workspace
	/// </summary>
	/// <param name="rootDir">The root of the workspace</param>
	/// <returns>The file, which may not exist</returns>
	public static FileReference GetFile(DirectoryReference rootDir) => FileReference.Combine(UserSettings.GetConfigDir(rootDir), "sync-history.json");

	/// <summary>
	/// Reads the changes a workspace was synced to
	/// </summary>
	/// <param name="rootDir">The root of the workspace</param>
	/// <returns>The changes, the newest <see cref="MaxChanges"/> of them; empty when there's no history or it can't be read</returns>
	public static HashSet<int> Load(DirectoryReference rootDir)
	{
		FileReference file = GetFile(rootDir);
		try
		{
			if (FileReference.Exists(file))
			{
				using FileStream? stream = Open(file, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
				if (stream != null)
				{
					return [.. Trim(Read(stream))];
				}
			}
		}
		catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
		{
			// A history that can't be read only loses the marks of older syncs
		}
		return [];
	}

	/// <summary>
	/// Adds changes a workspace was synced to to its history. Other clients of the workspace can update the file at the same
	/// time, so it's read and written while it's open to this one only. The .ugs folder isn't created: creating it in a p4x
	/// virtual workspace that went offline would keep p4x from mounting the workspace on it.
	/// </summary>
	/// <param name="rootDir">The root of the workspace</param>
	/// <param name="newChanges">The changes the workspace was synced to; changes that aren't positive are left out</param>
	/// <returns>The changes of the history, oldest first, the newest <see cref="MaxChanges"/> of them, including the new ones
	/// even when the file couldn't be read or written</returns>
	public static List<int> Add(DirectoryReference rootDir, IEnumerable<int> newChanges)
	{
		List<int> changes = Trim(newChanges);

		FileReference file = GetFile(rootDir);
		try
		{
			if (DirectoryReference.Exists(file.Directory))
			{
				using FileStream? stream = Open(file, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
				if (stream != null)
				{
					List<int> previousChanges = Read(stream);
					changes = Trim(previousChanges.Concat(changes));
					if (!changes.SequenceEqual(previousChanges))
					{
						stream.Position = 0;
						stream.Write(Utility.SerializeJson(new SyncHistoryFile { Changes = changes }));
						stream.SetLength(stream.Position);
					}
				}
			}
		}
		catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
		{
			// The marks only won't survive a restart
		}
		return changes;
	}

	/// <summary>
	/// Opens the file, waiting while another client has it open for an update
	/// </summary>
	/// <param name="file">The file</param>
	/// <param name="mode">How to open it</param>
	/// <param name="access">The access to it</param>
	/// <param name="share">The access other clients keep to it</param>
	/// <returns>The open file, or null when another client kept it open</returns>
	static FileStream? Open(FileReference file, FileMode mode, FileAccess access, FileShare share)
	{
		for (int attempt = 1; ; attempt++)
		{
			try
			{
				return FileReference.Open(file, mode, access, share);
			}
			catch (IOException ex) when ((ex.HResult & 0xffff) == ErrorSharingViolation)
			{
				if (attempt >= MaxOpenAttempts)
				{
					return null;
				}
				Thread.Sleep(10);
			}
		}
	}

	/// <summary>
	/// Reads the changes of the file
	/// </summary>
	/// <param name="stream">The open file</param>
	/// <returns>The changes, empty when the file is empty or isn't a history</returns>
	static List<int> Read(FileStream stream)
	{
		byte[] buffer = new byte[stream.Length];
		stream.ReadExactly(buffer);
		return (buffer.Length == 0) ? [] : (Utility.TryDeserializeJson<SyncHistoryFile>(buffer)?.Changes ?? []);
	}

	/// <summary>
	/// Sorts changes, without the ones that aren't positive or are there twice, and keeps the newest <see cref="MaxChanges"/>
	/// </summary>
	/// <param name="changes">The changes</param>
	/// <returns>The changes, oldest first</returns>
	static List<int> Trim(IEnumerable<int> changes)
	{
		List<int> sortedChanges = changes.Where(x => x > 0).Distinct().Order().ToList();
		if (sortedChanges.Count > MaxChanges)
		{
			sortedChanges.RemoveRange(0, sortedChanges.Count - MaxChanges);
		}
		return sortedChanges;
	}
}
