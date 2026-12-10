// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// UGS's own configuration (the UnrealGameSync.ini files) for workspaces in Lore mode. Perforce mode reads these from the depot at
	/// head, including the platform extension files that a sync filter leaves out (they define the platforms' sync categories). Lore
	/// mode keeps a small instance in the shared store whose view holds just those files, synced to the mirror's latest revision, and
	/// reads them from there.
	/// </summary>
	public static class LoreConfigFiles
	{
		/// <summary>
		/// Patterns for the config files of a project, relative to the stream root, in the order Perforce mode reads them
		/// </summary>
		/// <param name="projectPath">Project path relative to the stream root, eg. /MyGame/MyGame.uproject</param>
		public static List<string> GetPatterns(string projectPath) => Utility.GetDepotConfigPaths("/Engine", projectPath, String.Empty);

		/// <summary>
		/// View for the config instance: nothing but the config files
		/// </summary>
		public static List<string> GetView(string projectPath)
		{
			List<string> view = new List<string> { "**" };
			view.AddRange(GetPatterns(projectPath).Select(x => "!" + x));
			return view;
		}

		/// <summary>
		/// The config instance for a project
		/// </summary>
		public static DirectoryReference GetInstanceDir(DirectoryReference storeDir, LoreWorkspaceSettings settings, string projectPath)
		{
			string hash = Sha1Hash.Compute(Encoding.UTF8.GetBytes(projectPath.ToUpperInvariant())).ToString().Substring(0, 8);
			return DirectoryReference.Combine(LoreSync.GetMonitorRoot(storeDir), $"{LoreSync.GetRepositoryKey(settings.Remote)}-{settings.Branch}-config-{hash}");
		}

		/// <summary>
		/// How often syncs refresh the config instance. A Lore sync has a fixed cost of a couple of seconds even for a 14-file view, and
		/// config changes rarely matter within minutes.
		/// </summary>
		public static TimeSpan RefreshInterval { get; set; } = TimeSpan.FromMinutes(10);

		static FileReference GetStampFile(DirectoryReference instanceDir) => new FileReference(instanceDir.FullName + ".updated");

		/// <summary>
		/// Brings the config instance to a revision (the mirror's latest, to match Perforce mode reading the depot at head), creating it if
		/// needed. An existing instance is left alone if it was refreshed within <see cref="RefreshInterval"/>, unless <paramref name="force"/>.
		/// </summary>
		public static async Task UpdateAsync(LoreCli cli, DirectoryReference storeDir, LoreWorkspaceSettings settings, string projectPath, string revision, CancellationToken cancellationToken, bool force = false)
		{
			using PerfTraceScope trace = PerfTrace.Phase("lore_config_update");
			DirectoryReference instanceDir = GetInstanceDir(storeDir, settings, projectPath);
			LoreCli instance = cli.ForInstance(instanceDir);
			FileReference stampFile = GetStampFile(instanceDir);
			if (DirectoryReference.Exists(DirectoryReference.Combine(instanceDir, ".lore")))
			{
				if (!force && FileReference.Exists(stampFile) && DateTime.UtcNow - FileReference.GetLastWriteTimeUtc(stampFile) < RefreshInterval)
				{
					trace.Set("action", "recent");
					return;
				}
				LoreInstanceState state = await instance.GetStateAsync(cancellationToken);
				if (state.Revision != revision)
				{
					trace.Set("action", "sync");
					await instance.SyncAsync(revision, true, null, null, cancellationToken);
				}
				await FileReference.WriteAllTextAsync(stampFile, revision, cancellationToken);
				return;
			}

			trace.Set("action", "clone");
			await LoreSync.EnsureSharedStoreAsync(cli, storeDir, settings.Remote, cancellationToken);
			FileReference viewFile = FileReference.Combine(LoreSync.GetMonitorRoot(storeDir), $"config-{Guid.NewGuid():N}.view");
			DirectoryReference.CreateDirectory(viewFile.Directory);
			await FileReference.WriteAllTextAsync(viewFile, LoreViewBuilder.Format(GetView(projectPath)), cancellationToken);
			try
			{
				await cli.CloneAsync(settings.Remote, instanceDir, viewFile, revision, null, false, storeDir, null, cancellationToken);
			}
			finally
			{
				FileUtils.ForceDeleteFile(viewFile);
			}
			await FileReference.WriteAllTextAsync(stampFile, revision, cancellationToken);
		}

		/// <summary>
		/// The config files in a folder laid out like the stream, in the order Perforce mode reads them: each pattern in turn, matches sorted
		/// </summary>
		public static List<string> FindFiles(DirectoryReference rootDir, string projectPath)
		{
			List<string> files = new List<string>();
			foreach (string pattern in GetPatterns(projectPath))
			{
				List<string> matches = new List<string> { String.Empty };
				foreach (string segment in pattern.Trim('/').Split('/'))
				{
					List<string> next = new List<string>();
					foreach (string match in matches)
					{
						if (segment == "*")
						{
							DirectoryInfo dir = new DirectoryInfo(Path.Combine(rootDir.FullName, match));
							if (dir.Exists)
							{
								next.AddRange(dir.EnumerateDirectories().Select(x => (match.Length > 0) ? $"{match}/{x.Name}" : x.Name).OrderBy(x => x, StringComparer.OrdinalIgnoreCase));
							}
						}
						else
						{
							next.Add((match.Length > 0) ? $"{match}/{segment}" : segment);
						}
					}
					matches = next;
				}
				files.AddRange(matches.Where(x => File.Exists(Path.Combine(rootDir.FullName, x))));
			}
			return files.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
		}

		/// <summary>
		/// Reads the project's UGS configuration as Perforce mode does (ConfigUtils.ReadProjectConfigFileAsync): every config file at the
		/// mirror's latest revision, or the workspace's copy for files that are writable (being edited). Creates the config instance if needed.
		/// </summary>
		public static async Task<ConfigFile> ReadProjectConfigFileAsync(ProjectInfo project, LoreWorkspaceSettings settings, ILogger logger, CancellationToken cancellationToken)
		{
			FileReference? executable = LoreCli.FindExecutable();
			string projectPath = project.BranchPath + project.ProjectPath;
			DirectoryReference storeDir = LoreSync.GetSharedStoreDir(project.LocalRootPath, settings);
			DirectoryReference instanceDir = GetInstanceDir(storeDir, settings, projectPath);
			if (executable != null && !DirectoryReference.Exists(DirectoryReference.Combine(instanceDir, ".lore")))
			{
				try
				{
					LoreCli cli = new LoreCli(executable, null, logger);
					LoreRevisionIndex index = await LoreSync.OpenIndexAsync(cli, storeDir, settings, logger, cancellationToken);
					if (index.Newest != null)
					{
						await UpdateAsync(cli, storeDir, settings, projectPath, index.Newest.Value.Signature, cancellationToken);
					}
				}
				catch (Exception ex) when (ex is LoreException or IOException or UnauthorizedAccessException)
				{
					logger.LogWarning("Couldn't fetch UGS's config files from the Lore mirror ({Message}); using the workspace's copies.", ex.Message);
				}
			}

			List<FileReference> files = new List<FileReference>();
			if (DirectoryReference.Exists(DirectoryReference.Combine(instanceDir, ".lore")))
			{
				foreach (string relativeFile in FindFiles(instanceDir, projectPath))
				{
					// Files being edited in the workspace are read from the workspace, as Perforce mode does for files open for edit
					FileReference localFile = FileReference.Combine(project.LocalRootPath, relativeFile);
					bool edited = FileReference.Exists(localFile) && (File.GetAttributes(localFile.FullName) & FileAttributes.ReadOnly) == 0;
					files.Add(edited ? localFile : FileReference.Combine(instanceDir, relativeFile));
				}
			}
			else
			{
				// No copy of the mirror's config files: the workspace's are the best there is (platform files outside the filter are missing)
				files.AddRange(FindFiles(project.LocalRootPath, projectPath).Select(x => FileReference.Combine(project.LocalRootPath, x)));
			}

			ConfigFile projectConfig = new ConfigFile();
			foreach (FileReference file in files)
			{
				try
				{
					string[] lines = await File.ReadAllLinesAsync(file.FullName, cancellationToken);
					projectConfig.Parse(lines, project.ProjectIdentifier);
					logger.LogDebug("Read config file from {FileName}", file);
				}
				catch (Exception ex) when (ex is not OperationCanceledException)
				{
					logger.LogInformation(ex, "Failed to read config file from {FileName}", file);
				}
			}

			LoreWorkspace.SkipConfigInjection(projectConfig, project, logger);
			return projectConfig;
		}
	}
}
