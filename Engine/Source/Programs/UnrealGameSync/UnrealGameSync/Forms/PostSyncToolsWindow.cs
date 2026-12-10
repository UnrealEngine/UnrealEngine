// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Windows.Forms;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Forms
{
	partial class PostSyncToolsWindow : ThemedForm
	{
		readonly UserSettings _settings;
		readonly ILogger _logger;

		public PostSyncToolsWindow(UserSettings settings, ILogger logger)
		{
			_settings = settings;
			_logger = logger;

			InitializeComponent();

			// Suppress the default DataGridView error modal. Both flags are required:
			// ThrowException=false stops WinForms re-raising after the handler; Cancel=true
			// makes EndEdit() return false so OkButton_Click can detect the failed commit.
			PostSyncStepsGrid.DataError += (s, e) =>
			{
				_logger.LogWarning(e.Exception, "PostSyncStepsGrid data error (context={Context})", e.Context);
				e.ThrowException = false;
				e.Cancel = true;
			};

			foreach (UserPostSyncStep step in _settings.Global.PostSyncSteps)
			{
				PostSyncStepsGrid.Rows.Add(step.FileName, step.Arguments);
			}
		}

		private void OkButton_Click(object sender, EventArgs e)
		{
			if (!PostSyncStepsGrid.EndEdit())
			{
				MessageBox.Show("A Post-Sync Tools cell could not be committed. Please correct or cancel the edit before saving.", "Post-Sync Tools", MessageBoxButtons.OK, MessageBoxIcon.Warning);
				return;
			}

			// Persist rows with a missing FileName intentionally; WorkspaceUpdate reports
			// that as a hard FailedToSync so the misconfiguration surfaces instead of
			// silently disappearing. Only fully-empty rows are dropped.
			List<UserPostSyncStep> newPostSyncSteps = new List<UserPostSyncStep>();
			foreach (DataGridViewRow row in PostSyncStepsGrid.Rows)
			{
				string fileName = (row.Cells[0].Value as string ?? "").Trim();
				string arguments = (row.Cells[1].Value as string ?? "").Trim();
				if (fileName.Length == 0 && arguments.Length == 0)
				{
					continue;
				}
				newPostSyncSteps.Add(new UserPostSyncStep { FileName = fileName, Arguments = arguments });
			}
			if (!PostSyncStepsEqual(newPostSyncSteps, _settings.Global.PostSyncSteps))
			{
				// PostSyncSteps is init-only (CA2227); mutate in place.
				_settings.Global.PostSyncSteps.Clear();
				_settings.Global.PostSyncSteps.AddRange(newPostSyncSteps);
				_settings.Save(_logger);
			}

			DialogResult = DialogResult.OK;
			Close();
		}

		private void CancButton_Click(object sender, EventArgs e)
		{
			// Discard any in-progress cell edit; the button's DialogResult (set in the
			// designer) closes the dialog without saving.
			PostSyncStepsGrid.CancelEdit();
		}

		private void AddPostSyncBtn_Click(object sender, EventArgs e)
		{
			int newIndex = PostSyncStepsGrid.Rows.Add("", "");
			PostSyncStepsGrid.ClearSelection();
			PostSyncStepsGrid.Rows[newIndex].Selected = true;
			PostSyncStepsGrid.CurrentCell = PostSyncStepsGrid.Rows[newIndex].Cells[0];
			PostSyncStepsGrid.BeginEdit(true);
		}

		private void RemovePostSyncBtn_Click(object sender, EventArgs e)
		{
			// Rows.Remove on a row mid-edit throws InvalidOperationException. Cancel,
			// don't commit — the row is about to be removed.
			PostSyncStepsGrid.CancelEdit();
			PostSyncStepsGrid.EndEdit();

			// Gather the rows to remove from whole-row selections AND from any selected
			// cells, so Remove works even when only a File Name / Arguments cell is
			// selected (not the row header). HashSet dedupes rows hit by both.
			HashSet<DataGridViewRow> rowsToRemove = new HashSet<DataGridViewRow>();
			foreach (DataGridViewRow row in PostSyncStepsGrid.SelectedRows)
			{
				rowsToRemove.Add(row);
			}
			foreach (DataGridViewCell cell in PostSyncStepsGrid.SelectedCells)
			{
				if (cell.OwningRow != null)
				{
					rowsToRemove.Add(cell.OwningRow);
				}
			}

			// SelectedRows/SelectedCells mutate during Remove; iterate the snapshot.
			foreach (DataGridViewRow row in rowsToRemove)
			{
				PostSyncStepsGrid.Rows.Remove(row);
			}
		}

		private static bool PostSyncStepsEqual(List<UserPostSyncStep> a, List<UserPostSyncStep> b)
		{
			if (a.Count != b.Count)
			{
				return false;
			}
			for (int i = 0; i < a.Count; i++)
			{
				if (a[i].FileName != b[i].FileName || a[i].Arguments != b[i].Arguments)
				{
					return false;
				}
			}
			return true;
		}

		/// <summary>
		/// A read-only text box that renders like a faint, borderless help label but still
		/// lets its text be selected and copied. It implements <see cref="ICustomThemeHandler"/>
		/// so the theme manager routes styling here instead of <c>DefaultApplyThemeToControl</c>
		/// </summary>
		private sealed class HelpTextBox : TextBox, ICustomThemeHandler
		{
			public HelpTextBox()
			{
				ReadOnly = true;
				TabStop = false;
				BorderStyle = BorderStyle.None;
			}

			public void ApplyTheme(ApplicationThemeManager themeManager)
			{
				ApplicationTheme theme = themeManager.Theme;
				BackColor = theme.BackgroundColor;
				ForeColor = theme.DimmedText;
			}
		}
	}
}
