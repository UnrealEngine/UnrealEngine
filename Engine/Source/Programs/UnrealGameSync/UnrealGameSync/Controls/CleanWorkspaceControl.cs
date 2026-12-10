// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Data;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using System.Windows.Forms;
using System.Windows.Forms.VisualStyles;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync
{
	partial class CleanWorkspaceControl : UserControl, IDpiLayoutFixupAware
	{
		// Theme accessors mirroring ThemedForm, since this is hosted as a child control rather than a top-level form.
		static ApplicationThemeManager? ThemeManager => ProgramApplicationContext.GetThemeManager();
		static ApplicationTheme Theme => ProgramApplicationContext.GetTheme();

		protected override void OnHandleCreated(EventArgs e)
		{
			base.OnHandleCreated(e);
			ThemeManager?.ApplyThemeRecursively(this);

			TreeView.BackColor = Theme.InputBackgroundColor;
			TreeView.ForeColor = Theme.TextColor;
			TreeView.BorderStyle = BorderStyle.None;

			Color hoverColor = Color.FromArgb(
				(int)Math.Round((Theme.InputBackgroundColor.R * 0.8) + (Theme.TextColor.R * 0.2)),
				(int)Math.Round((Theme.InputBackgroundColor.G * 0.8) + (Theme.TextColor.G * 0.2)),
				(int)Math.Round((Theme.InputBackgroundColor.B * 0.8) + (Theme.TextColor.B * 0.2)));
			CancelBtn.FlatAppearance.MouseOverBackColor = hoverColor;

			Color textColor = Theme.TextColor;
			Color backColor = Theme.BackgroundColor;
			const float fade = 0.25f;
			label1.ForeColor = Color.FromArgb(
				(int)Math.Round((textColor.R * (1 - fade)) + (backColor.R * fade)),
				(int)Math.Round((textColor.G * (1 - fade)) + (backColor.G * fade)),
				(int)Math.Round((textColor.B * (1 - fade)) + (backColor.B * fade)));
		}

		enum TreeNodeAction
		{
			Sync,
			Delete,
			// Remove from the workspace through Perforce (sync #0): the file is in the have table but excluded by the sync filter.
			RemoveExcluded,
		}

		class TreeNodeData
		{
			public TreeNodeAction _action;
			public FileInfo? _file;
			public FolderToClean? _folder;
			public int _numFiles;
			public int _numSelectedFiles;
			public int _numEmptySelectedFiles;
			public int _numMissingSelectedFiles;
			public int _numExcludedSelectedFiles;
			public int _numDefaultSelectedFiles;

			// Child nodes, built off the UI thread. Realized into the TreeView lazily (only when their parent is expanded), and
			// traversed (off the UI thread) when gathering the selection so we never walk the live TreeView from a background thread.
			public List<TreeNode>? _children;
			public bool _expand;

			// True once this node's children have been attached to the live TreeView (see RealizeChildren).
			public bool _childrenRealized;
		}

		enum SelectionType
		{
			All,
			SafeToDelete,
			Missing,
			Excluded,
			Empty,
			None,
		}

		static readonly CheckBoxState[] s_checkBoxStates =
		{
			CheckBoxState.UncheckedNormal,
			CheckBoxState.MixedNormal,
			CheckBoxState.CheckedNormal
		};

		readonly IPerforceSettings _perforceSettings;
		readonly DirectoryReference _localRootPath;
		readonly string _clientRootPath;
		readonly IReadOnlyList<string> _syncPaths;
		readonly IReadOnlyList<string>? _syncFilter;
		readonly Action<bool> _onComplete;

		// Whether the scan found files excluded by the sync filter; the Select Excluded button is only shown when it did.
		bool _hasExcludedFiles;

		// Reports whether the window is currently doing work (true) or waiting for user input (false).
		readonly Action<bool> _onBusyChanged;

		// Controls whether the host overlay's title is shown. Hidden for the centred status/success views (which
		// display their own centred title) and shown for the interactive list and error views.
		readonly Action<bool> _onSetHeaderVisible;

		// Green tick shown to the left of the centred "Cleaned Workspace" success message.
		readonly SuccessTickIcon _successIcon = new SuccessTickIcon();

		// Receives progress reports from the background query/delete tasks and marshals them onto the UI thread. Created in Load.
		IProgress<ProgressUpdate>? _cleanProgress;

		// When set, the result view's button runs this (e.g. advance to the success summary) instead of dismissing.
		Action? _resultButtonAction;

		// Cancellation for the currently running background phase.
		readonly System.Threading.CancellationTokenSource _cancellationSource = new System.Threading.CancellationTokenSource();

		// Whether a clean was actually performed, reported back to the owner when the control closes.
		bool _performedClean;

		// Guards against reporting completion more than once.
		bool _dismissed;

		static readonly string[] s_safeToDeleteFolders =
		{
			"/binaries/",
			"/intermediate/",
			"/build/receipts/",
			"/.vs/",
			"/automationtool/saved/rules/",
			"/saved/logs/",

			"/bin/debug/",
			"/bin/development/",
			"/bin/release/",
			"/obj/debug/",
			"/obj/development/",
			"/obj/release/",

			"/bin/x86/debug/",
			"/bin/x86/development/",
			"/bin/x86/release/",
			"/obj/x86/debug/",
			"/obj/x86/development/",
			"/obj/x86/release/",

			"/bin/x64/debug/",
			"/bin/x64/development/",
			"/bin/x64/release/",
			"/obj/x64/debug/",
			"/obj/x64/development/",
			"/obj/x64/release/",
		};

		static readonly string[] s_safeToDeleteExtensions =
		{
			".pdb",
			".obj",
			".sdf",
			".suo",
			".sln",
			".csproj.user",
			".csproj.references",
		};

		readonly IReadOnlyList<string> _extraSafeToDeleteFolders;
		readonly IReadOnlyList<string> _extraSafeToDeleteExtensions;
		readonly ILogger _logger;

		// Width of a node's image (checkbox + icon), in pixels, used to hit-test checkbox clicks.
		int _nodeImageWidth;

		[DllImport("Shell32.dll", EntryPoint = "ExtractIconExW", CharSet = CharSet.Unicode, ExactSpelling = true, CallingConvention = CallingConvention.StdCall)]
		private static extern int ExtractIconEx(string sFile, int iIndex, IntPtr piLargeVersion, out IntPtr piSmallVersion, int amountIcons);

		private CleanWorkspaceControl(IPerforceSettings perforceSettings, DirectoryReference localRootPath, string clientRootPath, IReadOnlyList<string> syncPaths, IReadOnlyList<string>? syncFilter, string[] extraSafeToDeleteFolders, string[] extraSafeToDeleteExtensions, ILogger<CleanWorkspaceControl> logger, Action<bool> onBusyChanged, Action<bool> onSetHeaderVisible, Action<bool> onComplete)
		{
			_perforceSettings = perforceSettings;
			_localRootPath = localRootPath;
			_clientRootPath = clientRootPath;
			_syncPaths = syncPaths;
			_syncFilter = syncFilter;
			_onBusyChanged = onBusyChanged;
			_onSetHeaderVisible = onSetHeaderVisible;
			_onComplete = onComplete;
			_extraSafeToDeleteFolders = extraSafeToDeleteFolders.Select(x => x.Trim().Replace('\\', '/').Trim('/')).Where(x => x.Length > 0).Select(x => String.Format("/{0}/", x.ToLowerInvariant())).ToArray();
			_extraSafeToDeleteExtensions = extraSafeToDeleteExtensions.Select(x => x.Trim().ToLowerInvariant()).Where(x => x.Length > 0).ToArray();
			_logger = logger;

			InitializeComponent();
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));

			// Realize a folder's children on demand the first time it's expanded (see RealizeChildren / PopulateTreeAsync).
			TreeView.BeforeExpand += TreeView_BeforeExpand;

			_successIcon.Visible = false;
			Controls.Add(_successIcon);
			_successIcon.BringToFront();
		}

		/// <summary>
		/// Creates the clean workspace control to be hosted inside the workspace tab. The caller adds it to a parent (it begins
		/// its work when shown). The Perforce query and the delete both run as background tasks displayed inline.
		/// <paramref name="onComplete"/> is invoked when the user dismisses it, with a flag indicating whether a clean was performed.
		/// </summary>
		public static CleanWorkspaceControl CreateEmbedded(IPerforceSettings perforceSettings, DirectoryReference localRootPath, string clientRootPath, IReadOnlyList<string> syncPaths, IReadOnlyList<string>? syncFilter, string[] extraSafeToDeleteFolders, string[] extraSafeToDeleteExtensions, ILogger<CleanWorkspaceControl> logger, Action<bool> onBusyChanged, Action<bool> onSetHeaderVisible, Action<bool> onComplete)
		{
			CleanWorkspaceControl cleanWorkspace = new CleanWorkspaceControl(perforceSettings, localRootPath, clientRootPath, syncPaths, syncFilter, extraSafeToDeleteFolders, extraSafeToDeleteExtensions, logger, onBusyChanged, onSetHeaderVisible, onComplete);
			return cleanWorkspace;
		}

		// Tears down the embedded form, reporting whether a clean was performed. The host removes and disposes it.
		private void Dismiss()
		{
			if (_dismissed)
			{
				return;
			}
			_dismissed = true;
			_cancellationSource.Cancel();
			_onComplete(_performedClean);
		}

		private void CleanWorkspaceControl_Load(object sender, EventArgs e)
		{
			IntPtr folderIconPtr;
			ExtractIconEx("imageres.dll", 3, IntPtr.Zero, out folderIconPtr, 1);

			IntPtr fileIconPtr;
			ExtractIconEx("imageres.dll", 2, IntPtr.Zero, out fileIconPtr, 1);

			Icon[] icons = new Icon[] { Icon.FromHandle(folderIconPtr), Icon.FromHandle(fileIconPtr) };

			Size largestIconSize = Size.Empty;
			foreach (Icon icon in icons)
			{
				largestIconSize = new Size(Math.Max(largestIconSize.Width, icon.Width), Math.Max(largestIconSize.Height, icon.Height));
			}

			Size largestCheckBoxSize = Size.Empty;
			using (Graphics graphics = Graphics.FromHwnd(IntPtr.Zero))
			{
				foreach (CheckBoxState state in s_checkBoxStates)
				{
					Size checkBoxSize = CheckBoxRenderer.GetGlyphSize(graphics, state);
					largestCheckBoxSize = new Size(Math.Max(largestCheckBoxSize.Width, checkBoxSize.Width), Math.Max(largestCheckBoxSize.Height, checkBoxSize.Height));
				}
			}

			// Padding between the checkbox glyph and the icon that follows it.
			int checkBoxIconPadding = (int)(6 * DeviceDpi / 96.0);

			Size imageSize = new Size(largestCheckBoxSize.Width + checkBoxIconPadding + largestIconSize.Width, Math.Max(largestIconSize.Height, largestCheckBoxSize.Height));

			// Remember the node image width so checkbox clicks can be hit-tested against the actual (DPI-scaled) image bounds.
			_nodeImageWidth = imageSize.Width;

			Bitmap typeImageListBitmap = new Bitmap(icons.Length * 3 * imageSize.Width, imageSize.Height, System.Drawing.Imaging.PixelFormat.Format32bppArgb);
			using (Graphics graphics = Graphics.FromImage(typeImageListBitmap))
			{
				int minX = 0;
				for (int iconIdx = 0; iconIdx < icons.Length; iconIdx++)
				{
					for (int stateIdx = 0; stateIdx < 3; stateIdx++)
					{
						Size checkBoxSize = CheckBoxRenderer.GetGlyphSize(graphics, s_checkBoxStates[stateIdx]);
						CheckBoxRenderer.DrawCheckBox(graphics, new Point(minX + (largestCheckBoxSize.Width - checkBoxSize.Width) / 2, (largestCheckBoxSize.Height - checkBoxSize.Height) / 2), s_checkBoxStates[stateIdx]);

						Size iconSize = icons[iconIdx].Size;
						graphics.DrawIcon(icons[iconIdx], minX + largestCheckBoxSize.Width + checkBoxIconPadding + (largestIconSize.Width - iconSize.Width) / 2, (largestIconSize.Height - iconSize.Height) / 2);

						minX += imageSize.Width;
					}
				}
			}

			ImageList typeImageList = new ImageList();
			typeImageList.ImageSize = imageSize;
			typeImageList.ColorDepth = ColorDepth.Depth32Bit;
			typeImageList.Images.AddStrip(typeImageListBitmap);
			TreeView.ImageList = typeImageList;

			// Match the in-progress marquee to the tab highlight colour.
			StatusProgressBar.BarColor = Theme.LinkColor;

			// Created here (on the UI thread, with a sync context) so reports from the background tasks marshal back to the UI.
			_cleanProgress = new Progress<ProgressUpdate>(OnCleanProgress);

			LayoutStatusControls();

			// Kick off the query. Done from Load (rather than Shown) so it runs reliably for an embedded (non-top-level) form.
			BeginCleanWorkspace();
		}

		// Keeps the busy status message and progress bar centred when the window is resized.
		protected override void OnClientSizeChanged(EventArgs e)
		{
			base.OnClientSizeChanged(e);
			LayoutStatusControls();
		}

		// The DPI layout repair restores the buttons and status controls from their anchors; put them back where this control lays them out
		void IDpiLayoutFixupAware.OnDpiLayoutRestored()
		{
			// While hidden (e.g. on a background tab) every child reports Visible = false, so the layout below would pick the wrong view.
			// It is done when the control is shown again instead.
			if (Visible)
			{
				LayoutStatusControls();
			}
		}

		// WinForms can rescale the children again after this event (see LayoutStatusControls), so lay out once that has finished
		protected override void OnDpiChangedAfterParent(EventArgs e)
		{
			base.OnDpiChangedAfterParent(e);
			if (IsHandleCreated)
			{
				BeginInvoke(new Action(() =>
				{
					if (!IsDisposed && Visible)
					{
						LayoutStatusControls();
					}
				}));
			}
		}

		// Raised when this control or any of its parents is shown or hidden. Lay out again on showing, in case the size or DPI changed while
		// hidden, when the layout could not tell which view is active.
		protected override void OnVisibleChanged(EventArgs e)
		{
			base.OnVisibleChanged(e);
			if (Visible)
			{
				LayoutStatusControls();
			}
		}

		private void LayoutStatusControls()
		{
			int width = Math.Max(0, ClientSize.Width - 28);
			int barWidth = StatusProgressBar.Width;
			int barX = Math.Max(0, (ClientSize.Width - barWidth) / 2);

			if (StatusTitleLabel.Visible)
			{
				// In the centred status view (querying / cleaned / result message), stack the controls using their actual
				// (DPI-scaled) heights plus a scaled gap, so the spacing stays consistent and tight at any monitor DPI rather
				// than using fixed pixel offsets (which leave large gaps when the controls shrink at lower DPI).
				bool showBar = StatusProgressBar.Visible;
				bool showIcon = _successIcon.Visible;
				int gap = Math.Max(2, (int)Math.Round(4 * (DeviceDpi / 96.0)));

				// Green success tick: centred above the title, sized a little larger than the title text so it balances.
				int iconSize = Math.Max(20, (int)Math.Round(30 * (DeviceDpi / 96.0)));
				int iconGap = Math.Max(3, (int)Math.Round(8 * (DeviceDpi / 96.0)));

				// On the success view (no progress bar) give the OK button a small extra upper margin so it sits clear of the message.
				int buttonGap = showIcon ? Math.Max(gap, (int)Math.Round(12 * (DeviceDpi / 96.0))) : gap;

				// During the progress stages, sit the Cancel button slightly further below the progress bar.
				int barButtonGap = Math.Max(gap, (int)Math.Round(12 * (DeviceDpi / 96.0)));

				// The button height is set here too, as WinForms can leave it rescaled twice after a move between monitors (see below)
				int buttonHeight = (int)Math.Round(38 * (DeviceDpi / 96.0));
				int totalHeight = StatusTitleLabel.Height + gap + StatusLabel.Height + buttonHeight;
				if (showBar)
				{
					totalHeight += gap + StatusProgressBar.Height + barButtonGap;
				}
				else
				{
					totalHeight += buttonGap;
				}
				if (showIcon)
				{
					totalHeight += iconSize + iconGap;
				}

				int y = Math.Max(0, (ClientSize.Height - totalHeight) / 2);

				// The title label spans the full width and is centre-aligned, so the text occupies a centred span of this width.
				Size titleTextSize = TextRenderer.MeasureText(StatusTitleLabel.Text, StatusTitleLabel.Font);

				if (showIcon)
				{
					int iconX = Math.Max(0, (ClientSize.Width - iconSize) / 2);
					_successIcon.SetBounds(iconX, y, iconSize, iconSize);
					_successIcon.BringToFront();
					y += iconSize + iconGap;
				}

				StatusTitleLabel.SetBounds(14, y, width, StatusTitleLabel.Height);

				y += StatusTitleLabel.Height + gap;
				StatusLabel.SetBounds(14, y, width, StatusLabel.Height);
				y += StatusLabel.Height + (showBar ? gap : buttonGap);
				if (showBar)
				{
					StatusProgressBar.SetBounds(barX, y, barWidth, StatusProgressBar.Height);
					y += StatusProgressBar.Height + barButtonGap;
				}

				// Size the Cancel/OK button to match the title text width, centred under the message.
				int cancelWidth = Math.Max(1, titleTextSize.Width);
				int cancelX = Math.Max(0, (ClientSize.Width - cancelWidth) / 2);
				CancelBtn.SetBounds(cancelX, y, cancelWidth, buttonHeight);
			}
			else
			{
				// List view: lay out the file list and the whole button row here, from the designer sizes (96 DPI) scaled to this
				// control's DPI, rather than relying on their anchors. When the window moves to a monitor with another scale, WinForms
				// rescales this control's children a second time after the DPI layout repair has run (the control is created after the
				// window is shown), leaving the buttons at (2/3)^2 or (3/2)^2 of their size. This runs again whenever the control's size
				// or DPI changes, so it has the last word.
				double scale = DeviceDpi / 96.0;
				int margin = (int)Math.Round(12 * scale);
				int buttonSpacing = Math.Max(2, (int)Math.Round(6 * scale));
				int rowHeight = (int)Math.Round(38 * scale);
				int rowTop = Math.Max(0, ClientSize.Height - margin - rowHeight);

				// Select buttons along the left, in their designer order: the buttons the designer anchors to the bottom left. Hidden ones
				// keep their slot, so the row doesn't shift when one appears.
				int selectWidth = (int)Math.Round(150 * scale);
				int selectX = margin;
				List<Button> selectButtons = Controls.OfType<Button>().Where(x => x.Anchor == (AnchorStyles.Bottom | AnchorStyles.Left)).OrderBy(x => x.Left).ToList();
				foreach (Button selectButton in selectButtons)
				{
					selectButton.SetBounds(selectX, rowTop, selectWidth, rowHeight);
					selectX += selectWidth + buttonSpacing;
				}

				// The file list fills the space above the row
				int treeX = (int)Math.Round(14 * scale);
				int treeY = (int)Math.Round(42 * scale);
				int treeRight = Math.Max(treeX, ClientSize.Width - margin);
				int treeBottom = Math.Max(treeY, rowTop - (int)Math.Round(10 * scale));
				TreeView.SetBounds(treeX, treeY, treeRight - treeX, treeBottom - treeY);

				// Cancel is rightmost, its right edge aligned with the file list's. Clean Files sits to its left and is deliberately
				// wider so it stands out.
				int cancelWidth = (int)Math.Round(101 * scale);
				int cancelX = treeRight - cancelWidth;
				CancelBtn.SetBounds(cancelX, rowTop, cancelWidth, rowHeight);

				int cleanWidth = (int)Math.Round(160 * scale);
				int cleanX = cancelX - buttonSpacing - cleanWidth;
				CleanBtn.SetBounds(cleanX, rowTop, cleanWidth, rowHeight);
			}
		}

		private async void BeginCleanWorkspace()
		{
			// Query Perforce in the background so the rest of the application stays interactive.
			SetBusy("Querying files in Perforce, please wait...");

			FolderToClean rootFolderToClean = new FolderToClean(_localRootPath.ToDirectoryInfo());
			try
			{
				using FindFoldersToCleanTask queryWorkspace = new FindFoldersToCleanTask(_perforceSettings, rootFolderToClean, _clientRootPath, _syncPaths, _syncFilter, _logger);
				await Task.Run(() => queryWorkspace.RunAsync(_cancellationSource.Token, _cleanProgress));
			}
			catch (OperationCanceledException)
			{
				return;
			}
			catch (Exception ex)
			{
				if (IsDisposed)
				{
					return;
				}
				ShowResult("Failed to query files in Perforce:", ex.Message);
				return;
			}

			if (IsDisposed)
			{
				return;
			}

			// If there's nothing to delete, don't bother displaying the tree at all
			if (rootFolderToClean._filesToDelete.Count == 0 && rootFolderToClean._filesToSync.Count == 0 && rootFolderToClean._filesExcludedByFilter.Count == 0 && rootFolderToClean._nameToSubFolder.Count == 0)
			{
				ShowResult("You have no local files which are not in Perforce.", "");
				return;
			}

			// Building the tree for a large workspace is expensive. It only touches detached TreeNode objects (never the
			// TreeView control), so do it on a background thread to avoid locking up the UI on the way to the 'ready' state.
			StatusLabel.Text = "Building file list, please wait...";
			TreeNode rootNode = await Task.Run(() => BuildTreeViewStructure(rootFolderToClean, "/", false, 0));
			_hasExcludedFiles = (rootNode.Tag as TreeNodeData)?._numExcludedSelectedFiles > 0;

			if (IsDisposed)
			{
				return;
			}

			rootNode.Text = rootFolderToClean._directory.FullName;

			// Realizing the tree must happen on the UI thread, but is done incrementally so it doesn't freeze the application.
			await PopulateTreeAsync(rootNode);

			if (IsDisposed)
			{
				return;
			}

			ClearBusy();
		}

		/// <summary>
		/// Disables the interactive controls and shows the progress indicator while a background phase runs.
		/// </summary>
		private void SetBusy(string message)
		{
			_onSetHeaderVisible(false);
			StatusTitleLabel.Text = "Cleaning Workspace";
			StatusLabel.Text = message;
			StatusTitleLabel.Visible = true;
			StatusLabel.Visible = true;
			// Each phase starts as an indeterminate marquee until a determinate report (if any) arrives.
			StatusProgressBar.Progress = null;
			StatusProgressBar.Visible = true;
			label1.Visible = false;
			TreeView.Visible = false;
			_successIcon.Visible = false;
			CleanBtn.Visible = false;
			SelectAllBtn.Visible = false;
			SelectMissingBtn.Visible = false;
			SelectExcludedBtn.Visible = false;
			LayoutStatusControls();
			_onBusyChanged(true);
		}

		/// <summary>
		/// Applies a progress report from a background task: updates the status text and, when a fraction is supplied, switches
		/// the progress bar to a determinate fill (otherwise it stays an indeterminate marquee).
		/// </summary>
		private void OnCleanProgress(ProgressUpdate update)
		{
			// Progress<T> posts asynchronously, so a report can arrive after we've already left the progress view. Ignore it then
			// so it doesn't overwrite the success/result message.
			if (IsDisposed || !StatusProgressBar.Visible)
			{
				return;
			}

			if (update.Message != null)
			{
				StatusLabel.Text = update.Message;
			}
			StatusProgressBar.Progress = update.Fraction;
		}

		/// <summary>
		/// Re-enables the interactive controls once a background phase has completed.
		/// </summary>
		private void ClearBusy()
		{
			_onSetHeaderVisible(true);
			StatusTitleLabel.Visible = false;
			StatusLabel.Visible = false;
			StatusProgressBar.Visible = false;
			_successIcon.Visible = false;
			label1.Visible = true;
			TreeView.Visible = true;
			CleanBtn.Visible = true;
			SelectAllBtn.Visible = true;
			SelectMissingBtn.Visible = true;
			SelectExcludedBtn.Visible = _hasExcludedFiles;
			LayoutStatusControls();
			_onBusyChanged(false);
		}

		/// <summary>
		/// Switches the window to a read-only result view (used for query errors, an empty workspace, or files that failed to delete).
		/// When <paramref name="continueAction"/> is supplied, the button reads "Continue" and will show the success summary instead of 
		/// dismissing, this is used for partial failures.
		/// </summary>
		private void ShowResult(string title, string detail, Action? continueAction = null)
		{
			_resultButtonAction = continueAction;
			_onSetHeaderVisible(true);
			StatusTitleLabel.Visible = false;
			StatusLabel.Visible = false;
			StatusProgressBar.Visible = false;
			_successIcon.Visible = false;
			TreeView.Visible = false;
			CleanBtn.Visible = false;
			SelectAllBtn.Visible = false;
			SelectMissingBtn.Visible = false;
			SelectExcludedBtn.Visible = false;

			// Show the heading where the "The following differences" instruction text normally goes.
			label1.Text = title;
			label1.Visible = true;

			if (String.IsNullOrEmpty(detail))
			{
				ErrorTextBox.Visible = false;
			}
			else
			{
				ErrorTextBox.Text = detail;
				ErrorTextBox.Visible = true;
				ErrorTextBox.Select(0, 0);
			}

			CancelBtn.Text = (continueAction != null) ? "Continue" : "Close";
			LayoutStatusControls();

			// 'Ready' on a background tab throbs to draw the user's attention back to this tab.
			_onBusyChanged(false);
		}

		private void CancelBtn_Click(object sender, EventArgs e)
		{
			// On a result view with a follow-up action (e.g. show the success summary after a partial failure), run that
			// instead of dismissing.
			if (_resultButtonAction != null)
			{
				Action action = _resultButtonAction;
				_resultButtonAction = null;
				action();
				return;
			}

			Dismiss();
		}

		private TreeNode BuildTreeViewStructure(FolderToClean folder, string folderPath, bool parentFolderSelected, int depth)
		{
			bool selectFolder = parentFolderSelected || IsSafeToDeleteFolder(folderPath) || folder._emptyLeaf;

			TreeNodeData folderNodeData = new TreeNodeData();
			folderNodeData._folder = folder;

			TreeNode folderNode = new TreeNode();
			folderNode.Text = folder.Name;
			folderNode.Tag = folderNodeData;

			List<TreeNode> children = new List<TreeNode>();

			foreach (FolderToClean subFolder in folder._nameToSubFolder.OrderBy(x => x.Key).Select(x => x.Value))
			{
				TreeNode childNode = BuildTreeViewStructure(subFolder, folderPath + subFolder.Name.ToLowerInvariant() + "/", selectFolder, depth + 1);
				children.Add(childNode);

				TreeNodeData childNodeData = childNode.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");
				folderNodeData._numFiles += childNodeData._numFiles;
				folderNodeData._numSelectedFiles += childNodeData._numSelectedFiles;
				folderNodeData._numEmptySelectedFiles += childNodeData._numEmptySelectedFiles;
				folderNodeData._numMissingSelectedFiles += childNodeData._numMissingSelectedFiles;
				folderNodeData._numExcludedSelectedFiles += childNodeData._numExcludedSelectedFiles;
				folderNodeData._numDefaultSelectedFiles += childNodeData._numDefaultSelectedFiles;
			}

			foreach (FileInfo file in folder._filesToSync.OrderBy(x => x.Name))
			{
				TreeNodeData fileNodeData = new TreeNodeData();
				fileNodeData._action = TreeNodeAction.Sync;
				fileNodeData._file = file;
				fileNodeData._numFiles = 1;
				fileNodeData._numSelectedFiles = 1;
				fileNodeData._numEmptySelectedFiles = 0;
				fileNodeData._numMissingSelectedFiles = 1;
				fileNodeData._numDefaultSelectedFiles = fileNodeData._numSelectedFiles;

				TreeNode fileNode = new TreeNode();
				fileNode.Text = file.Name + " (sync)";
				fileNode.Tag = fileNodeData;
				children.Add(fileNode);

				UpdateImage(fileNode);

				folderNodeData._numFiles++;
				folderNodeData._numSelectedFiles += fileNodeData._numSelectedFiles;
				folderNodeData._numEmptySelectedFiles += fileNodeData._numEmptySelectedFiles;
				folderNodeData._numMissingSelectedFiles += fileNodeData._numMissingSelectedFiles;
				folderNodeData._numDefaultSelectedFiles += fileNodeData._numDefaultSelectedFiles;
			}

			// Files excluded by the sync filter start unchecked: a sync already offered to remove them and the user kept them.
			foreach (FileInfo file in folder._filesExcludedByFilter.OrderBy(x => x.Name))
			{
				TreeNodeData fileNodeData = new TreeNodeData();
				fileNodeData._action = TreeNodeAction.RemoveExcluded;
				fileNodeData._file = file;
				fileNodeData._numFiles = 1;
				fileNodeData._numSelectedFiles = 0;
				fileNodeData._numEmptySelectedFiles = 0;
				fileNodeData._numMissingSelectedFiles = 0;
				fileNodeData._numExcludedSelectedFiles = 1;
				fileNodeData._numDefaultSelectedFiles = 0;

				TreeNode fileNode = new TreeNode();
				fileNode.Text = file.Name + " (excluded by sync filter)";
				fileNode.Tag = fileNodeData;
				children.Add(fileNode);

				UpdateImage(fileNode);

				folderNodeData._numFiles++;
				folderNodeData._numExcludedSelectedFiles++;
			}

			foreach (FileInfo file in folder._filesToDelete.OrderBy(x => x.Name))
			{
				string name = file.Name.ToLowerInvariant();

				bool selectFile = selectFolder || IsSafeToDeleteFile(file.Name.ToLowerInvariant());

				TreeNodeData fileNodeData = new TreeNodeData();
				fileNodeData._action = TreeNodeAction.Delete;
				fileNodeData._file = file;
				fileNodeData._numFiles = 1;
				fileNodeData._numSelectedFiles = selectFile ? 1 : 0;
				fileNodeData._numEmptySelectedFiles = 0;
				fileNodeData._numMissingSelectedFiles = 0;
				fileNodeData._numDefaultSelectedFiles = fileNodeData._numSelectedFiles;

				TreeNode fileNode = new TreeNode();
				fileNode.Text = file.Name;
				fileNode.Tag = fileNodeData;
				children.Add(fileNode);

				UpdateImage(fileNode);

				folderNodeData._numFiles++;
				folderNodeData._numSelectedFiles += fileNodeData._numSelectedFiles;
				folderNodeData._numEmptySelectedFiles += fileNodeData._numEmptySelectedFiles;
				folderNodeData._numMissingSelectedFiles += fileNodeData._numMissingSelectedFiles;
				folderNodeData._numDefaultSelectedFiles += fileNodeData._numDefaultSelectedFiles;
			}

			if (folderNodeData._folder._emptyLeaf)
			{
				folderNodeData._numFiles++;
				folderNodeData._numSelectedFiles++;
				folderNodeData._numEmptySelectedFiles++;
				folderNodeData._numDefaultSelectedFiles++;
			}

			folderNodeData._expand = folderNodeData._numSelectedFiles > 0 && !folderNodeData._folder._emptyAfterClean && depth < 2;
			folderNodeData._children = children;

			UpdateImage(folderNode);
			return folderNode;
		}

		/// <summary>
		/// Realizes the pre-built tree into the TreeView a few levels/nodes at a time, yielding to the message loop between
		/// batches so that adding a large tree doesn't lock up the UI thread.
		/// </summary>
		private async Task PopulateTreeAsync(TreeNode rootNode)
		{
			const int BatchSize = 1000;

			// Only the nodes that start out expanded are realized up front; the rest are realized on demand when the user expands
			// them (TreeView_BeforeExpand). Realizing the whole (potentially huge) tree up front will potentially lock up the UI thread.
			Queue<TreeNode> queue = new Queue<TreeNode>();

			TreeView.BeginUpdate();
			try
			{
				TreeView.Nodes.Add(rootNode);

				RealizeChildren(rootNode);
				rootNode.Expand();
				queue.Enqueue(rootNode);

				int sinceYield = 0;
				int totalRealized = 0;
				while (queue.Count > 0)
				{
					TreeNode node = queue.Dequeue();
					TreeNodeData nodeData = node.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");

					if (nodeData._children == null)
					{
						continue;
					}

					foreach (TreeNode childNode in nodeData._children)
					{
						TreeNodeData childData = childNode.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");
						if (!childData._expand)
						{
							continue;
						}

						// Realize and expand this child, then queue it so its own expanded descendants are processed too.
						RealizeChildren(childNode);
						childNode.Expand();
						queue.Enqueue(childNode);

						sinceYield += childData._children?.Count ?? 0;
						totalRealized += childData._children?.Count ?? 0;
						if (sinceYield >= BatchSize)
						{
							sinceYield = 0;
							StatusLabel.Text = $"Building file list... ({totalRealized:N0} items)";
							await Task.Yield();
							if (IsDisposed)
							{
								return;
							}
						}
					}
				}
			}
			finally
			{
				if (!IsDisposed)
				{
					TreeView.EndUpdate();
				}
			}
		}

		// Fires the first time a node is expanded; realizes its children into the live tree if that hasn't happened yet.
		private void TreeView_BeforeExpand(object? sender, TreeViewCancelEventArgs e)
		{
			if (e.Node != null)
			{
				RealizeChildren(e.Node);
			}
		}

		/// <summary>
		/// Attaches a node's direct children (from the pre-built model) to the live TreeView the first time it's needed. Each
		/// child that has children of its own gets a lightweight placeholder so its expand glyph shows; its real children aren't
		/// realized until it too is expanded. This bounds the number of realized native tree items to what's actually visible.
		/// </summary>
		private static void RealizeChildren(TreeNode node)
		{
			TreeNodeData nodeData = node.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");
			if (nodeData._childrenRealized)
			{
				return;
			}
			nodeData._childrenRealized = true;

			// Drop any placeholder that was standing in for the real children.
			node.Nodes.Clear();

			if (nodeData._children == null || nodeData._children.Count == 0)
			{
				return;
			}

			node.Nodes.AddRange(nodeData._children.ToArray());

			foreach (TreeNode childNode in nodeData._children)
			{
				TreeNodeData childData = childNode.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");
				if (childData._children != null && childData._children.Count > 0)
				{
					// Placeholder (null Tag) so the expand glyph appears without realizing the subtree yet.
					childNode.Nodes.Add(new TreeNode());
				}
			}
		}

		private bool IsSafeToDeleteFolder(string folderPath)
		{
			return s_safeToDeleteFolders.Any(x => folderPath.EndsWith(x, StringComparison.OrdinalIgnoreCase)) || _extraSafeToDeleteFolders.Any(x => folderPath.EndsWith(x, StringComparison.OrdinalIgnoreCase));
		}

		private bool IsSafeToDeleteFile(string name)
		{
			return s_safeToDeleteExtensions.Any(x => name.EndsWith(x, StringComparison.OrdinalIgnoreCase)) || _extraSafeToDeleteExtensions.Any(x => name.EndsWith(x, StringComparison.OrdinalIgnoreCase));
		}

		private void TreeView_DrawNode(object sender, DrawTreeNodeEventArgs e)
		{
			e.Graphics.DrawLine(Pens.Black, new Point(e.Bounds.Left, e.Bounds.Top), new Point(e.Bounds.Right, e.Bounds.Bottom));
		}

		private void TreeView_NodeMouseClick(object sender, TreeNodeMouseClickEventArgs e)
		{
			if (e.Node is not TreeNode node)
			{
				return;
			}
			if (e.Button == System.Windows.Forms.MouseButtons.Right)
			{
				TreeView.SelectedNode = node;
				FolderContextMenu.Tag = node;
				FolderContextMenu.Show(TreeView.PointToScreen(e.Location));
			}
			else if (e.X >= node.Bounds.Left - _nodeImageWidth && e.X < node.Bounds.Left)
			{
				// Clicking anywhere on the node's image (checkbox or icon) toggles its selection. The bounds are derived from the
				// actual image width so this works at any DPI scaling, rather than assuming fixed 16/32px offsets.
				TreeNodeData nodeData = node.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");
				SetSelected(node, (nodeData._numSelectedFiles == 0) ? SelectionType.All : SelectionType.None);
			}
		}

		private static void SetSelected(TreeNode parentNode, SelectionType type)
		{
			TreeNodeData parentNodeData = parentNode.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");

			int prevNumSelectedFiles = parentNodeData._numSelectedFiles;
			SetSelectedOnChildren(parentNode, type);

			int deltaNumSelectedFiles = parentNodeData._numSelectedFiles - prevNumSelectedFiles;
			if (deltaNumSelectedFiles != 0)
			{
				for (TreeNode? nextParentNode = parentNode.Parent; nextParentNode != null; nextParentNode = nextParentNode.Parent)
				{
					TreeNodeData nextParentNodeData = nextParentNode.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");
					nextParentNodeData._numSelectedFiles += deltaNumSelectedFiles;
					UpdateImage(nextParentNode);
				}
			}
		}

		private static void SetSelectedOnChildren(TreeNode parentNode, SelectionType type)
		{
			TreeNodeData parentNodeData = parentNode.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");

			int newNumSelectedFiles = 0;
			switch (type)
			{
				case SelectionType.All:
					newNumSelectedFiles = parentNodeData._numFiles;
					break;
				case SelectionType.Empty:
					newNumSelectedFiles = parentNodeData._numEmptySelectedFiles;
					break;
				case SelectionType.Missing:
					newNumSelectedFiles = parentNodeData._numMissingSelectedFiles;
					break;
				case SelectionType.Excluded:
					newNumSelectedFiles = parentNodeData._numExcludedSelectedFiles;
					break;
				case SelectionType.SafeToDelete:
					newNumSelectedFiles = parentNodeData._numDefaultSelectedFiles;
					break;
				case SelectionType.None:
					newNumSelectedFiles = 0;
					break;
			}

			// Matching counts only prove the subtree is already right for All and None. For the other selections a folder can
			// hold the right number of selected files but the wrong ones (eg. a safe-to-delete file checked, an excluded one not).
			bool countDecides = type == SelectionType.All || type == SelectionType.None;
			if (!countDecides || newNumSelectedFiles != parentNodeData._numSelectedFiles)
			{
				// Walk the pre-built model rather than the live TreeView nodes, since with lazy realization the deeper child
				// nodes may not be attached to the control yet. UpdateImage still sets the (reused) TreeNode's image index, so
				// it shows the right state whenever it does get realized.
				if (parentNodeData._children != null)
				{
					foreach (TreeNode childNode in parentNodeData._children)
					{
						SetSelectedOnChildren(childNode, type);
					}
				}
				parentNodeData._numSelectedFiles = newNumSelectedFiles;
				UpdateImage(parentNode);
			}
		}

		private static void UpdateImage(TreeNode node)
		{
			TreeNodeData nodeData = node.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");
			int imageIndex = (nodeData._folder != null) ? 0 : 3;
			imageIndex += (nodeData._numSelectedFiles == 0) ? 0 : (nodeData._numSelectedFiles < nodeData._numFiles || (nodeData._folder != null && !nodeData._folder._emptyAfterClean)) ? 1 : 2;
			node.ImageIndex = imageIndex;
			node.SelectedImageIndex = imageIndex;
		}

		private async void CleanBtn_Click(object sender, EventArgs e)
		{
			// Capture the root nodes' data on the UI thread. Gathering the selection walks the (potentially huge) tree, so it is
			// done on the background thread below - it only reads our own TreeNodeData, never the live TreeView control.
			List<TreeNodeData> rootData = new List<TreeNodeData>();
			foreach (TreeNode? rootNode in TreeView.Nodes)
			{
				if (rootNode?.Tag is TreeNodeData rootNodeData)
				{
					rootData.Add(rootNodeData);
				}
			}

			// Run the selection gather and delete in the background so the rest of the application stays interactive.
			SetBusy("Cleaning files, please wait...");

			List<FileInfo> filesToSync = new List<FileInfo>();
			List<FileInfo> filesToRemoveExcluded = new List<FileInfo>();
			List<FileInfo> filesToDelete = new List<FileInfo>();
			List<(DirectoryInfo Directory, int FileCount, int FolderCount)> directoriesToDelete = new List<(DirectoryInfo, int, int)>();

			DeleteFilesResult result;
			string? unexpectedError = null;
			try
			{
				result = await Task.Run(() =>
				{
					foreach (TreeNodeData rootNodeData in rootData)
					{
						FindSelection(rootNodeData, filesToSync, filesToRemoveExcluded, filesToDelete, directoriesToDelete);
					}
					return DeleteFilesTask.RunAsync(_perforceSettings, filesToSync, filesToRemoveExcluded, filesToDelete, directoriesToDelete, _logger, _cancellationSource.Token, _cleanProgress);
				});
			}
			catch (OperationCanceledException)
			{
				return;
			}
			catch (Exception ex)
			{
				result = default;
				unexpectedError = $"Unhandled exception ({ex.Message})";
			}

			if (IsDisposed)
			{
				return;
			}

			// A clean was attempted regardless of whether some files failed to delete.
			_performedClean = true;

			if (unexpectedError != null)
			{
				// The clean itself errored out (e.g. a Perforce connection problem), so we have no reliable counts.
				ShowResult("Failed to clean the workspace:", unexpectedError);
			}
			else if (result.FailureMessage != null)
			{
				if (result.DeletedFiles > 0 || result.DeletedFolders > 0)
				{
					// Show what couldn't be removed (non-modal), then advance to the success summary of what was removed.
					ShowResult("Partially cleaned the workspace, but these could not be removed:", result.FailureMessage,
						() => ShowCleanedMessage(result.DeletedFiles, result.DeletedFolders));
				}
				else
				{
					// Nothing was removed, so there's no success summary to follow.
					ShowResult("Could not clean the workspace - these could not be removed:", result.FailureMessage);
				}
			}
			else
			{
				ShowCleanedMessage(result.DeletedFiles, result.DeletedFolders);
			}
		}

		/// <summary>
		/// Shows a "Cleaned Workspace" success message styled like the querying view, with an OK button, and throbs the tab.
		/// </summary>
		private void ShowCleanedMessage(int deletedFileCount, int deletedFolderCount)
		{
			_resultButtonAction = null; // the OK button on the success view just dismisses
			_onSetHeaderVisible(false);
			StatusTitleLabel.Text = "Cleaned Workspace";
			StatusTitleLabel.Visible = true;
			StatusLabel.Text = $"Successfully cleaned {DescribeCleaned(deletedFileCount, deletedFolderCount)}\r\nYou should now sync";
			// Two lines now, so give the (centred) label enough height for both - LayoutStatusControls stacks by this height.
			StatusLabel.Height = TextRenderer.MeasureText(StatusLabel.Text, StatusLabel.Font).Height;
			StatusLabel.Visible = true;
			StatusProgressBar.Visible = false;
			_successIcon.Visible = true;
			label1.Visible = false;
			TreeView.Visible = false;
			ErrorTextBox.Visible = false;
			CleanBtn.Visible = false;
			SelectAllBtn.Visible = false;
			SelectMissingBtn.Visible = false;
			SelectExcludedBtn.Visible = false;

			CancelBtn.Text = "OK";
			CancelBtn.Visible = true;

			LayoutStatusControls();

			// 'Ready' on a background tab throbs to draw the user back to acknowledge the result.
			_onBusyChanged(false);
		}

		// Builds the "N files and M folders" summary for the success message, pluralising and omitting whichever count is zero.
		private static string DescribeCleaned(int fileCount, int folderCount)
		{
			string files = $"{fileCount:N0} file{(fileCount == 1 ? "" : "s")}";
			string folders = $"{folderCount:N0} folder{(folderCount == 1 ? "" : "s")}";

			if (fileCount > 0 && folderCount > 0)
			{
				return $"{files} and {folders}";
			}
			return (folderCount > 0) ? folders : files;
		}

		// Walks TreeNodeData (not the live TreeView), so it is safe to call from a background thread.
		private static void FindSelection(TreeNodeData nodeData, List<FileInfo> filesToSync, List<FileInfo> filesToRemoveExcluded, List<FileInfo> filesToDelete, List<(DirectoryInfo Directory, int FileCount, int FolderCount)> directoriesToDelete)
		{
			if (nodeData._file != null)
			{
				if (nodeData._numSelectedFiles > 0)
				{
					switch (nodeData._action)
					{
						case TreeNodeAction.Delete:
							filesToDelete.Add(nodeData._file);
							break;
						case TreeNodeAction.RemoveExcluded:
							filesToRemoveExcluded.Add(nodeData._file);
							break;
						default:
							filesToSync.Add(nodeData._file);
							break;
					}
				}
				return;
			}

			// If the whole folder is being removed, delete it in one recursive call rather than enumerating and deleting each
			// file individually (much faster for large folders). Don't recurse into it - the recursive delete handles
			// its contents - but record the files/folders it contains so the success summary stays accurate.
			if (nodeData._folder != null && nodeData._folder._emptyAfterClean && nodeData._numSelectedFiles == nodeData._numFiles)
			{
				(int fileCount, int folderCount) = CountContents(nodeData._folder);
				directoriesToDelete.Add((nodeData._folder._directory, fileCount, folderCount));
				return;
			}

			// Otherwise recurse into the partially-selected folder.
			if (nodeData._children != null)
			{
				foreach (TreeNode childNode in nodeData._children)
				{
					TreeNodeData childNodeData = childNode.Tag as TreeNodeData ?? throw new InvalidOperationException("Missing node data");
					FindSelection(childNodeData, filesToSync, filesToRemoveExcluded, filesToDelete, directoriesToDelete);
				}
			}
		}

		// Counts the files to delete and folders (including the folder itself) under a folder being removed wholesale, so the
		// recursive delete can credit accurate counts to the success summary.
		private static (int FileCount, int FolderCount) CountContents(FolderToClean folder)
		{
			int fileCount = folder._filesToDelete.Count;
			int folderCount = 1;
			foreach (FolderToClean subFolder in folder._nameToSubFolder.Values)
			{
				(int subFiles, int subFolders) = CountContents(subFolder);
				fileCount += subFiles;
				folderCount += subFolders;
			}
			return (fileCount, folderCount);
		}

		private void SelectAllBtn_Click(object sender, EventArgs e)
		{
			foreach (TreeNode? node in TreeView.Nodes)
			{
				if (node != null)
				{
					SetSelected(node, SelectionType.All);
				}
			}
		}

		private void SelectMissingBtn_Click(object sender, EventArgs e)
		{
			foreach (TreeNode? node in TreeView.Nodes)
			{
				if (node != null)
				{
					SetSelected(node, SelectionType.Missing);
				}
			}
		}

		private void SelectExcludedBtn_Click(object sender, EventArgs e)
		{
			foreach (TreeNode? node in TreeView.Nodes)
			{
				if (node != null)
				{
					SetSelected(node, SelectionType.Excluded);
				}
			}
		}

		private void FolderContextMenu_SelectAll_Click(object sender, EventArgs e)
		{
			TreeNode node = (TreeNode)FolderContextMenu.Tag!;
			SetSelected(node, SelectionType.All);
		}

		private void FolderContextMenu_SelectSafeToDelete_Click(object sender, EventArgs e)
		{
			TreeNode node = (TreeNode)FolderContextMenu.Tag!;
			SetSelected(node, SelectionType.SafeToDelete);
		}

		private void FolderContextMenu_SelectExcluded_Click(object sender, EventArgs e)
		{
			TreeNode node = (TreeNode)FolderContextMenu.Tag!;
			SetSelected(node, SelectionType.Excluded);
		}

		private void FolderContextMenu_SelectEmptyFolder_Click(object sender, EventArgs e)
		{
			TreeNode node = (TreeNode)FolderContextMenu.Tag!;
			SetSelected(node, SelectionType.Empty);
		}

		private void FolderContextMenu_SelectNone_Click(object sender, EventArgs e)
		{
			TreeNode node = (TreeNode)FolderContextMenu.Tag!;
			SetSelected(node, SelectionType.None);
		}

		private void FolderContextMenu_OpenWithExplorer_Click(object sender, EventArgs e)
		{
			TreeNode node = (TreeNode)FolderContextMenu.Tag!;
			TreeNodeData? nodeData = node.Tag as TreeNodeData;

			if (nodeData?._folder != null)
			{
				Process.Start("explorer.exe", String.Format("\"{0}\"", nodeData._folder._directory.FullName));
			}
			else if (nodeData?._file != null)
			{
				Process.Start("explorer.exe", String.Format("\"{0}\"", nodeData._file.Directory!.FullName));
			}
		}

		/// <summary>
		/// A small green circle containing a white tick, drawn to the left of the "Cleaned Workspace" success message. The area
		/// outside the circle is left transparent so it blends with the window background at any theme.
		/// </summary>
		private sealed class SuccessTickIcon : Control
		{
			public SuccessTickIcon()
			{
				DoubleBuffered = true;
				SetStyle(ControlStyles.SupportsTransparentBackColor, true);
				BackColor = Color.Transparent;
			}

			protected override void OnPaint(PaintEventArgs e)
			{
				int size = Math.Min(Width, Height);
				if (size <= 0)
				{
					return;
				}

				e.Graphics.SmoothingMode = SmoothingMode.AntiAlias;

				Rectangle circle = new Rectangle(0, 0, size - 1, size - 1);
				using (SolidBrush green = new SolidBrush(Color.FromArgb(46, 160, 67)))
				{
					e.Graphics.FillEllipse(green, circle);
				}

				using (Pen tickPen = new Pen(Color.White, Math.Max(2f, size / 9f)))
				{
					tickPen.StartCap = LineCap.Round;
					tickPen.EndCap = LineCap.Round;
					tickPen.LineJoin = LineJoin.Round;
					PointF p1 = new PointF(size * 0.27f, size * 0.52f);
					PointF p2 = new PointF(size * 0.43f, size * 0.68f);
					PointF p3 = new PointF(size * 0.73f, size * 0.34f);
					e.Graphics.DrawLines(tickPen, new[] { p1, p2, p3 });
				}
			}
		}

		/// <summary>
		/// A lightweight progress indicator that slides a coloured segment across when indeterminate, so its colour can match
		/// the tab highlight (a themed marquee ProgressBar's colour can't be set reliably). When <see cref="Progress"/> is set
		/// it instead draws a proportional fill, so the same control covers both the indeterminate and determinate stages.
		/// </summary>
		private sealed class MarqueeBar : Control
		{
			readonly System.Windows.Forms.Timer _timer = new System.Windows.Forms.Timer();
			int _phase;
			double? _progress;

			// Set in code, never by the designer.
			[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
			public Color BarColor { get; set; } = SystemColors.Highlight;

			/// <summary>0-1 completion fraction for the determinate fill, or null for the indeterminate sliding marquee.</summary>
			[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
			public double? Progress
			{
				get => _progress;
				set
				{
					_progress = value;
					// The sliding animation only runs while indeterminate; a determinate fill just repaints when the value changes.
					if (value.HasValue || !Visible)
					{
						_timer.Stop();
					}
					else
					{
						_timer.Start();
					}
					Invalidate();
				}
			}

			public MarqueeBar()
			{
				DoubleBuffered = true;
				_timer.Interval = 30;
				_timer.Tick += Timer_Tick;
			}

			protected override void OnVisibleChanged(EventArgs e)
			{
				base.OnVisibleChanged(e);
				if (Visible && !_progress.HasValue)
				{
					_timer.Start();
				}
				else
				{
					_timer.Stop();
				}
			}

			private void Timer_Tick(object? sender, EventArgs e)
			{
				_phase += Math.Max(1, (int)(6 * DeviceDpi / 96.0));
				if (_phase > 1000000)
				{
					_phase = 0;
				}
				Invalidate();
			}

			protected override void OnPaint(PaintEventArgs e)
			{
				e.Graphics.Clear(BackColor);

				int width = ClientSize.Width;
				int height = ClientSize.Height;
				if (width <= 0 || height <= 0)
				{
					return;
				}

				if (_progress.HasValue)
				{
					// Determinate: fill proportionally from the left.
					int fillWidth = (int)Math.Round(width * Math.Clamp(_progress.Value, 0.0, 1.0));
					if (fillWidth > 0)
					{
						using (SolidBrush brush = new SolidBrush(BarColor))
						{
							e.Graphics.FillRectangle(brush, 0, 0, fillWidth, height);
						}
					}
					return;
				}

				int segmentWidth = Math.Max(width / 4, 1);
				int range = width + segmentWidth;
				int pos = _phase % range;
				int left = pos - segmentWidth;
				int drawLeft = Math.Max(left, 0);
				int drawRight = Math.Min(left + segmentWidth, width);
				if (drawRight > drawLeft)
				{
					using (SolidBrush brush = new SolidBrush(BarColor))
					{
						e.Graphics.FillRectangle(brush, drawLeft, 0, drawRight - drawLeft, height);
					}
				}
			}

			protected override void Dispose(bool disposing)
			{
				if (disposing)
				{
					_timer.Dispose();
				}
				base.Dispose(disposing);
			}
		}
	}
}
