// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.IO;
using System.Linq;
using System.Threading;
using EpicGames.Core;

namespace UnrealGameSync
{
	/// <summary>
	/// The current workspace state. Use <see cref="WorkspaceStateWrapper"/> to access state for a workspace.
	/// </summary>
	public class WorkspaceState
	{
		// **********************************************************************
		//
		// NOTE: UPDATE CopyFrom() BELOW WHEN ADDING ANY PROPERTIES TO THIS CLASS
		//
		// **********************************************************************

		// Cached state about the project, configured using UserWorkspaceSettings and taken from computed values in ProjectInfo. Assumed valid unless manually updated.
		public long SettingsTimeUtc { get; set; }
		public string ClientName { get; set; } = String.Empty;
		public string BranchPath { get; set; } = String.Empty;
		public string ProjectPath { get; set; } = String.Empty;
		public string? StreamName { get; set; }

		public bool StreamSwitched { get; set; } = false; // Whether the stream has been switched since the last sync

		public string ProjectIdentifier { get; set; } = String.Empty; // Should be fully reset if this changes
		public bool IsEnterpriseProject { get; set; }

		// Settings for the currently synced project in this workspace. CurrentChangeNumber is only valid for this workspace if CurrentProjectPath is the current project.
		public int CurrentChangeNumber { get; set; } = -1;
		public int CurrentCodeChangeNumber { get; set; } = -1;
		public string? CurrentSyncFilterHash { get; set; }
		public List<int> AdditionalChangeNumbers { get; init; } = new List<int>();

		// Settings for the last attempted sync. These values are set to persist error messages between runs.
		public int LastSyncChangeNumber { get; set; }
		public WorkspaceUpdateResult LastSyncResult { get; set; }
		public string? LastSyncResultMessage { get; set; }
		public DateTime? LastSyncTime { get; set; }
		public int LastSyncDurationSeconds { get; set; }

		// What finishing the last sync records once the files it left to resolve are resolved, if it had nothing else left to do
		public PendingSyncCompletion? PendingSyncCompletion { get; set; }

		// The last successful build, regardless of whether a failed sync has happened in the meantime. Used to determine whether to force a clean due to entries in the project config file.
		public int LastBuiltChangeNumber { get; set; }

		// The path of the last synced editor archive
		public string LastSyncEditorArchive { get; set; } = "0";

		// Expanded archives in the workspace
		public HashSet<string> ExpandedArchiveTypes { get; init; } = new HashSet<string>(StringComparer.Ordinal);

		// The changes that we're regressing at the moment
		public List<BisectEntry> BisectChanges { get; init; } = new List<BisectEntry>();

		public void UpdateCachedProjectInfo(ProjectInfo projectInfo, long settingsTimeUtc)
		{
			SettingsTimeUtc = settingsTimeUtc;

			ClientName = projectInfo.ClientName;
			BranchPath = projectInfo.BranchPath;
			ProjectPath = projectInfo.ProjectPath;
			StreamName = projectInfo.StreamName;
			ProjectIdentifier = projectInfo.ProjectIdentifier;
			IsEnterpriseProject = projectInfo.IsEnterpriseProject;
		}

		public bool IsValid(ProjectInfo projectInfo)
		{
			return ProjectIdentifier.Equals(projectInfo.ProjectIdentifier, StringComparison.OrdinalIgnoreCase);
		}

		public void ResetForProject(ProjectInfo projectInfo)
		{
			if (!IsValid(projectInfo))
			{
				CopyFrom(new WorkspaceState());
				UpdateCachedProjectInfo(projectInfo, 0);
			}
		}

