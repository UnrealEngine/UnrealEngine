// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.ComponentModel;
using System.Drawing;
using System.Threading;

namespace UnrealGameSync
{
	class ErrorPanel : StatusPanel, IMainWindowTabPanel
	{
		public ErrorPanel(UserSelectedProjectSettings inSelectedProject)
		{
			SelectedProject = inSelectedProject;
			LocalPath = inSelectedProject.LocalPath;
			Closed = _closedCancellationSource.Token;
			SetProjectLogo(Properties.Resources.DefaultErrorLogo, false);
		}

		public void Activate()
		{
			BringToFront();
		}

		public void Deactivate()
		{
		}

		public bool IsBusy()
		{
			return false;
		}

		public bool CanClose()
		{
			return true;
		}

		public bool CanSyncNow()
		{
			return false;
		}

		public void SyncLatestChange()
		{
		}

		public bool CanLaunchEditor()
		{
			return false;
		}

		public void LaunchEditor()
		{
		}

		public void UpdateSettings()
		{
		}

		public Color? TintColor => null;

		public TabState TabState => TabState.None;

		public Tuple<TaskbarState, float> DesiredTaskbarState => Tuple.Create(TaskbarState.Normal, 0.0f);

		public UserSelectedProjectSettings SelectedProject
		{
			get;
			private set;
		}

		/// <summary>
		/// Whether the project is in a p4x virtual workspace that was seen offline since this tab was made: the owner opens the
		/// project again once the workspace is mounted
		/// </summary>
		[Browsable(false)]
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public bool Offline { get; set; }

		/// <summary>
		/// The local path of the project file, which tells whether its workspace is mounted: the one of the project, or the one
		/// found when it failed to open; null when it isn't known
		/// </summary>
		[Browsable(false)]
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public string? LocalPath { get; set; }

		/// <summary>
		/// Whether the owner is looking at the workspace of the project, on a thread of the pool
		/// </summary>
		[Browsable(false)]
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public bool Looking { get; set; }

		/// <summary>
		/// Whether the owner is opening the project again in the background
		/// </summary>
		[Browsable(false)]
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public bool Reopening { get; set; }

		/// <summary>
		/// Cancelled when the tab is closed or replaced, to stop the project being opened again in the background
		/// </summary>
		[Browsable(false)]
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public CancellationToken Closed { get; }

		readonly CancellationTokenSource _closedCancellationSource = new CancellationTokenSource();
		bool _closed;

		protected override void Dispose(bool disposing)
		{
			if (disposing && !_closed)
			{
				_closed = true;
				_closedCancellationSource.Cancel();
				_closedCancellationSource.Dispose();
			}
			base.Dispose(disposing);
		}
	}
}
