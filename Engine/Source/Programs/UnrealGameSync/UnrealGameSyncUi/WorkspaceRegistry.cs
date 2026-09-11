// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealGameSync;

namespace UnrealGameSyncUi
{
	/// <summary>
	/// The set of projects this front end knows about, and which one is showing.
	///
	/// A UGS workspace is identified by its root directory: the settings live in &lt;root&gt;/.ugs/settings.json
	/// and name one project, so root directory and project are one and the same here. The list is kept in
	/// the global settings' OpenProjects, which is what the WinForms client's tab strip reads, so a project
	/// initialised from either front end shows up in both.
	///
	/// Only one ChangeMonitor runs at a time. Activating a project disposes the old monitor and starts a
	/// new one, rather than polling every project at once: each monitor holds a Perforce connection and
	/// wakes every 30 seconds, and only the visible project's rows are ever drawn.
	/// </summary>
	sealed class WorkspaceRegistry : IAsyncDisposable
	{
		/// <summary>
		/// The settings and monitor belonging to the project currently showing. Handed out as a unit so that
		/// a request cannot pick up the settings of one project and the monitor of another.
		/// </summary>
		public sealed record ActiveWorkspace(UserWorkspaceSettings Settings, ChangeMonitor Monitor);

		/// <summary>
		/// One entry in the tab strip. Everything here comes from the project's own settings file, so
		/// listing projects costs no Perforce calls.
		/// </summary>
		public sealed record ProjectEntry(
			string RootDir,
			string Name,
			string ClientName,
			string ProjectPath,
			string ClientProject,
			bool Active);

		readonly HttpClient _httpClient;
		readonly ILoggerFactory _loggerFactory;
		readonly ILogger _logger;
		readonly UserSettings _globalSettings;

		readonly object _lockObject = new object();

		/// <summary>
		/// Known workspace roots, in the order they are shown. Insertion order is kept deliberately, so
		/// that activating a project does not reorder the tabs under the pointer.
		/// </summary>
		readonly List<DirectoryReference> _roots = new List<DirectoryReference>();

		/// <summary>
		/// Null when no project is open, which is what a first run looks like before anything has been
		/// initialised. Endpoints that need a project are answered with a 409 in that state rather than
		/// each having to cope with it; see the guard in Program.Main.
		/// </summary>
		ActiveWorkspace? _active;

		public WorkspaceRegistry(UserWorkspaceSettings? initialSettings, UserSettings globalSettings, HttpClient httpClient, ILoggerFactory loggerFactory)
		{
			_httpClient = httpClient;
			_loggerFactory = loggerFactory;
			_logger = loggerFactory.CreateLogger("Projects");
			_globalSettings = globalSettings;

			// Anything recorded by 'ugs init', from either front end, on this machine.
			foreach (UserSelectedProjectSettings project in _globalSettings.OpenProjects.Concat(_globalSettings.RecentProjects))
			{
				DirectoryReference? root = TryFindWorkspaceRoot(project.LocalPath);
				if (root != null)
				{
					AddRoot(root);
				}
			}

			if (initialSettings != null)
			{
				// The workspace the process was started in wins, and goes last if it is not already known.
				// It may be absent from the lists above: 'ugs init' only started recording projects off
				// Windows recently, so an older workspace has nothing on record.
				AddRoot(initialSettings.RootDir);
				_active = new ActiveWorkspace(initialSettings, CreateMonitor(initialSettings));
				Record(initialSettings);
			}
			else
			{
				// Started somewhere with no workspace above it - from a desktop launcher, say. Fall back on
				// the most recently recorded project, so the window opens where it was left rather than
				// empty. Walking backwards because Record appends.
				for (int idx = _roots.Count - 1; idx >= 0 && _active == null; idx--)
				{
					UserWorkspaceSettings? settings = TryLoadSettings(_roots[idx]);
					if (settings != null)
					{
						_active = new ActiveWorkspace(settings, CreateMonitor(settings));
					}
				}
			}
		}

		public ActiveWorkspace? Current
		{
			get
			{
				lock (_lockObject)
				{
					return _active;
				}
			}
		}