		public void CopyFrom(WorkspaceState other)
		{
			SettingsTimeUtc = other.SettingsTimeUtc;
			ClientName = other.ClientName;
			BranchPath = other.BranchPath;
			ProjectPath = other.ProjectPath;
			StreamName = other.StreamName;

			ProjectIdentifier = other.ProjectIdentifier;
			IsEnterpriseProject = other.IsEnterpriseProject;

			CurrentChangeNumber = other.CurrentChangeNumber;
			CurrentCodeChangeNumber = other.CurrentCodeChangeNumber;
			CurrentSyncFilterHash = other.CurrentSyncFilterHash;
			AdditionalChangeNumbers.Clear();
			AdditionalChangeNumbers.AddRange(other.AdditionalChangeNumbers);

			StreamSwitched = other.StreamSwitched;

			LastSyncChangeNumber = other.LastSyncChangeNumber;
			LastSyncResult = other.LastSyncResult;
			LastSyncResultMessage = other.LastSyncResultMessage;
			LastSyncTime = other.LastSyncTime;
			LastSyncDurationSeconds = other.LastSyncDurationSeconds;
			PendingSyncCompletion = other.PendingSyncCompletion;

			LastBuiltChangeNumber = other.LastBuiltChangeNumber;

			LastSyncEditorArchive = other.LastSyncEditorArchive;

			ExpandedArchiveTypes.Clear();
			ExpandedArchiveTypes.UnionWith(other.ExpandedArchiveTypes);

			BisectChanges.Clear();
			BisectChanges.AddRange(other.BisectChanges);
		}

		public void SetBisectState(int change, BisectState state)
		{
			BisectEntry? entry = BisectChanges.FirstOrDefault(x => x.Change == change);
			if (entry == null)
			{
				entry = new BisectEntry();
				entry.Change = change;
				BisectChanges.Add(entry);
			}
			entry.State = state;
		}

		/// <summary>
		/// Attempts to read the state cached for a workspace, without monitoring it for changes. Use
		/// <see cref="WorkspaceStateWrapper"/> instead if the state needs to be modified.
		/// </summary>
		public static bool TryLoad(DirectoryReference rootDir, [NotNullWhen(true)] out WorkspaceState? state)
		{
			return Utility.TryLoadJson(WorkspaceStateWrapper.GetConfigFile(rootDir), out state);
		}

		public void SetLastSyncState(WorkspaceUpdateResult result, WorkspaceUpdateContext context, string statusMessage)
		{
			LastSyncChangeNumber = context.ChangeNumber;
			LastSyncResult = result;
			LastSyncResultMessage = statusMessage;
			LastSyncTime = DateTime.UtcNow;
			LastSyncDurationSeconds = (int)(LastSyncTime.Value - context.StartTime).TotalSeconds;
		}

		/// <summary>
		/// Marks the workspace as synced by the last sync, which stopped because files needed resolving, now that they are resolved.
		/// Only a sync that had nothing else left to do saved what to record; the time and duration of the sync are kept. The workspace
		/// must still be where that sync left it: on the same stream, at the changelist it was at when the sync stopped.
		/// </summary>
		/// <returns>What was recorded, or null when the last sync didn't stop on files to resolve, had more left to do, or the workspace
		/// has changed since</returns>
		public PendingSyncCompletion? CompleteSyncAfterResolve()
		{
			PendingSyncCompletion? completion = PendingSyncCompletion;
			if (completion == null || LastSyncResult != WorkspaceUpdateResult.FilesToResolve || LastSyncChangeNumber != completion.ChangeNumber
				|| CurrentChangeNumber != completion.StoppedAtChangeNumber || !String.Equals(StreamName, completion.StreamName, StringComparison.OrdinalIgnoreCase))
			{
				return null;
			}

			if (completion.SingleChange)
			{
				if (!AdditionalChangeNumbers.Contains(completion.ChangeNumber))
				{
					AdditionalChangeNumbers.Add(completion.ChangeNumber);
				}
			}
			else
			{
				CurrentChangeNumber = completion.ChangeNumber;
				CurrentCodeChangeNumber = completion.CodeChangeNumber;
			}
			// The message a finished sync leaves ('ugs status' reads a sync without one as no sync)
			LastSyncResult = WorkspaceUpdateResult.Success;
			LastSyncResultMessage = "Update succeeded";
			PendingSyncCompletion = null;
			return completion;
		}
	}

	/// <summary>
	/// Read-only wrapper around <see cref="WorkspaceState"/>. To modify state, use <see cref="WorkspaceStateWrapper.Modify(Action{WorkspaceState})"/>.
	/// </summary>
	public class ReadOnlyWorkspaceState
	{
		readonly WorkspaceState _inner;

