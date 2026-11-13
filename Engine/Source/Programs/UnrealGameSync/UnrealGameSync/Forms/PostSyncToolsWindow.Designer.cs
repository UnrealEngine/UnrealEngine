// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealGameSync.Forms
{
	partial class PostSyncToolsWindow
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
			base.Dispose(disposing);
		}

		#region Windows Form Designer generated code

		/// <summary>
		/// Required method for Designer support - do not modify
		/// the contents of this method with the code editor.
		/// </summary>
		private void InitializeComponent()
		{
			System.ComponentModel.ComponentResourceManager resources = new System.ComponentModel.ComponentResourceManager(typeof(PostSyncToolsWindow));
			PostSyncStepsGrid = new System.Windows.Forms.DataGridView();
			PostSyncFileNameColumn = new System.Windows.Forms.DataGridViewTextBoxColumn();
			PostSyncArgumentsColumn = new System.Windows.Forms.DataGridViewTextBoxColumn();
			AddPostSyncBtn = new System.Windows.Forms.Button();
			RemovePostSyncBtn = new System.Windows.Forms.Button();
			PostSyncHelpTextBox = new HelpTextBox();
			OkButton = new System.Windows.Forms.Button();
			CancButton = new System.Windows.Forms.Button();
			((System.ComponentModel.ISupportInitialize)PostSyncStepsGrid).BeginInit();
			SuspendLayout();
			//
			// PostSyncStepsGrid
			//
			PostSyncStepsGrid.Anchor = System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left | System.Windows.Forms.AnchorStyles.Right;
			PostSyncStepsGrid.AllowUserToAddRows = false;
			PostSyncStepsGrid.AllowUserToResizeRows = false;
			PostSyncStepsGrid.AutoSizeColumnsMode = System.Windows.Forms.DataGridViewAutoSizeColumnsMode.Fill;
			PostSyncStepsGrid.ColumnHeadersHeightSizeMode = System.Windows.Forms.DataGridViewColumnHeadersHeightSizeMode.AutoSize;
			PostSyncStepsGrid.Columns.AddRange(new System.Windows.Forms.DataGridViewColumn[] { PostSyncFileNameColumn, PostSyncArgumentsColumn });
			PostSyncStepsGrid.Location = new System.Drawing.Point(12, 12);
			PostSyncStepsGrid.Name = "PostSyncStepsGrid";
			PostSyncStepsGrid.RowHeadersWidth = 25;
			PostSyncStepsGrid.SelectionMode = System.Windows.Forms.DataGridViewSelectionMode.RowHeaderSelect;
			PostSyncStepsGrid.Size = new System.Drawing.Size(748, 285);
			PostSyncStepsGrid.TabIndex = 0;
			//
			// PostSyncFileNameColumn
			//
			PostSyncFileNameColumn.FillWeight = 35F;
			PostSyncFileNameColumn.HeaderText = "File Name";
			PostSyncFileNameColumn.Name = "PostSyncFileNameColumn";
			//
			// PostSyncArgumentsColumn
			//
			PostSyncArgumentsColumn.FillWeight = 65F;
			PostSyncArgumentsColumn.HeaderText = "Arguments";
			PostSyncArgumentsColumn.Name = "PostSyncArgumentsColumn";
			//
			// AddPostSyncBtn
			//
			AddPostSyncBtn.Anchor = System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Right;
			AddPostSyncBtn.Location = new System.Drawing.Point(768, 12);
			AddPostSyncBtn.Name = "AddPostSyncBtn";
			AddPostSyncBtn.Size = new System.Drawing.Size(120, 27);
			AddPostSyncBtn.TabIndex = 1;
			AddPostSyncBtn.Text = "Add";
			AddPostSyncBtn.UseVisualStyleBackColor = true;
			AddPostSyncBtn.Click += AddPostSyncBtn_Click;
			//
			// RemovePostSyncBtn
			//
			RemovePostSyncBtn.Anchor = System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Right;
			RemovePostSyncBtn.Location = new System.Drawing.Point(768, 45);
			RemovePostSyncBtn.Name = "RemovePostSyncBtn";
			RemovePostSyncBtn.Size = new System.Drawing.Size(120, 27);
			RemovePostSyncBtn.TabIndex = 2;
			RemovePostSyncBtn.Text = "Remove";
			RemovePostSyncBtn.UseVisualStyleBackColor = true;
			RemovePostSyncBtn.Click += RemovePostSyncBtn_Click;
			//
			// PostSyncHelpTextBox
			//
			PostSyncHelpTextBox.Anchor = System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Left | System.Windows.Forms.AnchorStyles.Right;
			PostSyncHelpTextBox.BorderStyle = System.Windows.Forms.BorderStyle.None;
			PostSyncHelpTextBox.ForeColor = System.Drawing.SystemColors.GrayText;
			PostSyncHelpTextBox.Location = new System.Drawing.Point(12, 305);
			PostSyncHelpTextBox.Name = "PostSyncHelpTextBox";
			PostSyncHelpTextBox.ReadOnly = true;
			PostSyncHelpTextBox.Size = new System.Drawing.Size(748, 16);
			PostSyncHelpTextBox.TabIndex = 3;
			PostSyncHelpTextBox.TabStop = false;
			PostSyncHelpTextBox.Text = "Variables: $(SyncedFileNames), $(ConfigFile), $(GlobalJsonFile), $(WorkspaceSettings), $(ProjectSettings), $(StreamPrefix)";
			//
			// OkButton
			//
			OkButton.Anchor = System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right;
			OkButton.Location = new System.Drawing.Point(704, 331);
			OkButton.Name = "OkButton";
			OkButton.Size = new System.Drawing.Size(89, 27);
			OkButton.TabIndex = 4;
			OkButton.Text = "Ok";
			OkButton.UseVisualStyleBackColor = true;
			OkButton.Click += OkButton_Click;
			//
			// CancButton
			//
			CancButton.Anchor = System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right;
			CancButton.DialogResult = System.Windows.Forms.DialogResult.Cancel;
			CancButton.Location = new System.Drawing.Point(799, 331);
			CancButton.Name = "CancButton";
			CancButton.Size = new System.Drawing.Size(89, 27);
			CancButton.TabIndex = 5;
			CancButton.Text = "Cancel";
			CancButton.UseVisualStyleBackColor = true;
			CancButton.Click += CancButton_Click;
			//
			// PostSyncToolsWindow
			//
			AcceptButton = OkButton;
			AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
			AutoScaleMode = System.Windows.Forms.AutoScaleMode.Dpi;
			CancelButton = CancButton;
			ClientSize = new System.Drawing.Size(900, 370);
			Controls.Add(PostSyncStepsGrid);
			Controls.Add(AddPostSyncBtn);
			Controls.Add(RemovePostSyncBtn);
			Controls.Add(PostSyncHelpTextBox);
			Controls.Add(OkButton);
			Controls.Add(CancButton);
			Font = new System.Drawing.Font("Segoe UI", 9F);
			Icon = (System.Drawing.Icon)resources.GetObject("$this.Icon");
			MinimumSize = new System.Drawing.Size(480, 280);
			Name = "PostSyncToolsWindow";
			ShowInTaskbar = false;
			StartPosition = System.Windows.Forms.FormStartPosition.CenterParent;
			Text = "Post-Sync Tools";
			((System.ComponentModel.ISupportInitialize)PostSyncStepsGrid).EndInit();
			ResumeLayout(false);
		}

		#endregion

		private System.Windows.Forms.DataGridView PostSyncStepsGrid;
		private System.Windows.Forms.DataGridViewTextBoxColumn PostSyncFileNameColumn;
		private System.Windows.Forms.DataGridViewTextBoxColumn PostSyncArgumentsColumn;
		private System.Windows.Forms.Button AddPostSyncBtn;
		private System.Windows.Forms.Button RemovePostSyncBtn;
		private HelpTextBox PostSyncHelpTextBox;
		private System.Windows.Forms.Button OkButton;
		private System.Windows.Forms.Button CancButton;
	}
}