		public void Start()
		{
			Current?.Monitor.Start();
		}

		/// <summary>
		/// The tab strip's contents. Each root is re-read rather than cached, so a project whose settings
		/// have been rewritten - by 'ugs init' in a terminal, say - shows its new name, and one whose
		/// workspace has been deleted drops out of the list instead of lingering.
		/// </summary>
		public List<ProjectEntry> GetProjects()
		{
			List<DirectoryReference> roots;
			DirectoryReference? activeRoot;
			lock (_lockObject)
			{
				roots = new List<DirectoryReference>(_roots);
				activeRoot = _active?.Settings.RootDir;
			}

			List<ProjectEntry> entries = new List<ProjectEntry>();
			List<DirectoryReference> missing = new List<DirectoryReference>();
			foreach (DirectoryReference root in roots)
			{
				UserWorkspaceSettings? settings = TryLoadSettings(root);
				if (settings == null)
				{
					missing.Add(root);
					continue;
				}
				entries.Add(CreateEntry(settings, root == activeRoot));
			}

			if (missing.Count > 0)
			{
				lock (_lockObject)
				{
					// Never drop the active project: it is on screen, and its settings file being
					// unreadable for one poll is not a reason to take its tab away.
					missing.RemoveAll(x => x == _active?.Settings.RootDir);
					_roots.RemoveAll(x => missing.Contains(x));
				}
			}

			return entries;
		}

		/// <summary>
		/// Shows the project at the given root, replacing the running monitor. The old monitor is disposed
		/// outside the lock, since disposing it waits for its poll to unwind.
		/// </summary>
		public async Task<string?> ActivateAsync(DirectoryReference rootDir)
		{
			UserWorkspaceSettings? settings = TryLoadSettings(rootDir);
			if (settings == null)
			{
				return $"No UGS workspace at {rootDir}. Run 'ugs init' there first.";
			}

			lock (_lockObject)
			{
				if (_active?.Settings.RootDir == rootDir)
				{
					// Already showing, so leave the running monitor alone rather than restarting it and
					// throwing away a list the page is looking at.
					return null;
				}
			}

			ChangeMonitor monitor = CreateMonitor(settings);
			ChangeMonitor? previous;
			lock (_lockObject)
			{
				previous = _active?.Monitor;
				_active = new ActiveWorkspace(settings, monitor);
				AddRoot(rootDir);
			}

			monitor.Start();
			if (previous != null)
			{
				// Outside the lock: disposing waits for the old monitor's poll to unwind, which can take as
				// long as a Perforce query.
				await previous.DisposeAsync();
			}
			_logger.LogInformation("Switched to {ClientProject}", settings.ClientProjectPath);
			return null;
		}

		/// <summary>
		/// Adds an already-initialised workspace to the list. Returns an error message, or null on success.
		/// </summary>
		public string? Add(DirectoryReference rootDir)
		{
			UserWorkspaceSettings? settings = TryLoadSettings(rootDir);
			if (settings == null)
			{
				return $"No UGS workspace at {rootDir}. Run 'ugs init' there first.";
			}

			lock (_lockObject)
			{
				AddRoot(rootDir);
			}
			Record(settings);
			return null;
		}

		/// <summary>
		/// Takes the project out of the tab strip and off the recorded lists. The workspace itself and its
		/// .ugs directory are left alone - this forgets the project, it does not delete anything.
		/// </summary>
		public string? Remove(DirectoryReference rootDir)
		{
			lock (_lockObject)
			{
				if (_active?.Settings.RootDir == rootDir)
				{
					return "That project is currently open. Switch to another one first.";
				}
				if (!_roots.Remove(rootDir))
				{
					return $"{rootDir} is not in the project list.";
				}
			}

			_globalSettings.OpenProjects.RemoveAll(x => TryFindWorkspaceRoot(x.LocalPath) == rootDir);
			_globalSettings.RecentProjects.RemoveAll(x => TryFindWorkspaceRoot(x.LocalPath) == rootDir);
			_globalSettings.Save(_logger);
			return null;
		}

