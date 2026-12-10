// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealGameSync.Lore;
using UnrealGameSync.P4X;

namespace UnrealGameSync
{
	partial class WorkspaceControl
	{
		/// <summary>
		/// How long the status panel trusts what it found of a p4x virtual workspace before looking again: the panel is drawn
		/// often, and the service mounts and unmounts workspaces rarely
		/// </summary>
		static readonly TimeSpan s_syncBackendRefreshInterval = TimeSpan.FromSeconds(10);

		/// <summary>
		/// The size the icon is read from its program at, larger than it's drawn so that it stays sharp at a high DPI
		/// </summary>
		const int SyncBackendIconSourceSize = 64;

		/// <summary>
		/// The icons of the programs that sync workspaces, by path, null for a program without one. Programs don't change their
		/// icon while UGS runs, and the status panel is only drawn on the UI thread.
		/// </summary>
		static readonly Dictionary<string, Image?> s_syncBackendIcons = new Dictionary<string, Image?>(StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// The program whose icon stands for Perforce, found once: P4V beside the p4 of the PATH, or that p4 when P4V isn't
		/// there; null when there's no p4
		/// </summary>
		static readonly Lazy<FileReference?> s_perforceIconExecutable = new Lazy<FileReference?>(() =>
		{
			FileReference? p4 = Program.GetPerforcePaths().Select(x => new FileReference(x)).FirstOrDefault();
			if (p4 == null)
			{
				return null;
			}
			FileReference p4v = FileReference.Combine(p4.Directory, "p4v.exe");
			return FileReference.Exists(p4v) ? p4v : p4;
		});

		/// <summary>
		/// How long a look at the workspace for p4x may take before the workspace counts as not responding: a p4x virtual drive
		/// whose service crashed or hung blocks every file call on its folder until the driver gives up on it
		/// </summary>
		static readonly TimeSpan s_p4xCheckTimeout = TimeSpan.FromSeconds(10);

		/// <summary>
		/// What the last look found of a p4x virtual workspace at the root of this workspace; null when it isn't one
		/// </summary>
		P4XWorkspaceInfo? _p4xInfo;

		/// <summary>
		/// Whether a look at the workspace finished, so that <see cref="_p4xInfo"/> says what the workspace is
		/// </summary>
		bool _p4xChecked;

		/// <summary>
		/// Whether the last look found the workspace offline (<see cref="P4XWorkspace.IsOffline"/>)
		/// </summary>
		bool _p4xOffline;

		/// <summary>
		/// Whether a look has taken longer than <see cref="s_p4xCheckTimeout"/>, which leaves the folder alone until it finishes
		/// </summary>
		bool _p4xNotResponding;

		/// <summary>
		/// The look in progress, on a thread of the pool so that a folder that doesn't answer can't block the UI; null when there's none
		/// </summary>
		System.Threading.Tasks.Task? _p4xCheckTask;

		/// <summary>
		/// When the look in progress started
		/// </summary>
		Stopwatch? _p4xCheckTimer;

		/// <summary>
		/// Adds the badge that says what syncs the workspace: P4 (Perforce), P4X (a virtual workspace of the p4x service) or Lore.
		/// P4 and P4X show the icon of their program when it has one, and their name otherwise; a P4X workspace that can't be
		/// synced shows what's wrong.
		/// </summary>
		/// <param name="line">The status line to add the badge to</param>
		/// <param name="theme">The theme of the application</param>
		void AddSyncBackendBadge(StatusLine line, ApplicationTheme theme)
		{
			if (LoreWorkspace.IsLoreMode(_workspaceSettings))
			{
				line.AddBadge("Lore", theme.ContentBadgeColor, null, "Syncs come from a Lore mirror of the stream");
				return;
			}

			if (_p4xNotResponding)
			{
				line.AddBadge("P4X (not responding)", theme.BuildFailureBadgeColor, null, $"{ProjectInfo.LocalRootPath} doesn't answer: the p4x service may have crashed or hung. UGS leaves the folder alone until it answers again.");
				return;
			}
			if (!_p4xChecked)
			{
				return;
			}

			P4XWorkspaceInfo? p4x = _p4xInfo;
			if (p4x == null)
			{
				AddIconOrBadge(line, s_perforceIconExecutable.Value, "P4", theme.BuildSkippedBadgeColor, "P4: syncs come from Perforce (p4 sync)");
			}
			else if (p4x.Problem != null)
			{
				line.AddBadge((p4x.Mount == null) ? "P4X (not mounted)" : "P4X (can't sync)", theme.BuildFailureBadgeColor, null, p4x.Problem);
			}
			else
			{
				string toolTip = $"P4X: a p4x virtual workspace ({p4x.Mount?.Id}) mounted on {p4x.Mount?.Root}. p4x syncs it, with the client view UGS writes from the sync filter to its p4x.clientview.txt";
				AddIconOrBadge(line, p4x.Executable, "P4X", theme.CodeBadgeColor, toolTip);
			}
		}

		/// <summary>
		/// Adds a badge with the icon of a program to a status line, or with its name when the program or its icon can't be found
		/// </summary>
		/// <param name="line">The status line</param>
		/// <param name="executable">The program, null when it wasn't found</param>
		/// <param name="name">The name on the badge</param>
		/// <param name="badgeColor">The color of the badge</param>
		/// <param name="toolTip">The tooltip of the icon or the badge</param>
		static void AddIconOrBadge(StatusLine line, FileReference? executable, string name, Color badgeColor, string toolTip)
		{
			Image? icon = (executable == null) ? null : GetSyncBackendIcon(executable);
			if (icon == null)
			{
				line.AddBadge(name, badgeColor, null, toolTip);
			}
			else
			{
				line.Add(new IconBadgeStatusElement(icon), toolTip);
			}
		}

		/// <summary>
		/// The icon of a program, read once
		/// </summary>
		/// <param name="executable">The program</param>
		/// <returns>The icon, or null when the program has none or can't be read</returns>
		static Image? GetSyncBackendIcon(FileReference executable)
		{
			if (!s_syncBackendIcons.TryGetValue(executable.FullName, out Image? image))
			{
				try
				{
					using Icon? icon = Icon.ExtractIcon(executable.FullName, 0, SyncBackendIconSourceSize);
					image = icon?.ToBitmap();
				}
				catch (Exception ex) when (ex is System.IO.IOException || ex is UnauthorizedAccessException || ex is ArgumentException)
				{
					image = null;
				}
				s_syncBackendIcons[executable.FullName] = image;
			}
			return image;
		}

		/// <summary>
		/// How often the timer of the looks at the workspace runs: it starts a look once <see cref="s_syncBackendRefreshInterval"/>
		/// passed since the last one, and notices a look that takes too long
		/// </summary>
		const int P4XTimerInterval = 2000;

		/// <summary>
		/// Starts looking at the workspace for p4x regularly (<see cref="PollP4X"/>), from the first tick of the timer, once the tab
		/// is set up
		/// </summary>
		void StartP4XOfflineChecks()
		{
			_p4xOfflineTimer = new System.Windows.Forms.Timer { Interval = P4XTimerInterval };
			_p4xOfflineTimer.Tick += (s, e) => PollP4X();
			_p4xOfflineTimer.Start();
		}

		/// <summary>
		/// Runs <see cref="PollP4X"/>
		/// </summary>
		System.Windows.Forms.Timer? _p4xOfflineTimer;

		/// <summary>
		/// When the last look finished; null before the first one
		/// </summary>
		Stopwatch? _p4xLastCheckTimer;

		/// <summary>
		/// Whether the tab was handed to the owner to show the workspace offline
		/// </summary>
		bool _p4xOfflineReported;

		/// <summary>
		/// Hands the tab to the owner again on a later look, when the owner couldn't show the workspace offline yet
		/// </summary>
		public void RetryP4XOffline()
		{
			if (!_isDisposing)
			{
				_p4xOfflineReported = false;
				_p4xOfflineTimer?.Start();
			}
		}

		/// <summary>
		/// Looks at the workspace for p4x on a thread of the pool: whether it's a p4x virtual workspace, and whether it went offline.
		/// Nothing here touches the folder on the UI thread: the folder of a virtual workspace whose service crashed or hung blocks
		/// every file call until the driver gives up on it. A look that takes longer than <see cref="s_p4xCheckTimeout"/> has the
		/// workspace shown as not responding until it finishes.
		/// </summary>
		void PollP4X()
		{
			if (_isDisposing)
			{
				return;
			}
			if (_p4xCheckTask != null)
			{
				if (!_p4xNotResponding && _p4xCheckTimer != null && _p4xCheckTimer.Elapsed > s_p4xCheckTimeout)
				{
					_p4xNotResponding = true;
					_logger.LogWarning("{Root} hasn't answered for {Seconds}s; the p4x service may have crashed or hung", ProjectInfo.LocalRootPath, (int)s_p4xCheckTimeout.TotalSeconds);
					UpdateStatusPanel();
				}
				return;
			}
			if (_p4xLastCheckTimer != null && _p4xLastCheckTimer.Elapsed < s_syncBackendRefreshInterval)
			{
				return;
			}

			DirectoryReference root = ProjectInfo.LocalRootPath;
			string clientName = ProjectInfo.ClientName;
			_p4xCheckTimer = Stopwatch.StartNew();
			_p4xCheckTask = System.Threading.Tasks.Task.Run(() => (Info: P4XWorkspace.Find(root, clientName, NullLogger.Instance), Offline: P4XWorkspace.IsOffline(root, clientName)))
				.ContinueWith(task =>
				{
					_p4xCheckTask = null;
					_p4xLastCheckTimer = Stopwatch.StartNew();
					if (_isDisposing)
					{
						return;
					}
					if (task.IsCompletedSuccessfully)
					{
						_p4xInfo = task.Result.Info;
						_p4xOffline = task.Result.Offline;
						_p4xChecked = true;
					}
					else
					{
						_logger.LogWarning(task.Exception, "Couldn't tell whether {Root} is a p4x virtual workspace", root);
					}
					_p4xNotResponding = false;
					UpdateStatusPanel();
					CheckP4XOffline();
				}, System.Threading.Tasks.TaskScheduler.FromCurrentSynchronizationContext());
		}

		/// <summary>
		/// Whether the workspace is a p4x virtual workspace that went offline, as the last look found (<see cref="PollP4X"/>): the
		/// p4x service no longer mounts it, and its folder is gone. The tab then hands itself to the owner to show that, before
		/// anything of the tab writes to the folder: creating it again would keep p4x from mounting the workspace on it. A folder
		/// that doesn't answer counts as offline too, without handing the tab over: nothing may write to it either.
		/// </summary>
		/// <returns>True when the workspace is offline or doesn't answer</returns>
		bool CheckP4XOffline()
		{
			if (_p4xOfflineReported)
			{
				return true;
			}
			if (_p4xNotResponding)
			{
				return true;
			}
			if (!_p4xOffline)
			{
				return false;
			}
			// A sync fails by itself once the folder is gone, and closing the tab would ask whether to cancel it
			if (!IsBusy())
			{
				_p4xOfflineReported = true;
				_p4xOfflineTimer?.Stop();
				_logger.LogInformation("{Root} is a p4x virtual workspace that isn't mounted; showing it offline", ProjectInfo.LocalRootPath);
				string message = P4XWorkspace.GetOfflineMessage(ProjectInfo.LocalRootPath);
				BeginInvoke(() => _owner.SetWorkspaceOffline(this, message));
			}
			return true;
		}
	}
}