		public long SettingsTimeUtc => _inner.SettingsTimeUtc;
		public string ClientName => _inner.ClientName;
		public string BranchPath => _inner.BranchPath;
		public string ProjectPath => _inner.ProjectPath;
		public string? StreamName => _inner.StreamName;
		public bool StreamSwitched => _inner.StreamSwitched;
		public string ProjectIdentifier => _inner.ProjectIdentifier;
		public bool IsEnterpriseProject => _inner.IsEnterpriseProject;

		// Settings for the currently synced project in this workspace. CurrentChangeNumber is only valid for this workspace if CurrentProjectPath is the current project.
		public int CurrentChangeNumber => _inner.CurrentChangeNumber;
		public int CurrentCodeChangeNumber => _inner.CurrentCodeChangeNumber;
		public string? CurrentSyncFilterHash => _inner.CurrentSyncFilterHash;
		public IReadOnlyList<int> AdditionalChangeNumbers => _inner.AdditionalChangeNumbers;

		// Settings for the last attempted sync. These values are set to persist error messages between runs.
		public int LastSyncChangeNumber => _inner.LastSyncChangeNumber;
		public WorkspaceUpdateResult LastSyncResult => _inner.LastSyncResult;
		public string? LastSyncResultMessage => _inner.LastSyncResultMessage;
		public DateTime? LastSyncTime => _inner.LastSyncTime;
		public int LastSyncDurationSeconds => _inner.LastSyncDurationSeconds;
		public PendingSyncCompletion? PendingSyncCompletion => _inner.PendingSyncCompletion;

		// The last successful build, regardless of whether a failed sync has happened in the meantime. Used to determine whether to force a clean due to entries in the project config file.
		public int LastBuiltChangeNumber => _inner.LastBuiltChangeNumber;

		// The path of the last synced editor archive
		public string LastSyncEditorArchive => _inner.LastSyncEditorArchive;

		// Expanded archives in the workspace
		public IReadOnlySet<string> ExpandedArchiveTypes { get; }

		// The changes that we're regressing at the moment
		public IReadOnlyList<BisectEntry> BisectChanges => _inner.BisectChanges;

		internal ReadOnlyWorkspaceState(WorkspaceState inner)
		{
			_inner = inner;
			ExpandedArchiveTypes = new HashSet<string>(_inner.ExpandedArchiveTypes);
		}

		public ReadOnlyWorkspaceState ResetForProject(ProjectInfo projectInfo)
		{
			if (_inner.IsValid(projectInfo))
			{
				return this;
			}
			else
			{
				WorkspaceState state = new WorkspaceState();
				state.ResetForProject(projectInfo);
				return new ReadOnlyWorkspaceState(state);
			}
		}

		public WorkspaceState MutableCopy()
		{
			WorkspaceState state = new WorkspaceState();
			state.CopyFrom(_inner);
			return state;
		}
	}

	/// <summary>
	/// Monitors state of a workspace state file.
	/// </summary>
	public sealed class WorkspaceStateWrapper : IDisposable
	{
		/// <summary>
		/// Directory containing the config file
		/// </summary>
		public DirectoryReference RootDir { get; }

		/// <summary>
		/// Path to the modified file
		/// </summary>
		public FileReference File { get; }

		/// <summary>
		/// Current workspace state
		/// </summary>
		public ReadOnlyWorkspaceState Current { get; private set; }

		/// <summary>
		/// Callback for modifications to the workspace state
		/// </summary>
		public event Action<ReadOnlyWorkspaceState>? OnModified;

		readonly FileSystemWatcher _watcher;
		readonly Func<WorkspaceState> _createNew;

		/// <summary>
		/// Serializes the changes kept in memory while the workspace is offline, as the exclusive open of the file does otherwise
		/// </summary>
		readonly Lock _offlineLock = new Lock();

		/// <summary>
		/// Sends the notifications of <see cref="OnModified"/> one at a time (<see cref="NotifyModified"/>)
		/// </summary>
		readonly Lock _notifyLock = new Lock();

		/// <summary>
		/// Guards <see cref="_stateVersion"/> and the changes of <see cref="Current"/> that go with it
		/// </summary>
		readonly Lock _stateLock = new Lock();

		/// <summary>
		/// How many changes this instance made to the state, so that the watcher of the file can tell when its snapshot is older
		/// than the current state
		/// </summary>
		int _stateVersion;

