// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Windows.Forms;

namespace UnrealGameSync
{
	/// <summary>
	/// Prompts for the two changelists that bound a bisection. The changes between them are seeded as
	/// candidates, and the build list is filtered down to just that range while the bisect is running.
	/// </summary>
	public partial class BisectWindow : ThemedForm
	{
		/// <summary>
		/// The older of the two changelists; assumed to be good.
		/// </summary>
		public int StartChangeNumber { get; private set; }

		/// <summary>
		/// The newer of the two changelists; assumed to be bad.
		/// </summary>
		public int EndChangeNumber { get; private set; }

		// Set while rewriting a text box from its own TextChanged handler, to stop it recursing
		private bool _sanitizing;

		public BisectWindow()
		{
			InitializeComponent();
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));
		}

		/// <summary>
		/// Rejects anything that isn't a digit as it's typed, so letters and punctuation never reach the field.
		/// </summary>
		private void ChangeTextBox_KeyPress(object sender, KeyPressEventArgs e)
		{
			if (!Char.IsControl(e.KeyChar) && !Char.IsAsciiDigit(e.KeyChar))
			{
				e.Handled = true;
			}
		}

		/// <summary>
		/// Cleans up text that arrived by paste or drag-and-drop, which KeyPress never sees, by keeping only the first
		/// run of digits. Joining every digit instead would turn "CL 41234567 (rev 2)" into 412345672, a different
		/// changelist that still looks valid.
		///
		/// The fields deliberately have no MaxLength. It is applied by the edit control before this runs, so
		/// pasting "Change 41234567" would be cut to "Change 412" and then sanitised to 412 - a different
		/// changelist, accepted without complaint. Length is checked instead by <see cref="TryParseChangeNumber"/>,
		/// which reports anything too large for a changelist number rather than silently trimming it.
		/// </summary>
		private void ChangeTextBox_TextChanged(object sender, EventArgs e)
		{
			if (_sanitizing || sender is not TextBox textBox)
			{
				return;
			}

			string digitsOnly = new string(textBox.Text.SkipWhile(c => !Char.IsAsciiDigit(c)).TakeWhile(Char.IsAsciiDigit).ToArray());
			if (!String.Equals(digitsOnly, textBox.Text, StringComparison.Ordinal))
			{
				// Keep the caret where the user expects it, accounting for the characters just removed
				int caretPos = textBox.SelectionStart - (textBox.Text.Length - digitsOnly.Length);

				_sanitizing = true;
				textBox.Text = digitsOnly;
				_sanitizing = false;

				textBox.SelectionStart = Math.Clamp(caretPos, 0, digitsOnly.Length);
			}
		}

		private void OkBtn_Click(object sender, EventArgs e)
		{
			int startChangeNumber;
			if (!TryParseChangeNumber(StartTextBox, out startChangeNumber))
			{
				return;
			}

			int endChangeNumber;
			if (!TryParseChangeNumber(EndTextBox, out endChangeNumber))
			{
				return;
			}

			if (startChangeNumber == endChangeNumber)
			{
				ShowInvalidChangeNumber(EndTextBox, "The start and end changelists must be different.");
				return;
			}

			// Be forgiving about which way round they were entered
			int minChangeNumber = Math.Min(startChangeNumber, endChangeNumber);
			int maxChangeNumber = Math.Max(startChangeNumber, endChangeNumber);

			// A genuine bisect range is never orders of magnitude wide, so this almost always means a digit was
			// dropped or an extra one typed. Warn rather than block, since it's a heuristic.
			if (minChangeNumber < maxChangeNumber / 10)
			{
				string message = String.Format("{0} and {1} are very different lengths, so one of them may be a typo.\n\nBisect between them anyway?", minChangeNumber, maxChangeNumber);
				if (MessageBox.Show(message, "Check Changelist Numbers", MessageBoxButtons.YesNo, MessageBoxIcon.Warning) != DialogResult.Yes)
				{
					return;
				}
			}

			StartChangeNumber = minChangeNumber;
			EndChangeNumber = maxChangeNumber;

			DialogResult = DialogResult.OK;
			Close();
		}

		private static bool TryParseChangeNumber(TextBox textBox, out int changeNumber)
		{
			changeNumber = 0;

			string text = textBox.Text.Trim();
			if (text.Length == 0)
			{
				ShowInvalidChangeNumber(textBox, "Enter a changelist number in both fields.");
				return false;
			}

			// Input is already restricted to digits, so a parse failure here means the value is too large for an int.
			// TryParse zeroes the result on failure, so the caller never sees a partial value.
			if (!Int32.TryParse(text, out changeNumber) || changeNumber <= 0)
			{
				ShowInvalidChangeNumber(textBox, String.Format("'{0}' is not a valid changelist number.", text));
				return false;
			}

			return true;
		}

		private static void ShowInvalidChangeNumber(TextBox textBox, string message)
		{
			MessageBox.Show(message, "Bisect Changes", MessageBoxButtons.OK, MessageBoxIcon.Warning);
			textBox.Focus();
			textBox.SelectAll();
		}
	}
}
