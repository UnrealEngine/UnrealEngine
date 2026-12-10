// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/// Tabs are identified by workspace root and project file. The CLI stores one selected project in
	/// &lt;root&gt;/.ugs/settings.json, so activating a tab updates that selection before starting its monitor.
	/// The global OpenProjects/RecentProjects lists retain each tab independently.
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

		sealed record ProjectKey(DirectoryReference RootDir, FileReference File);
		readonly List<ProjectKey> _projects = new List<ProjectKey>();

		/// <summary>
		/// Null when no project is open, which is what a first run looks like before anything has been
		/// initialised. Endpoints that need a project are answered with a 409 in that state rather than
		/// each having to cope with it; see the guard in Program.Main.
		/// </summary>
		ActiveWorkspace? _active;

		public WorkspaceRegistry(UserWorkspaceSettings? initialSettings, UserSettings globalSettings, HttpClient httpClient, ILoggerFactory loggerFactory, bool restoreUnlistedWorkspace = true)
		{
			_httpClient = httpClient;
			_loggerFactory = loggerFactory;
			_logger = loggerFactory.CreateLogger("Projects");
			_globalSettings = globalSettings;

			foreach (UserSelectedProjectSettings project in _globalSettings.OpenProjects.Concat(_globalSettings.RecentProjects))
			{
				DirectoryReference? root = TryFindWorkspaceRoot(project.LocalPath);
				if (root != null && project.LocalPath != null)
				{
					ProjectKey key = new ProjectKey(root, new FileReference(project.LocalPath));
					if (key.File.IsUnderDirectory(root))
					{
						AddKey(key);
					}
				}
			}

			ProjectKey? initialKey = initialSettings == null ? null : GetKey(initialSettings.RootDir, initialSettings.ProjectPath);
			if (initialKey != null && (restoreUnlistedWorkspace || _projects.Contains(initialKey)))
			{
				AddKey(initialKey);
				_active = new ActiveWorkspace(initialSettings!, CreateMonitor(initialSettings!));
				Record(initialSettings!);
			}
			else
			{
				for (int idx = _projects.Count - 1; idx >= 0 && _active == null; idx--)
				{
					UserWorkspaceSettings? settings = TryLoadSettings(_projects[idx]);
					if (settings != null && settings.Save(_logger))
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
		/// Reloads workspace options while preserving the project belonging to each tab.
		/// </summary>
		public List<ProjectEntry> GetProjects()
		{
			lock (_lockObject)
			{
				List<ProjectEntry> entries = new List<ProjectEntry>();
				foreach (ProjectKey key in _projects)
				{
					UserWorkspaceSettings? settings = TryLoadSettings(key);
					if (settings != null)
					{
						entries.Add(CreateEntry(settings, IsActive(key)));
					}
				}
				return entries;
			}
		}

		public async Task<string?> ActivateAsync(DirectoryReference rootDir, string? projectPath = null)
		{
			ProjectKey? key = GetKey(rootDir, projectPath);
			UserWorkspaceSettings? settings = key == null ? null : TryLoadSettings(key);
			if (settings == null)
			{
				return $"No UGS project at {rootDir} ({projectPath}).";
			}

			ChangeMonitor? previous;
			ChangeMonitor monitor;
			lock (_lockObject)
			{
				if (IsActive(key!))
				{
					return null;
				}
				// Sync/build/filter commands read this same file. Callers prevent tab changes during jobs.
				if (!settings.Save(_logger))
				{
					return $"Unable to save the selected project to {settings.ConfigFile}.";
				}
				monitor = CreateMonitor(settings);
				previous = _active?.Monitor;
				_active = new ActiveWorkspace(settings, monitor);
				AddKey(key!);
			}
			monitor.Start();
			if (previous != null)
			{
				await previous.DisposeAsync();
			}
			_logger.LogInformation("Switched to {ClientProject}", settings.ClientProjectPath);
			return null;
		}

		public string? Add(DirectoryReference rootDir, string? projectPath = null)
		{
			ProjectKey? key = GetKey(rootDir, projectPath);
			UserWorkspaceSettings? settings = key == null ? null : TryLoadSettings(key);
			if (settings == null)
			{
				return $"No UGS project at {rootDir} ({projectPath}).";
			}
			lock (_lockObject)
			{
				AddKey(key!);
				Record(settings);
			}
			return null;
		}

		/// <summary>
		/// Forgets one project without removing sibling tabs or deleting workspace files.
		/// </summary>
		public async Task<string?> RemoveAsync(DirectoryReference rootDir, string? projectPath = null)
		{
			ProjectKey? key = GetKey(rootDir, projectPath);
			ChangeMonitor? previous = null;
			ChangeMonitor? replacement = null;
			lock (_lockObject)
			{
				if (key == null || !_projects.Contains(key))
				{
					return $"{rootDir} ({projectPath}) is not in the project list.";
				}
				if (IsActive(key))
				{
					UserWorkspaceSettings? next = _projects.Where(x => x != key).Reverse()
						.Select(TryLoadSettings).FirstOrDefault(x => x != null);
					if (next != null && !next.Save(_logger))
					{
						return $"Unable to save the selected project to {next.ConfigFile}.";
					}
					previous = _active!.Monitor;
					replacement = next == null ? null : CreateMonitor(next);
					_active = next == null ? null : new ActiveWorkspace(next, replacement!);
				}
				_projects.Remove(key);
				bool Matches(UserSelectedProjectSettings project) => project.LocalPath != null && new FileReference(project.LocalPath) == key.File;
				_globalSettings.OpenProjects.RemoveAll(Matches);
				_globalSettings.RecentProjects.RemoveAll(Matches);
				_globalSettings.Save(_logger);
			}
			replacement?.Start();
			if (previous != null)
			{
				await previous.DisposeAsync();
			}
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

		void AddKey(ProjectKey key)
		{
			if (!_projects.Contains(key))
			{
				_projects.Add(key);
			}
		}

		bool IsActive(ProjectKey key) => _active != null && _active.Settings.RootDir == key.RootDir
			&& GetKey(_active.Settings.RootDir, _active.Settings.ProjectPath) == key;

		ChangeMonitor CreateMonitor(UserWorkspaceSettings settings) => new ChangeMonitor(settings, _httpClient, _loggerFactory.CreateLogger("Changes"));

		static ProjectKey? GetKey(DirectoryReference root, string? projectPath)
		{
			try
			{
				if (projectPath == null)
				{
					if (!UserWorkspaceSettings.TryLoad(root, out UserWorkspaceSettings? settings))
					{
						return null;
					}
					projectPath = settings.ProjectPath;
				}
				FileReference file = FileReference.Combine(root, projectPath.TrimStart('/'));
				return file.IsUnderDirectory(root) ? new ProjectKey(root, file) : null;
			}
			catch (ArgumentException)
			{
				return null;
			}
		}

		static UserWorkspaceSettings? TryLoadSettings(ProjectKey key)
		{
			try
			{
				if (!UserWorkspaceSettings.TryLoad(key.RootDir, out UserWorkspaceSettings? settings))
				{
					return null;
				}
				settings.ProjectPath = "/" + key.File.MakeRelativeTo(key.RootDir).Replace('\\', '/');
				settings.LocalProjectPath = key.File;
				return settings;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is ArgumentException)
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