		/// <summary>
		/// The contents of the file as this instance last read or wrote them, so that <see cref="Refresh"/> can tell when another
		/// process changed the file. Guarded by <see cref="_stateLock"/>.
		/// </summary>
		byte[] _fileContents = [];

		/// <summary>
		/// Whether the instance was disposed, after which the watcher of the file no longer reads it. Guarded by <see cref="_notifyLock"/>.
		/// </summary>
		bool _disposed;

		/// <summary>
		/// Constructor
		/// </summary>
		public WorkspaceStateWrapper(DirectoryReference rootDir, Func<WorkspaceState> createNew)
		{
			RootDir = rootDir;

			DirectoryReference configDir = UserSettings.GetConfigDir(rootDir);
			File = GetConfigFile(rootDir);

			UserSettings.CreateConfigDir(configDir);

			_watcher = new FileSystemWatcher(configDir.FullName, File.GetFileName());
			_watcher.NotifyFilter = NotifyFilters.LastWrite;
			_watcher.Changed += OnModifiedInternal;
			_watcher.Created += OnModifiedInternal;
			_watcher.Deleted += OnModifiedInternal;
			_watcher.EnableRaisingEvents = true;

			_createNew = createNew;

			Current = GetSnapshot(out byte[]? contents);
			_fileContents = contents ?? [];
		}

		/// <inheritdoc/>
		public void Dispose()
		{
			_watcher.Dispose();

			// Disposing the watcher doesn't wait for a callback that is running: wait for one reading the file, so that the file is
			// closed once this returns, and keep later ones from reading it
			lock (_notifyLock)
			{
				_disposed = true;
			}
		}

		/// <summary>
		/// Gets the path of the state file for a workspace
		/// </summary>
		public static FileReference GetConfigFile(DirectoryReference rootDir)
		{
			return FileReference.Combine(UserSettings.GetConfigDir(rootDir), "state.json");
		}

		/// <summary>
		/// Modify the current workspace state
		/// </summary>
		/// <param name="action">Action to be called with the state to be modified</param>
		public ReadOnlyWorkspaceState Modify(Action<WorkspaceState> action)
		{
			// The watcher of the file may not tell: the virtual drive of a p4x workspace raises no change notifications. Where it
			// does, the listeners hear of the change twice.
			ReadOnlyWorkspaceState state = ModifyFile(action);
			NotifyModified();
			return state;
		}

		/// <summary>
		/// Tells the listeners about the current state. One at a time, and with the state as it is then rather than as one change
		/// left it: changes made at the same time on other threads would otherwise reach the listeners out of order, and leave
		/// them with an older state.
		/// </summary>
		void NotifyModified()
		{
			lock (_notifyLock)
			{
				OnModified?.Invoke(Current);
			}
		}

		/// <summary>
		/// Modifies the state in the file, or in memory while the workspace is offline
		/// </summary>
		/// <param name="action">Action to be called with the state to be modified</param>
		/// <returns>The modified state</returns>
		ReadOnlyWorkspaceState ModifyFile(Action<WorkspaceState> action)
		{
			for (; ; )
			{
				try
				{
					using (FileStream stream = FileReference.Open(File, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None))
					{
						stream.Position = 0;
						WorkspaceState state = ReadState(stream, out _);
						action(state);

						byte[] contents = Utility.SerializeJson(state);
						stream.Position = 0;
						stream.Write(contents);
						stream.SetLength(stream.Position);

						return SetModifiedState(new ReadOnlyWorkspaceState(state), contents);
					}
				}
				catch (IOException ex) when ((ex.HResult & 0xffff) == ERROR_SHARING_VIOLATION)
				{
					Thread.Sleep(10);
				}
				catch (DirectoryNotFoundException) when (IsOffline())
				{
					// Creating the folder again would keep p4x from mounting the workspace on it; the change is kept in memory only,
					// under a lock in place of the file's
					lock (_offlineLock)
					{
						WorkspaceState state = Current.MutableCopy();
						action(state);
						return SetModifiedState(new ReadOnlyWorkspaceState(state), null);
					}
				}
			}
		}

		/// <summary>
		/// Whether the workspace is a p4x virtual workspace that went offline (<see cref="P4X.P4XWorkspace.IsOffline"/>), which
		/// took the folder of the state file with it
		/// </summary>
		/// <returns>True when the workspace is offline, false otherwise</returns>
		bool IsOffline() => P4X.P4XWorkspace.IsOffline(RootDir, null);

