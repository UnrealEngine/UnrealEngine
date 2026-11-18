namespace UnrealGameSync
{
	partial class CustomTabWindow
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
			this.NameLabel = new System.Windows.Forms.Label();
			this.NameTextBox = new System.Windows.Forms.TextBox();
			this.PlaceholderHintLabel = new System.Windows.Forms.Label();
			this.ColorLabel = new System.Windows.Forms.Label();
			this.ColorButton = new System.Windows.Forms.Button();
			this.ResetColorBtn = new System.Windows.Forms.Button();
			this.OkBtn = new System.Windows.Forms.Button();
			this.CancelBtn = new System.Windows.Forms.Button();
			this.SuspendLayout();
			//
			// NameLabel
			//
			this.NameLabel.AutoSize = true;
			this.NameLabel.Location = new System.Drawing.Point(12, 16);
			this.NameLabel.Name = "NameLabel";
			this.NameLabel.Size = new System.Drawing.Size(84, 15);
			this.NameLabel.TabIndex = 0;
			this.NameLabel.Text = "Custom Name:";
			//
			// NameTextBox
			//
			this.NameTextBox.Anchor = ((System.Windows.Forms.AnchorStyles)(((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Left)
            | System.Windows.Forms.AnchorStyles.Right)));
			this.NameTextBox.Location = new System.Drawing.Point(12, 34);
			this.NameTextBox.MaxLength = 255;
			this.NameTextBox.Name = "NameTextBox";
			this.NameTextBox.Size = new System.Drawing.Size(360, 23);
			this.NameTextBox.TabIndex = 1;
			//
			// PlaceholderHintLabel
			//
			this.PlaceholderHintLabel.Anchor = ((System.Windows.Forms.AnchorStyles)(((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Left)
            | System.Windows.Forms.AnchorStyles.Right)));
			this.PlaceholderHintLabel.Location = new System.Drawing.Point(12, 62);
			this.PlaceholderHintLabel.Name = "PlaceholderHintLabel";
			this.PlaceholderHintLabel.Size = new System.Drawing.Size(360, 46);
			this.PlaceholderHintLabel.TabIndex = 7;
			this.PlaceholderHintLabel.Text = "Placeholders: {Stream} {WorkspaceName} {WorkspaceRoot}\r\n{ProjectFile}. Add :short to keep only the last part,\r\ne.g. {WorkspaceRoot:short}: {Stream:short}";
			//
			// ColorLabel
			//
			this.ColorLabel.AutoSize = true;
			this.ColorLabel.Location = new System.Drawing.Point(12, 116);
			this.ColorLabel.Name = "ColorLabel";
			this.ColorLabel.Size = new System.Drawing.Size(72, 15);
			this.ColorLabel.TabIndex = 2;
			this.ColorLabel.Text = "Recolor:";
			//
			// ColorButton
			//
			this.ColorButton.FlatStyle = System.Windows.Forms.FlatStyle.Flat;
			this.ColorButton.Location = new System.Drawing.Point(12, 134);
			this.ColorButton.Name = "ColorButton";
			this.ColorButton.Size = new System.Drawing.Size(120, 28);
			this.ColorButton.TabIndex = 3;
			this.ColorButton.Text = "Choose Color...";
			this.ColorButton.UseVisualStyleBackColor = false;
			this.ColorButton.Click += new System.EventHandler(this.ColorButton_Click);
			//
			// ResetColorBtn
			//
			this.ResetColorBtn.Location = new System.Drawing.Point(138, 134);
			this.ResetColorBtn.Name = "ResetColorBtn";
			this.ResetColorBtn.Size = new System.Drawing.Size(60, 28);
			this.ResetColorBtn.TabIndex = 4;
			this.ResetColorBtn.Text = "Reset";
			this.ResetColorBtn.UseVisualStyleBackColor = true;
			this.ResetColorBtn.Click += new System.EventHandler(this.ResetColorBtn_Click);
			//
			// OkBtn
			//
			this.OkBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right)));
			this.OkBtn.DialogResult = System.Windows.Forms.DialogResult.OK;
			this.OkBtn.Location = new System.Drawing.Point(152, 178);
			this.OkBtn.Name = "OkBtn";
			this.OkBtn.Size = new System.Drawing.Size(108, 26);
			this.OkBtn.TabIndex = 5;
			this.OkBtn.Text = "Ok";
			this.OkBtn.UseVisualStyleBackColor = true;
			this.OkBtn.Click += new System.EventHandler(this.OkBtn_Click);
			//
			// CancelBtn
			//
			this.CancelBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right)));
			this.CancelBtn.DialogResult = System.Windows.Forms.DialogResult.Cancel;
			this.CancelBtn.Location = new System.Drawing.Point(264, 178);
			this.CancelBtn.Name = "CancelBtn";
			this.CancelBtn.Size = new System.Drawing.Size(108, 26);
			this.CancelBtn.TabIndex = 6;
			this.CancelBtn.Text = "Cancel";
			this.CancelBtn.UseVisualStyleBackColor = true;
			//
			// CustomTabWindow
			//
			this.AcceptButton = this.OkBtn;
			this.AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
			this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Dpi;
			this.CancelButton = this.CancelBtn;
			this.ClientSize = new System.Drawing.Size(384, 217);
			this.Controls.Add(this.CancelBtn);
			this.Controls.Add(this.OkBtn);
			this.Controls.Add(this.ResetColorBtn);
			this.Controls.Add(this.ColorButton);
			this.Controls.Add(this.ColorLabel);
			this.Controls.Add(this.PlaceholderHintLabel);
			this.Controls.Add(this.NameTextBox);
			this.Controls.Add(this.NameLabel);
			this.FormBorderStyle = System.Windows.Forms.FormBorderStyle.FixedDialog;
			this.MaximizeBox = false;
			this.MinimizeBox = false;
			this.Name = "CustomTabWindow";
			this.ShowInTaskbar = false;
			this.StartPosition = System.Windows.Forms.FormStartPosition.CenterParent;
			this.Text = "Customize Tab";
			this.ResumeLayout(false);
			this.PerformLayout();
		}

		#endregion

		private System.Windows.Forms.Label NameLabel;
		private System.Windows.Forms.TextBox NameTextBox;
		private System.Windows.Forms.Label PlaceholderHintLabel;
		private System.Windows.Forms.Label ColorLabel;
		private System.Windows.Forms.Button ColorButton;
		private System.Windows.Forms.Button ResetColorBtn;
		private System.Windows.Forms.Button OkBtn;
		private System.Windows.Forms.Button CancelBtn;
	}
}
