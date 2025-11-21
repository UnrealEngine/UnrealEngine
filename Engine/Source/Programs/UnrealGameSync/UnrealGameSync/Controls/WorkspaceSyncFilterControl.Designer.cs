using System.Windows.Forms;

namespace UnrealGameSync.Controls
{
	partial class WorkspaceSyncFilterControl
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

		#region Component Designer generated code

		/// <summary> 
		/// Required method for Designer support - do not modify 
		/// the contents of this method with the code editor.
		/// </summary>
		private void InitializeComponent()
		{
			components = new System.ComponentModel.Container();
			ViewGroupBox = new GroupBox();
			tableLayoutPanel2 = new TableLayoutPanel();
			ViewDataGrid = new DataGridView();
			flowLayoutPanel2 = new FlowLayoutPanel();
			CopyViewsToClipBoard = new Button();
			SyntaxButton = new LinkLabel();
			CategoriesGroupBox = new GroupBox();
			flowLayoutPanel1 = new FlowLayoutPanel();
			SyncBaseContentCheckBox = new CheckBox();
			CategoriesCheckList = new CheckedListBox();
			PresetNameLabel = new Label();
			PresetComboBox = new ComboBox();
			SplitContainer = new SplitContainer();
			tableLayoutPanel1 = new TableLayoutPanel();
			groupBox1 = new GroupBox();
			tableLayoutPanel3 = new TableLayoutPanel();
			SyncLocalProjects = new CheckBox();
			SyncAllProjects = new CheckBox();
			IncludeAllProjectsInSolution = new CheckBox();
			GenerateUprojectSpecificSolution = new CheckBox();
			flowLayoutPanel3 = new FlowLayoutPanel();
			CategoriesToolTip = new ToolTip(components);
			SyncBaseContentToolTip = new ToolTip(components);
			ViewGroupBox.SuspendLayout();
			tableLayoutPanel2.SuspendLayout();
			((System.ComponentModel.ISupportInitialize)ViewDataGrid).BeginInit();
			flowLayoutPanel2.SuspendLayout();
			CategoriesGroupBox.SuspendLayout();
			flowLayoutPanel1.SuspendLayout();
			((System.ComponentModel.ISupportInitialize)SplitContainer).BeginInit();
			SplitContainer.Panel1.SuspendLayout();
			SplitContainer.Panel2.SuspendLayout();
			SplitContainer.SuspendLayout();
			tableLayoutPanel1.SuspendLayout();
			groupBox1.SuspendLayout();
			tableLayoutPanel3.SuspendLayout();
			flowLayoutPanel3.SuspendLayout();
			SuspendLayout();
			// 
			// ViewGroupBox
			// 
			ViewGroupBox.Controls.Add(tableLayoutPanel2);
			ViewGroupBox.Controls.Add(SyntaxButton);
			ViewGroupBox.Dock = DockStyle.Fill;
			ViewGroupBox.Location = new System.Drawing.Point(0, 0);
			ViewGroupBox.Name = "ViewGroupBox";
			ViewGroupBox.Padding = new Padding(16, 8, 16, 8);
			ViewGroupBox.Size = new System.Drawing.Size(1008, 304);
			ViewGroupBox.TabIndex = 5;
			ViewGroupBox.TabStop = false;
			ViewGroupBox.Text = "Custom View";
			// 
			// tableLayoutPanel2
			// 
			tableLayoutPanel2.ColumnCount = 1;
			tableLayoutPanel2.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100F));
			tableLayoutPanel2.Controls.Add(ViewDataGrid, 0, 1);
			tableLayoutPanel2.Controls.Add(flowLayoutPanel2, 0, 0);
			tableLayoutPanel2.Dock = DockStyle.Fill;
			tableLayoutPanel2.Location = new System.Drawing.Point(16, 23);
			tableLayoutPanel2.Name = "tableLayoutPanel2";
			tableLayoutPanel2.RowCount = 2;
			tableLayoutPanel2.RowStyles.Add(new RowStyle(SizeType.Absolute, 36F));
			tableLayoutPanel2.RowStyles.Add(new RowStyle());
			tableLayoutPanel2.Size = new System.Drawing.Size(976, 273);
			tableLayoutPanel2.TabIndex = 8;
			// 
			// ViewDataGrid
			// 
			ViewDataGrid.AllowUserToResizeColumns = false;
			ViewDataGrid.BackgroundColor = System.Drawing.SystemColors.Window;
			ViewDataGrid.BorderStyle = BorderStyle.None;
			ViewDataGrid.CellBorderStyle = DataGridViewCellBorderStyle.None;
			ViewDataGrid.Dock = DockStyle.Fill;
			ViewDataGrid.Font = new System.Drawing.Font("Courier New", 8F);
			ViewDataGrid.ImeMode = ImeMode.Off;
			ViewDataGrid.Location = new System.Drawing.Point(2, 38);
			ViewDataGrid.Margin = new Padding(2);
			ViewDataGrid.MultiSelect = false;
			ViewDataGrid.Name = "ViewDataGrid";
			ViewDataGrid.RowHeadersWidthSizeMode = DataGridViewRowHeadersWidthSizeMode.DisableResizing;
			ViewDataGrid.RowTemplate.Height = 18;
			ViewDataGrid.RowTemplate.Resizable = DataGridViewTriState.False;
			ViewDataGrid.ScrollBars = ScrollBars.Vertical;
			ViewDataGrid.SelectionMode = DataGridViewSelectionMode.FullRowSelect;
			ViewDataGrid.Size = new System.Drawing.Size(972, 270);
			ViewDataGrid.TabIndex = 6;
			// 
			// flowLayoutPanel2
			// 
			flowLayoutPanel2.Controls.Add(CopyViewsToClipBoard);
			flowLayoutPanel2.Dock = DockStyle.Fill;
			flowLayoutPanel2.Location = new System.Drawing.Point(3, 3);
			flowLayoutPanel2.Name = "flowLayoutPanel2";
			flowLayoutPanel2.Size = new System.Drawing.Size(970, 30);
			flowLayoutPanel2.TabIndex = 7;
			// 
			// CopyViewsToClipBoard
			// 
			CopyViewsToClipBoard.Location = new System.Drawing.Point(3, 3);
			CopyViewsToClipBoard.Name = "CopyViewsToClipBoard";
			CopyViewsToClipBoard.Size = new System.Drawing.Size(75, 23);
			CopyViewsToClipBoard.TabIndex = 0;
			CopyViewsToClipBoard.Text = "Copy";
			CopyViewsToClipBoard.UseVisualStyleBackColor = true;
			CopyViewsToClipBoard.Click += CopyViewsToClipBoard_Click;
			// 
			// SyntaxButton
			// 
			SyntaxButton.Anchor = AnchorStyles.Top | AnchorStyles.Right;
			SyntaxButton.AutoSize = true;
			SyntaxButton.Location = new System.Drawing.Point(933, 0);
			SyntaxButton.Name = "SyntaxButton";
			SyntaxButton.Size = new System.Drawing.Size(40, 13);
			SyntaxButton.TabIndex = 7;
			SyntaxButton.TabStop = true;
			SyntaxButton.Text = "Syntax";
			SyntaxButton.LinkClicked += SyntaxButton_LinkClicked;
			// 
			// CategoriesGroupBox
			// 
			CategoriesGroupBox.AutoSizeMode = AutoSizeMode.GrowAndShrink;
			CategoriesGroupBox.Controls.Add(flowLayoutPanel1);
			CategoriesGroupBox.Dock = DockStyle.Fill;
			CategoriesGroupBox.Location = new System.Drawing.Point(0, 139);
			CategoriesGroupBox.Margin = new Padding(0, 3, 0, 0);
			CategoriesGroupBox.Name = "CategoriesGroupBox";
			CategoriesGroupBox.Padding = new Padding(16, 8, 16, 8);
			CategoriesGroupBox.Size = new System.Drawing.Size(1008, 320);
			CategoriesGroupBox.TabIndex = 4;
			CategoriesGroupBox.TabStop = false;
			CategoriesGroupBox.Text = "Categories";
			// 
			// flowLayoutPanel1
			// 
			flowLayoutPanel1.AutoSize = true;
			flowLayoutPanel1.Controls.Add(SyncBaseContentCheckBox);
			flowLayoutPanel1.Controls.Add(CategoriesCheckList);
			flowLayoutPanel1.Dock = DockStyle.Fill;
			flowLayoutPanel1.Location = new System.Drawing.Point(16, 23);
			flowLayoutPanel1.Name = "flowLayoutPanel1";
			flowLayoutPanel1.Size = new System.Drawing.Size(976, 289);
			flowLayoutPanel1.TabIndex = 9;
			// 
			// SyncBaseContentCheckBox
			// 
			SyncBaseContentCheckBox.Anchor = AnchorStyles.Left | AnchorStyles.Right;
			SyncBaseContentCheckBox.AutoSize = true;
			SyncBaseContentCheckBox.Location = new System.Drawing.Point(3, 3);
			SyncBaseContentCheckBox.Name = "SyncBaseContentCheckBox";
			SyncBaseContentCheckBox.Padding = new Padding(1, 0, 0, 0);
			SyncBaseContentCheckBox.Size = new System.Drawing.Size(122, 17);
			SyncBaseContentCheckBox.TabIndex = 2;
			SyncBaseContentCheckBox.Text = "Sync Base Content";
			SyncBaseContentCheckBox.UseVisualStyleBackColor = true;
			// 
			// CategoriesCheckList
			// 
			CategoriesCheckList.BorderStyle = BorderStyle.None;
			CategoriesCheckList.CheckOnClick = true;
			CategoriesCheckList.FormattingEnabled = true;
			CategoriesCheckList.IntegralHeight = false;
			CategoriesCheckList.Location = new System.Drawing.Point(3, 26);
			CategoriesCheckList.Name = "CategoriesCheckList";
			CategoriesCheckList.Size = new System.Drawing.Size(970, 150);
			CategoriesCheckList.Sorted = true;
			CategoriesCheckList.TabIndex = 1;
			// 
			// PresetNameLabel
			// 
			PresetNameLabel.Anchor = AnchorStyles.Left | AnchorStyles.Right;
			PresetNameLabel.AutoSize = true;
			PresetNameLabel.Location = new System.Drawing.Point(3, 7);
			PresetNameLabel.Name = "PresetNameLabel";
			PresetNameLabel.Size = new System.Drawing.Size(38, 13);
			PresetNameLabel.TabIndex = 0;
			PresetNameLabel.Text = "Preset";
			PresetNameLabel.TextAlign = System.Drawing.ContentAlignment.MiddleRight;
			// 
			// PresetComboBox
			// 
			PresetComboBox.Anchor = AnchorStyles.Left | AnchorStyles.Right;
			PresetComboBox.DropDownStyle = ComboBoxStyle.DropDownList;
			PresetComboBox.FormattingEnabled = true;
			PresetComboBox.Location = new System.Drawing.Point(47, 3);
			PresetComboBox.Name = "PresetComboBox";
			PresetComboBox.Size = new System.Drawing.Size(121, 21);
			PresetComboBox.TabIndex = 1;
			// 
			// SplitContainer
			// 
			SplitContainer.Dock = DockStyle.Fill;
			SplitContainer.Location = new System.Drawing.Point(7, 7);
			SplitContainer.Name = "SplitContainer";
			SplitContainer.Orientation = Orientation.Horizontal;
			// 
			// SplitContainer.Panel1
			// 
			SplitContainer.Panel1.Controls.Add(tableLayoutPanel1);
			// 
			// SplitContainer.Panel2
			// 
			SplitContainer.Panel2.Controls.Add(ViewGroupBox);
			SplitContainer.Size = new System.Drawing.Size(1008, 786);
			SplitContainer.SplitterDistance = 470;
			SplitContainer.SplitterWidth = 12;
			SplitContainer.TabIndex = 8;
			// 
			// tableLayoutPanel1
			// 
			tableLayoutPanel1.AutoSize = true;
			tableLayoutPanel1.ColumnCount = 1;
			tableLayoutPanel1.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100F));
			tableLayoutPanel1.Controls.Add(groupBox1, 0, 0);
			tableLayoutPanel1.Controls.Add(CategoriesGroupBox, 0, 1);
			tableLayoutPanel1.Dock = DockStyle.Top;
			tableLayoutPanel1.Location = new System.Drawing.Point(0, 0);
			tableLayoutPanel1.Margin = new Padding(0);
			tableLayoutPanel1.Name = "tableLayoutPanel1";
			tableLayoutPanel1.RowCount = 2;
			tableLayoutPanel1.RowStyles.Add(new RowStyle());
			tableLayoutPanel1.RowStyles.Add(new RowStyle(SizeType.Percent, 100F));
			tableLayoutPanel1.Size = new System.Drawing.Size(1008, 459);
			tableLayoutPanel1.TabIndex = 8;
			// 
			// groupBox1
			// 
			groupBox1.AutoSize = true;
			groupBox1.Controls.Add(tableLayoutPanel3);
			groupBox1.Dock = DockStyle.Fill;
			groupBox1.Location = new System.Drawing.Point(0, 3);
			groupBox1.Margin = new Padding(0, 3, 0, 3);
			groupBox1.Name = "groupBox1";
			groupBox1.Padding = new Padding(16, 8, 16, 8);
			groupBox1.Size = new System.Drawing.Size(1008, 130);
			groupBox1.TabIndex = 8;
			groupBox1.TabStop = false;
			groupBox1.Text = "General";
			// 
			// tableLayoutPanel3
			// 
			tableLayoutPanel3.AutoSize = true;
			tableLayoutPanel3.ColumnCount = 2;
			tableLayoutPanel3.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50F));
			tableLayoutPanel3.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 50F));
			tableLayoutPanel3.Controls.Add(SyncLocalProjects, 1, 0);
			tableLayoutPanel3.Controls.Add(SyncAllProjects, 0, 0);
			tableLayoutPanel3.Controls.Add(IncludeAllProjectsInSolution, 0, 1);
			tableLayoutPanel3.Controls.Add(GenerateUprojectSpecificSolution, 1, 1);
			tableLayoutPanel3.Controls.Add(flowLayoutPanel3, 0, 2);
			tableLayoutPanel3.Dock = DockStyle.Fill;
			tableLayoutPanel3.Location = new System.Drawing.Point(16, 23);
			tableLayoutPanel3.Name = "tableLayoutPanel3";
			tableLayoutPanel3.RowCount = 3;
			tableLayoutPanel3.RowStyles.Add(new RowStyle(SizeType.Percent, 33.3333321F));
			tableLayoutPanel3.RowStyles.Add(new RowStyle(SizeType.Percent, 33.3333321F));
			tableLayoutPanel3.RowStyles.Add(new RowStyle(SizeType.Percent, 33.3333321F));
			tableLayoutPanel3.Size = new System.Drawing.Size(976, 99);
			tableLayoutPanel3.TabIndex = 96;
			// 
			// SyncLocalProjects
			// 
			SyncLocalProjects.Anchor = AnchorStyles.Left;
			SyncLocalProjects.AutoSize = true;
			SyncLocalProjects.Location = new System.Drawing.Point(491, 7);
			SyncLocalProjects.Name = "SyncLocalProjects";
			SyncLocalProjects.Size = new System.Drawing.Size(120, 17);
			SyncLocalProjects.TabIndex = 9;
			SyncLocalProjects.Text = "Sync local projects";
			SyncLocalProjects.UseVisualStyleBackColor = true;
			// 
			// SyncAllProjects
			// 
			SyncAllProjects.Anchor = AnchorStyles.Left;
			SyncAllProjects.AutoSize = true;
			SyncAllProjects.Location = new System.Drawing.Point(3, 7);
			SyncAllProjects.Name = "SyncAllProjects";
			SyncAllProjects.Size = new System.Drawing.Size(158, 17);
			SyncAllProjects.TabIndex = 6;
			SyncAllProjects.Text = "Sync all projects in stream";
			SyncAllProjects.UseVisualStyleBackColor = true;
			// 
			// IncludeAllProjectsInSolution
			// 
			IncludeAllProjectsInSolution.Anchor = AnchorStyles.Left;
			IncludeAllProjectsInSolution.AutoSize = true;
			IncludeAllProjectsInSolution.Location = new System.Drawing.Point(3, 39);
			IncludeAllProjectsInSolution.Name = "IncludeAllProjectsInSolution";
			IncludeAllProjectsInSolution.Size = new System.Drawing.Size(220, 17);
			IncludeAllProjectsInSolution.TabIndex = 7;
			IncludeAllProjectsInSolution.Text = "Include all synced projects in solution";
			IncludeAllProjectsInSolution.UseVisualStyleBackColor = true;
			// 
			// GenerateUprojectSpecificSolution
			// 
			GenerateUprojectSpecificSolution.Anchor = AnchorStyles.Left;
			GenerateUprojectSpecificSolution.AutoSize = true;
			GenerateUprojectSpecificSolution.Location = new System.Drawing.Point(491, 39);
			GenerateUprojectSpecificSolution.Name = "GenerateUprojectSpecificSolution";
			GenerateUprojectSpecificSolution.Size = new System.Drawing.Size(252, 17);
			GenerateUprojectSpecificSolution.TabIndex = 8;
			GenerateUprojectSpecificSolution.Text = "Generate minimal .uproject specific solution";
			GenerateUprojectSpecificSolution.UseVisualStyleBackColor = true;
			// 
			// flowLayoutPanel3
			// 
			flowLayoutPanel3.AutoSize = true;
			flowLayoutPanel3.Controls.Add(PresetNameLabel);
			flowLayoutPanel3.Controls.Add(PresetComboBox);
			flowLayoutPanel3.Dock = DockStyle.Fill;
			flowLayoutPanel3.Location = new System.Drawing.Point(3, 67);
			flowLayoutPanel3.Name = "flowLayoutPanel3";
			flowLayoutPanel3.Size = new System.Drawing.Size(482, 29);
			flowLayoutPanel3.TabIndex = 10;
			// 
			// CategoriesToolTip
			// 
			CategoriesToolTip.Active = false;
			// 
			// WorkspaceSyncFilterControl
			// 
			AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
			AutoScaleMode = AutoScaleMode.Dpi;
			BackColor = System.Drawing.SystemColors.Window;
			Controls.Add(SplitContainer);
			Font = new System.Drawing.Font("Segoe UI", 8.25F);
			Name = "WorkspaceSyncFilterControl";
			Padding = new Padding(7);
			Size = new System.Drawing.Size(1022, 800);
			ViewGroupBox.ResumeLayout(false);
			ViewGroupBox.PerformLayout();
			tableLayoutPanel2.ResumeLayout(false);
			((System.ComponentModel.ISupportInitialize)ViewDataGrid).EndInit();
			flowLayoutPanel2.ResumeLayout(false);
			CategoriesGroupBox.ResumeLayout(false);
			CategoriesGroupBox.PerformLayout();
			flowLayoutPanel1.ResumeLayout(false);
			flowLayoutPanel1.PerformLayout();
			SplitContainer.Panel1.ResumeLayout(false);
			SplitContainer.Panel1.PerformLayout();
			SplitContainer.Panel2.ResumeLayout(false);
			((System.ComponentModel.ISupportInitialize)SplitContainer).EndInit();
			SplitContainer.ResumeLayout(false);
			tableLayoutPanel1.ResumeLayout(false);
			tableLayoutPanel1.PerformLayout();
			groupBox1.ResumeLayout(false);
			groupBox1.PerformLayout();
			tableLayoutPanel3.ResumeLayout(false);
			tableLayoutPanel3.PerformLayout();
			flowLayoutPanel3.ResumeLayout(false);
			flowLayoutPanel3.PerformLayout();
			ResumeLayout(false);
		}

		#endregion

		private System.Windows.Forms.GroupBox ViewGroupBox;
		private System.Windows.Forms.GroupBox CategoriesGroupBox;
		private System.Windows.Forms.SplitContainer SplitContainer;
		private System.Windows.Forms.LinkLabel SyntaxButton;
		private System.Windows.Forms.DataGridView ViewDataGrid;
		private System.Windows.Forms.TableLayoutPanel tableLayoutPanel1;
		private System.Windows.Forms.GroupBox groupBox1;
		public System.Windows.Forms.CheckBox SyncAllProjects;
		public System.Windows.Forms.CheckBox IncludeAllProjectsInSolution;
		public System.Windows.Forms.CheckBox GenerateUprojectSpecificSolution;
		private System.Windows.Forms.TableLayoutPanel tableLayoutPanel3;
		private System.Windows.Forms.TableLayoutPanel tableLayoutPanel2;
		public CheckBox SyncLocalProjects;
		private Label PresetNameLabel;
		public ComboBox PresetComboBox;
		public CheckBox SyncBaseContentCheckBox;
		private FlowLayoutPanel flowLayoutPanel2;
		private Button CopyViewsToClipBoard;
		private ToolTip CategoriesToolTip;
		private FlowLayoutPanel flowLayoutPanel3;
		private FlowLayoutPanel flowLayoutPanel1;
		public CheckedListBox CategoriesCheckList;
		private ToolTip SyncBaseContentToolTip;
	}
}
