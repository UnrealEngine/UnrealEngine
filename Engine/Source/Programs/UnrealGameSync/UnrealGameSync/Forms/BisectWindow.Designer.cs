// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealGameSync
{
	partial class BisectWindow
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
			this.components = new System.ComponentModel.Container();
			this.StartLabel = new System.Windows.Forms.Label();
			this.StartTextBox = new System.Windows.Forms.TextBox();
			this.EndLabel = new System.Windows.Forms.Label();
			this.EndTextBox = new System.Windows.Forms.TextBox();
			this.OkBtn = new System.Windows.Forms.Button();
			this.CancelBtn = new System.Windows.Forms.Button();
			this.FieldToolTip = new System.Windows.Forms.ToolTip(this.components);
			this.SuspendLayout();
			//
			// StartLabel
			//
			this.StartLabel.AutoSize = true;
			this.StartLabel.Location = new System.Drawing.Point(12, 15);
			this.StartLabel.Name = "StartLabel";
			this.StartLabel.Size = new System.Drawing.Size(105, 15);
			this.StartLabel.TabIndex = 0;
			this.StartLabel.Text = "Start Changelist:";
			this.FieldToolTip.SetToolTip(this.StartLabel, "The changelist in which the build or test was passing (green)");
			//
			// StartTextBox
			//
			this.StartTextBox.Anchor = ((System.Windows.Forms.AnchorStyles)(((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Left)
            | System.Windows.Forms.AnchorStyles.Right)));
			this.StartTextBox.Location = new System.Drawing.Point(132, 12);
			this.StartTextBox.Name = "StartTextBox";
			this.StartTextBox.Size = new System.Drawing.Size(220, 23);
			this.StartTextBox.TabIndex = 1;
			this.FieldToolTip.SetToolTip(this.StartTextBox, "The changelist in which the build or test was passing (green)");
			this.StartTextBox.KeyPress += new System.Windows.Forms.KeyPressEventHandler(this.ChangeTextBox_KeyPress);
			this.StartTextBox.TextChanged += new System.EventHandler(this.ChangeTextBox_TextChanged);
			//
			// EndLabel
			//
			this.EndLabel.AutoSize = true;
			this.EndLabel.Location = new System.Drawing.Point(12, 47);
			this.EndLabel.Name = "EndLabel";
			this.EndLabel.Size = new System.Drawing.Size(96, 15);
			this.EndLabel.TabIndex = 2;
			this.EndLabel.Text = "End Changelist:";
			this.FieldToolTip.SetToolTip(this.EndLabel, "The earliest known changelist in which the build or test was failing (red)");
			//
			// EndTextBox
			//
			this.EndTextBox.Anchor = ((System.Windows.Forms.AnchorStyles)(((System.Windows.Forms.AnchorStyles.Top | System.Windows.Forms.AnchorStyles.Left)
            | System.Windows.Forms.AnchorStyles.Right)));
			this.EndTextBox.Location = new System.Drawing.Point(132, 44);
			this.EndTextBox.Name = "EndTextBox";
			this.EndTextBox.Size = new System.Drawing.Size(220, 23);
			this.EndTextBox.TabIndex = 3;
			this.FieldToolTip.SetToolTip(this.EndTextBox, "The earliest known changelist in which the build or test was failing (red)");
			this.EndTextBox.KeyPress += new System.Windows.Forms.KeyPressEventHandler(this.ChangeTextBox_KeyPress);
			this.EndTextBox.TextChanged += new System.EventHandler(this.ChangeTextBox_TextChanged);
			//
			// OkBtn
			//
			this.OkBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right)));
			this.OkBtn.Location = new System.Drawing.Point(172, 83);
			this.OkBtn.Name = "OkBtn";
			this.OkBtn.Size = new System.Drawing.Size(87, 27);
			this.OkBtn.TabIndex = 4;
			this.OkBtn.Text = "Ok";
			this.OkBtn.UseVisualStyleBackColor = true;
			this.OkBtn.Click += new System.EventHandler(this.OkBtn_Click);
			//
			// CancelBtn
			//
			this.CancelBtn.Anchor = ((System.Windows.Forms.AnchorStyles)((System.Windows.Forms.AnchorStyles.Bottom | System.Windows.Forms.AnchorStyles.Right)));
			this.CancelBtn.DialogResult = System.Windows.Forms.DialogResult.Cancel;
			this.CancelBtn.Location = new System.Drawing.Point(265, 83);
			this.CancelBtn.Name = "CancelBtn";
			this.CancelBtn.Size = new System.Drawing.Size(87, 27);
			this.CancelBtn.TabIndex = 5;
			this.CancelBtn.Text = "Cancel";
			this.CancelBtn.UseVisualStyleBackColor = true;
			//
			// BisectWindow
			//
			this.AcceptButton = this.OkBtn;
			this.AutoScaleDimensions = new System.Drawing.SizeF(96F, 96F);
			this.AutoScaleMode = System.Windows.Forms.AutoScaleMode.Dpi;
			this.CancelButton = this.CancelBtn;
			this.ClientSize = new System.Drawing.Size(364, 122);
			this.Controls.Add(this.CancelBtn);
			this.Controls.Add(this.OkBtn);
			this.Controls.Add(this.EndTextBox);
			this.Controls.Add(this.EndLabel);
			this.Controls.Add(this.StartTextBox);
			this.Controls.Add(this.StartLabel);
			this.FormBorderStyle = System.Windows.Forms.FormBorderStyle.FixedDialog;
			this.MaximizeBox = false;
			this.MinimizeBox = false;
			this.Name = "BisectWindow";
			this.ShowIcon = false;
			this.ShowInTaskbar = false;
			this.SizeGripStyle = System.Windows.Forms.SizeGripStyle.Hide;
			this.StartPosition = System.Windows.Forms.FormStartPosition.CenterParent;
			this.Text = "Bisect Changes";
			this.ResumeLayout(false);
			this.PerformLayout();
		}

		#endregion

		private System.Windows.Forms.Label StartLabel;
		private System.Windows.Forms.TextBox StartTextBox;
		private System.Windows.Forms.Label EndLabel;
		private System.Windows.Forms.TextBox EndTextBox;
		private System.Windows.Forms.Button OkBtn;
		private System.Windows.Forms.Button CancelBtn;
		private System.Windows.Forms.ToolTip FieldToolTip;
	}
}
