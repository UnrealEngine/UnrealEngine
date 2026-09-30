// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealGameSync
{
	partial class FilterChangeWindow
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
			if (disposing)
			{
				components?.Dispose();
				_estimateCancellation?.Dispose();
				_estimateCancellation = null;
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
			this.GroupList = new System.Windows.Forms.ListView();
			this.LocationHeader = ((System.Windows.Forms.ColumnHeader)(new System.Windows.Forms.ColumnHeader()));
			this.FilesHeader = ((System.Windows.Forms.ColumnHeader)(new System.Windows.Forms.ColumnHeader()));
			this.SizeHeader = ((System.Windows.Forms.ColumnHeader)(new System.Windows.Forms.ColumnHeader()));
			this.SummaryLabel = new System.Windows.Forms.Label();
			this.KeepAllButton = new System.Windows.Forms.Button();
			this.RemoveAllButton = new System.Windows.Forms.Button();
			this.CancelBtn = new System.Windows.Forms.Button();
			this.RemoveAndSyncButton = new System.Windows.Forms.Button();
			this.EstimateButton = new System.Windows.Forms.Button();
			this.AlwaysRemoveCheckBox = new System.Windows.Forms.CheckBox();
			this.EstimateLabel = new System.Windows.Forms.Label();
			this.SearchTextBox = new UnrealGameSync.TextBoxWithCueBanner();
			this.ShownLabel = new System.Windows.Forms.Label();
			this.SuspendLayout();
			//
			// SearchTextBox
			//
			this.SearchTextBox.Anchor = ((System.Windows.Forms.AnchorStyles)(((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Left)
						| System.Windows.Forms.AnchorStyles.Right)));
			this.SearchTextBox.Location = new System.Drawing.Point(13, 52);
			this.SearchTextBox.Name = "SearchTextBox";
			this.SearchTextBox.Size = new System.Drawing.Size(755, 23);
			this.SearchTextBox.TabIndex = 9;
			this.SearchTextBox.TextChanged += new System.EventHandler(this.SearchTextBox_TextChanged);
			//
			// ShownLabel
			//
			this.ShownLabel.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Right)));
			this.ShownLabel.AutoEllipsis = true;
			this.ShownLabel.Location = new System.Drawing.Point(774, 51);
			this.ShownLabel.Name = "ShownLabel";
			this.ShownLabel.Size = new System.Drawing.Size(134, 24);
			this.ShownLabel.TabIndex = 10;
			this.ShownLabel.TextAlign = System.Drawing.ContentAlignment.MiddleRight;
			//
			// GroupList
			//
			this.GroupList.Anchor = ((System.Windows.Forms.AnchorStyles)((((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Bottom)
						| System.Windows.Forms.AnchorStyles.Left)
						| System.Windows.Forms.AnchorStyles.Right)));
			this.GroupList.Columns.AddRange(new System.Windows.Forms.ColumnHeader[] {
						this.LocationHeader,
						this.FilesHeader,
						this.SizeHeader});
			this.GroupList.FullRowSelect = true;
			this.GroupList.HeaderStyle = System.Windows.Forms.ColumnHeaderStyle.Nonclickable;
			this.GroupList.Location = new System.Drawing.Point(13, 81);
			this.GroupList.Name = "GroupList";
			this.GroupList.ShowGroups = false;
			this.GroupList.ShowItemToolTips = true;
			this.GroupList.Size = new System.Drawing.Size(895, 327);
			this.GroupList.TabIndex = 1;
			this.GroupList.UseCompatibleStateImageBehavior = false;
			this.GroupList.View = System.Windows.Forms.View.Details;
			this.GroupList.VirtualMode = true;
			this.GroupList.RetrieveVirtualItem += new System.Windows.Forms.RetrieveVirtualItemEventHandler(this.GroupList_RetrieveVirtualItem);
			this.GroupList.MouseDown += new System.Windows.Forms.MouseEventHandler(this.GroupList_MouseDown);
			this.GroupList.KeyDown += new System.Windows.Forms.KeyEventHandler(this.GroupList_KeyDown);
			this.GroupList.OwnerDraw = true;
			this.GroupList.DrawColumnHeader += new System.Windows.Forms.DrawListViewColumnHeaderEventHandler(this.GroupList_DrawColumnHeader);
			this.GroupList.DrawItem += new System.Windows.Forms.DrawListViewItemEventHandler(this.GroupList_DrawItem);
			this.GroupList.DrawSubItem += new System.Windows.Forms.DrawListViewSubItemEventHandler(this.GroupList_DrawSubItem);
			//
			// LocationHeader
			//
			this.LocationHeader.Text = "Remove | Directories";
			this.LocationHeader.Width = 520;
			//
			// FilesHeader
			//
			this.FilesHeader.Text = "Files";
			this.FilesHeader.TextAlign = System.Windows.Forms.HorizontalAlignment.Right;
			this.FilesHeader.Width = 90;
			//
			// SizeHeader
			//
			this.SizeHeader.Text = "Size";
			this.SizeHeader.TextAlign = System.Windows.Forms.HorizontalAlignment.Right;
			this.SizeHeader.Width = 100;
			//
			// SummaryLabel
			//
			this.SummaryLabel.Anchor = ((System.Windows.Forms.AnchorStyles)(((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Left)
						| System.Windows.Forms.AnchorStyles.Right)));
			this.SummaryLabel.Location = new System.Drawing.Point(10, 12);
			this.SummaryLabel.Name = "SummaryLabel";
			this.SummaryLabel.Size = new System.Drawing.Size(898, 34);
			this.SummaryLabel.TabIndex = 0;
			this.SummaryLabel.Text = "The sync filter has changed.";
			//
			// KeepAllButton
			//
			this.KeepAllButton.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left)));
			this.KeepAllButton.Location = new System.Drawing.Point(12, 442);
			this.KeepAllButton.Name = "KeepAllButton";
			this.KeepAllButton.DialogResult = System.Windows.Forms.DialogResult.OK;
			this.KeepAllButton.Size = new System.Drawing.Size(120, 26);
			this.KeepAllButton.TabIndex = 2;
			this.KeepAllButton.Text = "Keep all and sync";
			this.KeepAllButton.UseVisualStyleBackColor = true;
			this.KeepAllButton.Click += new System.EventHandler(this.KeepAll_Click);
			//
			// RemoveAllButton
			//
			this.RemoveAllButton.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left)));
			this.RemoveAllButton.Location = new System.Drawing.Point(138, 442);
			this.RemoveAllButton.Name = "RemoveAllButton";
			this.RemoveAllButton.Size = new System.Drawing.Size(104, 26);
			this.RemoveAllButton.TabIndex = 3;
			this.RemoveAllButton.Text = "Select all";
			this.RemoveAllButton.UseVisualStyleBackColor = true;
			this.RemoveAllButton.Click += new System.EventHandler(this.SelectAll_Click);
			//
			// EstimateButton
			//
			this.EstimateButton.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left)));
			this.EstimateButton.Location = new System.Drawing.Point(260, 442);
			this.EstimateButton.Name = "EstimateButton";
			this.EstimateButton.Size = new System.Drawing.Size(130, 26);
			this.EstimateButton.TabIndex = 6;
			this.EstimateButton.Text = "Estimate download...";
			this.EstimateButton.UseVisualStyleBackColor = true;
			this.EstimateButton.Click += new System.EventHandler(this.EstimateButton_Click);
			//
			// AlwaysRemoveCheckBox
			//
			this.AlwaysRemoveCheckBox.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left)));
			this.AlwaysRemoveCheckBox.AutoSize = true;
			this.AlwaysRemoveCheckBox.Location = new System.Drawing.Point(12, 416);
			this.AlwaysRemoveCheckBox.Name = "AlwaysRemoveCheckBox";
			this.AlwaysRemoveCheckBox.TabIndex = 8;
			this.AlwaysRemoveCheckBox.Text = "Do not ask again: always remove the files the sync filter excludes (Options > Always Delete Files)";
			this.AlwaysRemoveCheckBox.UseVisualStyleBackColor = true;
			//
			// EstimateLabel
			//
			this.EstimateLabel.Anchor = ((System.Windows.Forms.AnchorStyles)(((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left)
						| System.Windows.Forms.AnchorStyles.Right)));
			this.EstimateLabel.AutoEllipsis = true;
			this.EstimateLabel.Location = new System.Drawing.Point(396, 442);
			this.EstimateLabel.Name = "EstimateLabel";
			this.EstimateLabel.Size = new System.Drawing.Size(251, 26);
			this.EstimateLabel.TabIndex = 7;
			this.EstimateLabel.TextAlign = System.Drawing.ContentAlignment.MiddleLeft;
			//
			// CancelBtn
			//
			this.CancelBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right)));
			this.CancelBtn.DialogResult = System.Windows.Forms.DialogResult.Cancel;
			this.CancelBtn.Location = new System.Drawing.Point(821, 442);
			this.CancelBtn.Name = "CancelBtn";
			this.CancelBtn.Size = new System.Drawing.Size(87, 26);
			this.CancelBtn.TabIndex = 5;
			this.CancelBtn.Text = "Cancel";
			this.CancelBtn.UseVisualStyleBackColor = true;
			//
			// RemoveAndSyncButton
			//
			this.RemoveAndSyncButton.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right)));
			this.RemoveAndSyncButton.DialogResult = System.Windows.Forms.DialogResult.OK;
			this.RemoveAndSyncButton.Location = new System.Drawing.Point(655, 442);
			this.RemoveAndSyncButton.Name = "RemoveAndSyncButton";
			this.RemoveAndSyncButton.Size = new System.Drawing.Size(160, 26);
			this.RemoveAndSyncButton.TabIndex = 4;
			this.RemoveAndSyncButton.Text = "Remove checked and sync";
			this.RemoveAndSyncButton.UseVisualStyleBackColor = true;
			this.RemoveAndSyncButton.Click += new System.EventHandler(this.RemoveAndSyncButton_Click);
			//
			// FilterChangeWindow
			//
			this.AcceptButton = this.CancelBtn;
			this.AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
			this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Dpi;
			this.CancelButton = this.CancelBtn;
			this.ClientSize = new System.Drawing.Size(920, 480);
			this.Controls.Add(this.ShownLabel);
			this.Controls.Add(this.SearchTextBox);
			this.Controls.Add(this.AlwaysRemoveCheckBox);
			this.Controls.Add(this.EstimateLabel);
			this.Controls.Add(this.EstimateButton);
			this.Controls.Add(this.RemoveAndSyncButton);
			this.Controls.Add(this.CancelBtn);
			this.Controls.Add(this.RemoveAllButton);
			this.Controls.Add(this.KeepAllButton);
			this.Controls.Add(this.SummaryLabel);
			this.Controls.Add(this.GroupList);
			this.MinimumSize = new System.Drawing.Size(560, 320);
			this.Name = "FilterChangeWindow";
			this.ShowInTaskbar = false;
			this.StartPosition = System.Windows.Forms.FormStartPosition.CenterParent;
			this.Text = "Sync Filter Changed";
			this.ResumeLayout(false);

		}

		#endregion

		private System.Windows.Forms.ListView GroupList;
		private System.Windows.Forms.ColumnHeader LocationHeader;
		private System.Windows.Forms.ColumnHeader FilesHeader;
		private System.Windows.Forms.ColumnHeader SizeHeader;
		private System.Windows.Forms.Label SummaryLabel;
		private System.Windows.Forms.Button KeepAllButton;
		private System.Windows.Forms.Button RemoveAllButton;
		private System.Windows.Forms.Button CancelBtn;
		private System.Windows.Forms.Button RemoveAndSyncButton;
		private System.Windows.Forms.Button EstimateButton;
		private System.Windows.Forms.Label EstimateLabel;
		private System.Windows.Forms.CheckBox AlwaysRemoveCheckBox;
		private UnrealGameSync.TextBoxWithCueBanner SearchTextBox;
		private System.Windows.Forms.Label ShownLabel;
	}
}