		/// <summary>
		/// Walks up from a directory looking for a UGS workspace, the way the CLI locates one. Used both for
		/// the workspace the process starts in and for a path typed into the Add Project dialog.
		/// </summary>
		public static DirectoryReference? TryFindWorkspaceRoot(string? path)
		{
			if (String.IsNullOrWhiteSpace(path))
			{
				return null;
			}

			DirectoryReference? dir;
			try
			{
				// A path naming the project file itself is the common case, both from the recorded lists and
				// from anything a user is likely to paste in.
				dir = File.Exists(path)
					? new FileReference(path).Directory
					: new DirectoryReference(path);
			}
			catch
			{
				return null;
			}

			for (; dir != null; dir = dir.ParentDirectory)
			{
				try
				{
					if (FileReference.Exists(UserWorkspaceSettings.GetConfigFile(dir)))
					{
						return dir;
					}
				}
				catch
				{
					// Guard against directories we cannot read, eg. /Users/.ugs
				}
			}
			return null;
		}

		public async ValueTask DisposeAsync()
		{
			ChangeMonitor? monitor = Current?.Monitor;
			if (monitor != null)
			{
				await monitor.DisposeAsync();
			}
		}

		/// <summary>
		/// Callers must hold the lock. Keeps the list distinct without reordering it.
		/// </summary>
		void AddRoot(DirectoryReference rootDir)
		{
			if (!_roots.Contains(rootDir))
			{
				_roots.Add(rootDir);
			}
		}

		ChangeMonitor CreateMonitor(UserWorkspaceSettings settings)
		{
			return new ChangeMonitor(settings, _httpClient, _loggerFactory.CreateLogger("Changes"));
		}

		static UserWorkspaceSettings? TryLoadSettings(DirectoryReference rootDir)
		{
			try
			{
				return UserWorkspaceSettings.TryLoad(rootDir, out UserWorkspaceSettings? settings) ? settings : null;
			}
			catch
			{
				return null;
			}
		}

		static ProjectEntry CreateEntry(UserWorkspaceSettings settings, bool active)
		{
			return new ProjectEntry(
				settings.RootDir.FullName,
				GetDisplayName(settings),
				settings.ClientName,
				settings.ProjectPath,
				settings.ClientProjectPath,
				active);
		}

		/// <summary>
		/// The tab label: the project file's base name, matching the WinForms client's TabLabels.ProjectFile.
		/// A branch-level workspace - one opened on a .uprojectdirs rather than a project - has no useful
		/// name of its own, so it takes the client's.
		/// </summary>
		static string GetDisplayName(UserWorkspaceSettings settings)
		{
			string path = settings.ProjectPath ?? String.Empty;
			int slash = path.LastIndexOf('/');
			string file = slash >= 0 ? path.Substring(slash + 1) : path;
			int dot = file.LastIndexOf('.');
			string name = (dot > 0) ? file.Substring(0, dot) : file;

			return file.EndsWith(".uprojectdirs", StringComparison.OrdinalIgnoreCase) || name.Length == 0
				? settings.ClientName
				: name;
		}

		/// <summary>
		/// Puts the project on the lists 'ugs init' writes, so it survives a restart and shows up in the
		/// WinForms client too. LocalProjectPath is not persisted in the settings file, so it is rebuilt
		/// from the root and the client-relative project path.
		/// </summary>
		void Record(UserWorkspaceSettings settings)
		{
			string clientPath = settings.ClientProjectPath;
			if (_globalSettings.OpenProjects.Any(x => String.Equals(x.ClientPath, clientPath, StringComparison.OrdinalIgnoreCase)))
			{
				return;
			}

			string localPath = FileReference.Combine(settings.RootDir, (settings.ProjectPath ?? String.Empty).TrimStart('/')).FullName;
			UserSelectedProjectSettings project =
				new UserSelectedProjectSettings(null, null, UserSelectedProjectType.Client, clientPath, localPath);

			_globalSettings.OpenProjects.Add(project);
			_globalSettings.RecentProjects.RemoveAll(x => String.Equals(x.ClientPath, clientPath, StringComparison.OrdinalIgnoreCase));
			_globalSettings.RecentProjects.Add(project);
			_globalSettings.Save(_logger);
		}
	}
}