		/// <summary>
		/// Makes the state a change left the current one
		/// </summary>
		/// <param name="state">The state the change left</param>
		/// <param name="contents">What the change wrote to the file, or null when it was kept in memory only</param>
		/// <returns>The state</returns>
		ReadOnlyWorkspaceState SetModifiedState(ReadOnlyWorkspaceState state, byte[]? contents)
		{
			lock (_stateLock)
			{
				Current = state;
				_stateVersion++;
				if (contents != null)
				{
					_fileContents = contents;
				}
			}
			return state;
		}

		/// <summary>
		/// Reads the file again, and tells the listeners when another process changed it. For callers that can't rely on the
		/// watcher of the file: the virtual drive of a p4x workspace raises no change notifications.
		/// </summary>
		public void Refresh() => Reload(true);

		/// <summary>
		/// Called by the watcher of the file when it changes
		/// </summary>
		/// <param name="sender">The watcher</param>
		/// <param name="e">The change</param>
		void OnModifiedInternal(object sender, FileSystemEventArgs e)
		{
			try
			{
				Reload(false);
			}
			catch (IOException)
			{
				// Such as a folder deleted while the workspace isn't offline: an exception here would take down the process, and
				// the next change or refresh reads the file again
			}
		}

		/// <summary>
		/// Reads the file again and tells the listeners about the state
		/// </summary>
		/// <param name="onlyIfChanged">Whether to tell the listeners only when the file differs from what this instance last read or wrote</param>
		void Reload(bool onlyIfChanged)
		{
			lock (_notifyLock)
			{
				if (_disposed)
				{
					return;
				}

				// A change made here while the file is read leaves a newer state than the one read, which is kept
				int version;
				lock (_stateLock)
				{
					version = _stateVersion;
				}
				ReadOnlyWorkspaceState snapshot = GetSnapshot(out byte[]? contents);
				lock (_stateLock)
				{
					// A file nobody else changed leaves the current state alone, which may hold changes kept in memory only
					bool changed = contents != null && !contents.AsSpan().SequenceEqual(_fileContents);
					if (onlyIfChanged && !changed)
					{
						return;
					}
					if (version == _stateVersion)
					{
						Current = snapshot;
						if (contents != null)
						{
							_fileContents = contents;
						}
					}
				}
				OnModified?.Invoke(Current);
			}
		}

		const int ERROR_SHARING_VIOLATION = 32;

		/// <summary>
		/// Reads the state from the file
		/// </summary>
		/// <param name="contents">Receives the contents of the file, or null when the workspace is offline</param>
		/// <returns>The state in the file, or the current state while the workspace is offline</returns>
		private ReadOnlyWorkspaceState GetSnapshot(out byte[]? contents)
		{
			for (; ; )
			{
				try
				{
					using (FileStream stream = FileReference.Open(File, FileMode.OpenOrCreate, FileAccess.Read, FileShare.Read))
					{
						WorkspaceState state = ReadState(stream, out byte[] buffer);
						contents = buffer;
						return new ReadOnlyWorkspaceState(state);
					}
				}
				catch (IOException ex) when ((ex.HResult & 0xffff) == ERROR_SHARING_VIOLATION)
				{
					Thread.Sleep(10);
				}
				catch (DirectoryNotFoundException) when (Current != null && IsOffline())
				{
					contents = null;
					return Current;
				}
			}
		}

		/// <summary>
		/// Reads the state from an open file
		/// </summary>
		/// <param name="stream">The file</param>
		/// <param name="contents">Receives the contents of the file, which are empty when it could not be read whole</param>
		/// <returns>The state in the file, or a new state when the file is empty or not a state</returns>
		WorkspaceState ReadState(FileStream stream, out byte[] contents)
		{
			contents = [];
			if (stream.Length == 0)
			{
				return new WorkspaceState();
			}

			byte[] buffer = new byte[stream.Length];
			try
			{
				stream.ReadExactly(buffer);
			}
			catch (EndOfStreamException)
			{
				return _createNew();
			}
			contents = buffer;
			return Utility.TryDeserializeJson<WorkspaceState>(buffer) ?? _createNew();
		}
	}
}
