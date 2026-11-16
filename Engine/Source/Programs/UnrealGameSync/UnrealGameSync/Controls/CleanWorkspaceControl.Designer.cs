// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealGameSync
{
	partial class CleanWorkspaceControl
	{
		/// <summary>
		/// Required designer variable.
		/// </summary>
		private System.ComponentModel.IContainer components = null;

		/// <summary>
		/// Clean up any resources being used.
		/// </summary>
		/// <param name="disposing">true if managed resources should be disposed; otherwise, false.</param>
		protected override void Dispose(bool disposing)
		{
			if (disposing && (components != null))
			{
				components.Dispose();
			}
			if (disposing)
			{
				// Cancel any in-flight background phase before the form (and its controls) go away.
				_cancellationSource?.Cancel();
				_cancellationSource?.Dispose();

				// Dispose the controls created in code (the rest are disposed via the Controls collection / components).
				_successIcon.Dispose();
			}
			base.Dispose(disposing);
		}

		#region Windows Form Designer generated code

		/// <summary>
		/// Required method for Designer support - do not modify
		/// the contents of this method with the code editor.
		/// </summary>
		private void InitializeComponent()
		{
			this.components = new System.ComponentModel.Container();
			this.TreeView = new System.Windows.Forms.TreeView();
			this.CleanBtn = new System.Windows.Forms.Button();
			this.CancelBtn = new System.Windows.Forms.Button();
			this.label1 = new System.Windows.Forms.Label();
			this.SelectAllBtn = new System.Windows.Forms.Button();
			this.FolderContextMenu = new System.Windows.Forms.ContextMenuStrip(this.components);
			this.ButtonToolTip = new System.Windows.Forms.ToolTip(this.components);
			this.FolderContextMenu_SelectAll = new System.Windows.Forms.ToolStripMenuItem();
			this.FolderContextMenu_SelectSafeToDelete = new System.Windows.Forms.ToolStripMenuItem();
			this.FolderContextMenu_SelectEmptyFolder = new System.Windows.Forms.ToolStripMenuItem();
			this.FolderContextMenu_SelectNone = new System.Windows.Forms.ToolStripMenuItem();
			this.toolStripSeparator1 = new System.Windows.Forms.ToolStripSeparator();
			this.FolderContextMenu_OpenWithExplorer = new System.Windows.Forms.ToolStripMenuItem();
			this.SelectMissingBtn = new System.Windows.Forms.Button();
			this.SelectExcludedBtn = new System.Windows.Forms.Button();
			this.FolderContextMenu_SelectExcluded = new System.Windows.Forms.ToolStripMenuItem();
			this.StatusLabel = new System.Windows.Forms.Label();
			this.StatusTitleLabel = new System.Windows.Forms.Label();
			this.StatusProgressBar = new MarqueeBar();
			this.ErrorTextBox = new System.Windows.Forms.TextBox();
			this.FolderContextMenu.SuspendLayout();
			this.SuspendLayout();
			// 
			// TreeView
			// 
			this.TreeView.Anchor = ((System.Windows.Forms.AnchorStyles)((((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Bottom) 
            | System.Windows.Forms.AnchorStyles.Left) 
            | System.Windows.Forms.AnchorStyles.Right)));
			this.TreeView.HideSelection = false;
			this.TreeView.Location = new System.Drawing.Point(14, 42);
			this.TreeView.Name = "TreeView";
			this.TreeView.Size = new System.Drawing.Size(801, 496);
			this.TreeView.TabIndex = 0;
			this.TreeView.DrawNode += new System.Windows.Forms.DrawTreeNodeEventHandler(this.TreeView_DrawNode);
			this.TreeView.NodeMouseClick += new System.Windows.Forms.TreeNodeMouseClickEventHandler(this.TreeView_NodeMouseClick);
			// 
			// CleanBtn
			// 
			this.CleanBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right)));
			this.CleanBtn.DialogResult = System.Windows.Forms.DialogResult.OK;
			this.CleanBtn.Location = new System.Drawing.Point(548, 548);
			this.CleanBtn.Name = "CleanBtn";
			this.CleanBtn.Size = new System.Drawing.Size(160, 38);
			this.CleanBtn.TabIndex = 1;
			this.CleanBtn.Text = "Clean Files";
			this.CleanBtn.UseVisualStyleBackColor = true;
			this.CleanBtn.Click += new System.EventHandler(this.CleanBtn_Click);
			// 
			// CancelBtn
			// 
			this.CancelBtn.Anchor = System.Windows.Forms.AnchorStyles.None;
			this.CancelBtn.DialogResult = System.Windows.Forms.DialogResult.Cancel;
			this.CancelBtn.Location = new System.Drawing.Point(714, 548);
			this.CancelBtn.Name = "CancelBtn";
			this.CancelBtn.Size = new System.Drawing.Size(101, 38);
			this.CancelBtn.TabIndex = 2;
			this.CancelBtn.Text = "Cancel";
			this.CancelBtn.UseVisualStyleBackColor = true;
			this.CancelBtn.Click += new System.EventHandler(this.CancelBtn_Click);
			//
			// label1
			// 
			this.label1.Anchor = ((System.Windows.Forms.AnchorStyles)(((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Left) 
            | System.Windows.Forms.AnchorStyles.Right)));
			this.label1.AutoSize = true;
			this.label1.Location = new System.Drawing.Point(12, 6);
			this.label1.Name = "label1";
			this.label1.Size = new System.Drawing.Size(776, 15);
			this.label1.TabIndex = 3;
			this.label1.Text = "The following differences were found against Perforce. Check any files you wish t" +
    "o clean. Files which can be cleaned safely are checked by default.";
			// 
			// SelectAllBtn
			// 
			this.SelectAllBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left)));
			this.SelectAllBtn.Location = new System.Drawing.Point(12, 548);
			this.SelectAllBtn.Name = "SelectAllBtn";
			this.SelectAllBtn.Size = new System.Drawing.Size(150, 38);
			this.SelectAllBtn.TabIndex = 4;
			this.SelectAllBtn.Text = "Select All";
			this.ButtonToolTip.SetToolTip(this.SelectAllBtn, "Selects everything listed: files to re-sync, files your sync filter excludes, and every untracked file and empty folder.\nUntracked files are deleted permanently, so check the list before cleaning.");
			this.SelectAllBtn.UseVisualStyleBackColor = true;
			this.SelectAllBtn.Click += new System.EventHandler(this.SelectAllBtn_Click);
			// 
			// FolderContextMenu
			// 
			this.FolderContextMenu.Items.AddRange(new System.Windows.Forms.ToolStripItem[] {
            this.FolderContextMenu_SelectAll,
            this.FolderContextMenu_SelectSafeToDelete,
            this.FolderContextMenu_SelectEmptyFolder,
            this.FolderContextMenu_SelectExcluded,
            this.FolderContextMenu_SelectNone,
            this.toolStripSeparator1,
            this.FolderContextMenu_OpenWithExplorer});
			this.FolderContextMenu.Name = "FolderContextMenu";
			this.FolderContextMenu.Size = new System.Drawing.Size(233, 142);
			// 
			// FolderContextMenu_SelectAll
			// 
			this.FolderContextMenu_SelectAll.Name = "FolderContextMenu_SelectAll";
			this.FolderContextMenu_SelectAll.Size = new System.Drawing.Size(183, 22);
			this.FolderContextMenu_SelectAll.Text = "Select All";
			this.FolderContextMenu_SelectAll.Click += new System.EventHandler(this.FolderContextMenu_SelectAll_Click);
			// 
			// FolderContextMenu_SelectSafeToDelete
			// 
			this.FolderContextMenu_SelectSafeToDelete.Name = "FolderContextMenu_SelectSafeToDelete";
			this.FolderContextMenu_SelectSafeToDelete.Size = new System.Drawing.Size(183, 22);
			this.FolderContextMenu_SelectSafeToDelete.Text = "Select Safe to Delete";
			this.FolderContextMenu_SelectSafeToDelete.Click += new System.EventHandler(this.FolderContextMenu_SelectSafeToDelete_Click);
			// 
			// FolderContextMenu_SelectEmptyFolder
			// 
			this.FolderContextMenu_SelectEmptyFolder.Name = "FolderContextMenu_SelectEmptyFolder";
			this.FolderContextMenu_SelectEmptyFolder.Size = new System.Drawing.Size(183, 22);
			this.FolderContextMenu_SelectEmptyFolder.Text = "Select Empty Folders";
			this.FolderContextMenu_SelectEmptyFolder.Click += new System.EventHandler(this.FolderContextMenu_SelectEmptyFolder_Click);
			//
			// FolderContextMenu_SelectExcluded
			//
			this.FolderContextMenu_SelectExcluded.Name = "FolderContextMenu_SelectExcluded";
			this.FolderContextMenu_SelectExcluded.Size = new System.Drawing.Size(232, 22);
			this.FolderContextMenu_SelectExcluded.Text = "Select Excluded by Sync Filter";
			this.FolderContextMenu_SelectExcluded.Click += new System.EventHandler(this.FolderContextMenu_SelectExcluded_Click);
			// 
			// FolderContextMenu_SelectNone
			// 
			this.FolderContextMenu_SelectNone.Name = "FolderContextMenu_SelectNone";
			this.FolderContextMenu_SelectNone.Size = new System.Drawing.Size(183, 22);
			this.FolderContextMenu_SelectNone.Text = "Select None";
			this.FolderContextMenu_SelectNone.Click += new System.EventHandler(this.FolderContextMenu_SelectNone_Click);
			// 
			// toolStripSeparator1
			// 
			this.toolStripSeparator1.Name = "toolStripSeparator1";
			this.toolStripSeparator1.Size = new System.Drawing.Size(180, 6);
			// 
			// FolderContextMenu_OpenWithExplorer
			// 
			this.FolderContextMenu_OpenWithExplorer.Name = "FolderContextMenu_OpenWithExplorer";
			this.FolderContextMenu_OpenWithExplorer.Size = new System.Drawing.Size(183, 22);
			this.FolderContextMenu_OpenWithExplorer.Text = "Open with Explorer...";
			this.FolderContextMenu_OpenWithExplorer.Click += new System.EventHandler(this.FolderContextMenu_OpenWithExplorer_Click);
			// 
			// SelectMissingBtn
			// 
			this.SelectMissingBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left)));
			this.SelectMissingBtn.Location = new System.Drawing.Point(168, 548);
			this.SelectMissingBtn.Name = "SelectMissingBtn";
			this.SelectMissingBtn.Size = new System.Drawing.Size(150, 38);
			this.SelectMissingBtn.TabIndex = 5;
			this.SelectMissingBtn.Text = "Select Missing";
			this.ButtonToolTip.SetToolTip(this.SelectMissingBtn, "Selects only files that are missing or modified and need re-syncing.");
			this.SelectMissingBtn.UseVisualStyleBackColor = true;
			this.SelectMissingBtn.Click += new System.EventHandler(this.SelectMissingBtn_Click);
			//
			// SelectExcludedBtn
			//
			this.SelectExcludedBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left)));
			this.SelectExcludedBtn.Location = new System.Drawing.Point(324, 548);
			this.SelectExcludedBtn.Name = "SelectExcludedBtn";
			this.SelectExcludedBtn.Size = new System.Drawing.Size(150, 38);
			this.SelectExcludedBtn.TabIndex = 10;
			this.SelectExcludedBtn.Text = "Select Excluded";
			this.ButtonToolTip.SetToolTip(this.SelectExcludedBtn, "Selects only files your sync filter excludes that are still in your workspace, so Clean removes them from the workspace.\nIf you want a full clean choose Select All instead.");
			this.SelectExcludedBtn.UseVisualStyleBackColor = true;
			this.SelectExcludedBtn.Visible = false;
			this.SelectExcludedBtn.Click += new System.EventHandler(this.SelectExcludedBtn_Click);
			//
			// StatusLabel
			//
			this.StatusLabel.Anchor = System.Windows.Forms.AnchorStyles.None;
			this.StatusLabel.Location = new System.Drawing.Point(14, 250);
			this.StatusLabel.Name = "StatusLabel";
			this.StatusLabel.Size = new System.Drawing.Size(801, 23);
			this.StatusLabel.TabIndex = 6;
			this.StatusLabel.Text = "Querying files in Perforce, please wait...";
			this.StatusLabel.TextAlign = System.Drawing.ContentAlignment.MiddleCenter;
			this.StatusLabel.Visible = false;
			//
			// StatusTitleLabel
			//
			this.StatusTitleLabel.Anchor = System.Windows.Forms.AnchorStyles.None;
			this.StatusTitleLabel.AutoSize = false;
			this.StatusTitleLabel.Font = new System.Drawing.Font("Segoe UI", 12F, System.Drawing.FontStyle.Bold, System.Drawing.GraphicsUnit.Point);
			this.StatusTitleLabel.Location = new System.Drawing.Point(14, 218);
			this.StatusTitleLabel.Name = "StatusTitleLabel";
			this.StatusTitleLabel.Size = new System.Drawing.Size(801, 30);
			this.StatusTitleLabel.TabIndex = 9;
			this.StatusTitleLabel.Text = "Cleaning Workspace";
			this.StatusTitleLabel.TextAlign = System.Drawing.ContentAlignment.MiddleCenter;
			this.StatusTitleLabel.Visible = false;
			//
			// StatusProgressBar
			//
			this.StatusProgressBar.Anchor = System.Windows.Forms.AnchorStyles.None;
			this.StatusProgressBar.Location = new System.Drawing.Point(264, 280);
			this.StatusProgressBar.Name = "StatusProgressBar";
			this.StatusProgressBar.Size = new System.Drawing.Size(300, 23);
			this.StatusProgressBar.TabIndex = 7;
			this.StatusProgressBar.Visible = false;
			//
			// ErrorTextBox
			//
			this.ErrorTextBox.Anchor = ((System.Windows.Forms.AnchorStyles)((((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Bottom)
            | System.Windows.Forms.AnchorStyles.Left)
            | System.Windows.Forms.AnchorStyles.Right)));
			this.ErrorTextBox.Location = new System.Drawing.Point(14, 42);
			this.ErrorTextBox.Multiline = true;
			this.ErrorTextBox.Name = "ErrorTextBox";
			this.ErrorTextBox.ReadOnly = true;
			this.ErrorTextBox.ScrollBars = System.Windows.Forms.ScrollBars.Both;
			this.ErrorTextBox.Size = new System.Drawing.Size(801, 496);
			this.ErrorTextBox.TabIndex = 8;
			this.ErrorTextBox.Visible = false;
			this.ErrorTextBox.WordWrap = false;
			//
			// CleanWorkspaceControl
			//
			this.AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
			this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Inherit;
			this.Controls.Add(this.ErrorTextBox);
			this.Controls.Add(this.StatusProgressBar);
			this.Controls.Add(this.StatusTitleLabel);
			this.Controls.Add(this.StatusLabel);
			this.Controls.Add(this.SelectExcludedBtn);
			this.Controls.Add(this.SelectMissingBtn);
			this.Controls.Add(this.SelectAllBtn);
			this.Controls.Add(this.label1);
			this.Controls.Add(this.CancelBtn);
			this.Controls.Add(this.CleanBtn);
			this.Controls.Add(this.TreeView);
			this.Name = "CleanWorkspaceControl";
			this.Size = new System.Drawing.Size(827, 598);
			this.Load += new System.EventHandler(this.CleanWorkspaceControl_Load);
			this.FolderContextMenu.ResumeLayout(false);
			this.ResumeLayout(false);
			this.PerformLayout();

		}

		#endregion

		private System.Windows.Forms.TreeView TreeView;
		private System.Windows.Forms.Button CleanBtn;
		private System.Windows.Forms.Button CancelBtn;
		private System.Windows.Forms.Label label1;
		private System.Windows.Forms.Button SelectAllBtn;
		private System.Windows.Forms.ContextMenuStrip FolderContextMenu;
		private System.Windows.Forms.ToolStripMenuItem FolderContextMenu_SelectAll;
		private System.Windows.Forms.ToolStripMenuItem FolderContextMenu_SelectSafeToDelete;
		private System.Windows.Forms.ToolStripMenuItem FolderContextMenu_SelectEmptyFolder;
		private System.Windows.Forms.ToolStripMenuItem FolderContextMenu_SelectNone;
		private System.Windows.Forms.ToolStripSeparator toolStripSeparator1;
		private System.Windows.Forms.ToolStripMenuItem FolderContextMenu_OpenWithExplorer;
		private System.Windows.Forms.Button SelectMissingBtn;
		private System.Windows.Forms.Button SelectExcludedBtn;
		private System.Windows.Forms.ToolTip ButtonToolTip;
		private System.Windows.Forms.ToolStripMenuItem FolderContextMenu_SelectExcluded;
		private System.Windows.Forms.Label StatusLabel;
		private System.Windows.Forms.Label StatusTitleLabel;
		private MarqueeBar StatusProgressBar;
		private System.Windows.Forms.TextBox ErrorTextBox;
	}
}