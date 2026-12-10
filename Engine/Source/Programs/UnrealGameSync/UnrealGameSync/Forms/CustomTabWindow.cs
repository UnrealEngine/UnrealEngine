// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Drawing;
using System.Windows.Forms;

namespace UnrealGameSync
{
	public partial class CustomTabWindow : ThemedForm
	{
		/// <summary>
		/// The name the user typed, or null to keep using the automatic label. Null rather than the automatic
		/// label itself, so that opening the dialog to change only the colour doesn't silently freeze the name.
		/// </summary>
		public string? CustomName { get; private set; }
		public Color? TabColor { get; private set; }

		/// <param name="currentName">The name already stored for this tab, or null if it has never been named.</param>
		/// <param name="automaticName">The label the tab falls back to, shown as a placeholder when the box is empty.</param>
		/// <param name="currentColor">The colour already stored for this tab, or null for the default tint.</param>
		public CustomTabWindow(string? currentName, string automaticName, Color? currentColor)
		{
			InitializeComponent();
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));

			CustomName = currentName;
			TabColor = currentColor;

			// Left empty when there's no custom name, so the box shows what the tab is called today without
			// turning it into a stored override the moment the user presses Ok.
			NameTextBox.Text = currentName ?? String.Empty;
			NameTextBox.PlaceholderText = automaticName;
		}

		protected override void OnShown(EventArgs e)
		{
			base.OnShown(e);
			// Set after theming, which gives every label the normal text colour; the hint is secondary text.
			PlaceholderHintLabel.ForeColor = Theme.DimmedText;
			UpdateColorButton();
		}

		private void ResetColorBtn_Click(object sender, EventArgs e)
		{
			TabColor = null;
			UpdateColorButton();
		}

		private void ColorButton_Click(object sender, EventArgs e)
		{
			using (ColorDialog dialog = new ColorDialog())
			{
				dialog.FullOpen = true;
				if (TabColor.HasValue)
				{
					dialog.Color = TabColor.Value;
				}
				if (dialog.ShowDialog(this) == DialogResult.OK)
				{
					TabColor = dialog.Color;
					UpdateColorButton();
				}
			}
		}

		private void UpdateColorButton()
		{
			if (TabColor.HasValue)
			{
				// Flat rendering so the swatch paints edge to edge; ApplyThemeRecursively may have set Standard.
				ColorButton.FlatStyle = FlatStyle.Flat;
				ColorButton.BackColor = TabColor.Value;
				ColorButton.FlatAppearance.BorderColor = TabColor.Value;
				ColorButton.ForeColor = ApplicationTheme.IsColorLight(TabColor.Value) ? Color.Black : Color.White;
				ColorButton.Text = UserWorkspaceSettings.FormatCustomTabColor(TabColor);
			}
			else
			{
				// Match the themed input styling used for NameTextBox, rather than the button face, so the
				// unset state doesn't read as disabled and still follows the dark theme.
				ColorButton.FlatStyle = Theme.UseFlatControls ? FlatStyle.Flat : FlatStyle.Standard;
				ColorButton.BackColor = Theme.InputBackgroundColor;
				ColorButton.FlatAppearance.BorderColor = Theme.InputBorderColor;
				ColorButton.ForeColor = Theme.TextColor;
				ColorButton.Text = "Choose Color...";
			}
			ColorButton.Invalidate();
		}

		private void OkBtn_Click(object sender, EventArgs e)
		{
			// Trimmed, so a name of nothing but spaces doesn't draw as a blank tab. Empty means "no custom name",
			// which also clears one that was set earlier.
			string name = NameTextBox.Text.Trim();
			CustomName = (name.Length > 0) ? name : null;
		}
	}
}
