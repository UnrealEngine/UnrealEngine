// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows.Forms;
using System.Windows.Forms.VisualStyles;

namespace UnrealGameSync
{
	public partial class ArgumentsWindow : ThemedForm
	{
		const int LvmFirst = 0x1000;
		const int LvmEditlabelw = (LvmFirst + 118);

		const int EmSetsel = 0xb1;

		[DllImport("user32.dll", CharSet = CharSet.Auto)]
		static extern IntPtr SendMessage(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);

		[DllImport("user32.dll")]
		static extern bool SetWindowText(IntPtr hWnd, string text);

		private readonly List<LockableEditorArgument> _defaultEditorArguments = new List<LockableEditorArgument>();

		public ArgumentsWindow(List<LockableEditorArgument> arguments, List<LockableEditorArgument> defaultArguments, bool promptBeforeLaunch, int argumentColumnWidth)
		{
			InitializeComponent();
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));

			// Zero means the divider has never been dragged, so the default split stands.
			_argumentColumnWidth = argumentColumnWidth;
			// ClientSizeChanged rather than SizeChanged: the dialog is fixed-size, so the list's outer size never
			// changes, but its client width shrinks when a vertical scrollbar appears. Missing that leaves the columns
			// wider than the list, and a horizontal scrollbar would then offset every column-position calculation.
			ArgumentsList.ClientSizeChanged += (_, _) => UpdateColumnWidths();

			_cellToolTip = new ToolTip();
			ArgumentsList.MouseMove += ArgumentsList_MouseMove;
			ArgumentsList.MouseLeave += (_, _) => ClearCellToolTip();

			// A child control doesn't move with the list's items, so scrolling mid-edit would leave the overlay
			// stranded over an unrelated row. Commit and close instead, the way Explorer and most grids behave.
			// This covers the scrollbar as well as the wheel: dragging or clicking it never moves focus off the
			// editor, since the scrollbar is the list's non-client area, so LostFocus alone misses it.
			ArgumentsList.OnScroll += () => EndEditDescription(/* commit = */ true);

			ActiveControl = ArgumentsList;

			ArgumentsList.Font = SystemFonts.IconTitleFont;

			ArgumentsList.Items.Clear();

			// Keep a local copy of the default arguments
			foreach (LockableEditorArgument defaultArgument in defaultArguments)
			{
				_defaultEditorArguments.Add(defaultArgument);
			}

			// Add any arguments that are in the default list first
			foreach (LockableEditorArgument defaultArgument in _defaultEditorArguments)
			{
				int index = arguments.FindIndex(x => x.Name == defaultArgument.Name);

				if (index != -1)
				{
					ArgumentsList.Items.Add(CreateArgumentItem(arguments[index].Name, arguments[index].Enabled, arguments[index].Description));
				}
			}

			// Add any user arguments that are not defaults second
			foreach (LockableEditorArgument argument in arguments)
			{
				int index = _defaultEditorArguments.FindIndex(x => x.Name == argument.Name);

				if (index == -1)
				{
					ArgumentsList.Items.Add(CreateArgumentItem(argument.Name, argument.Enabled, argument.Description));
				}
			}

			ListViewItem addAnotherItem = new ListViewItem("Click to add an item...", 0);
			addAnotherItem.SubItems.Add(String.Empty);
			ArgumentsList.Items.Add(addAnotherItem);

			PromptBeforeLaunchCheckBox.Checked = promptBeforeLaunch;
		}

		public bool PromptBeforeLaunch => PromptBeforeLaunchCheckBox.Checked;

		/// <summary>
		/// Where the user left the divider between Argument and Functionality, so it can be restored next time, or
		/// zero if it has never been dragged. Deliberately not the live column width: that is always non-zero, so
		/// returning it would make every Ok save a width and the "never dragged, use the default split" sentinel
		/// could never be reported.
		/// </summary>
		public int ArgumentColumnWidth => _argumentColumnWidth;

		const int MinColumnWidth = 80;
		const double DefaultArgumentColumnFraction = 0.6;

		// The width the user dragged the divider to, or zero to fall back to the default split. Kept separately from
		// the live column width so that resizing the dialog doesn't get mistaken for a deliberate drag.
		private int _argumentColumnWidth;

		// Set while this code is assigning column widths, so ColumnWidthChanged can tell its own writes from a drag.
		private bool _updatingColumnWidths;

		/// <summary>
		/// Sizes the two columns to exactly fill the list, so no dead space is left to the right of Functionality.
		/// Uses the client width rather than fixed designer values, which also keeps it correct once a vertical
		/// scrollbar appears or the dialog is resized.
		/// </summary>
		private void UpdateColumnWidths()
		{
			int total = ArgumentsList.ClientSize.Width;
			if (total <= MinColumnWidth * 2)
			{
				return;
			}

			int argumentWidth = (_argumentColumnWidth > 0)
				? _argumentColumnWidth
				: (int)Math.Round(total * DefaultArgumentColumnFraction);
			argumentWidth = Math.Clamp(argumentWidth, MinColumnWidth, total - MinColumnWidth);

			_updatingColumnWidths = true;
			ArgumentsList.Columns[0].Width = argumentWidth;
			ArgumentsList.Columns[DescriptionColumnIndex].Width = total - argumentWidth;
			_updatingColumnWidths = false;
		}

		public List<LockableEditorArgument> GetItems()
		{
			List<LockableEditorArgument> items = new List<LockableEditorArgument>();
			for (int idx = 0; idx < ArgumentsList.Items.Count - 1; idx++)
			{
				ListViewItem item = ArgumentsList.Items[idx];
				items.Add(new LockableEditorArgument(item.Text, item.Checked, /* Locked = */ false, GetItemDescription(item)));
			}
			return items;
		}

		/// <summary>
		/// Creates a row for the list. Every row carries a description sub-item, even an empty one, so the
		/// Functionality column can be drawn and edited without having to special-case missing sub-items.
		/// </summary>
		private static ListViewItem CreateArgumentItem(string name, bool enabled, string description)
		{
			ListViewItem item = new ListViewItem(name);
			item.Checked = enabled;
			item.SubItems.Add(description ?? String.Empty);
			return item;
		}

		/// <summary>
		/// Sentence-cases a description for display, so the column reads consistently no matter how the text was
		/// written in a file or typed in. Presentation only - the stored text, and anything exported, is left exactly
		/// as authored. Anything not starting with a lower-case letter is untouched, so "-nosound disables audio" and
		/// "3D settings" aren't mangled.
		/// </summary>
		private static string ToDisplayDescription(string description)
		{
			if (description.Length == 0 || !Char.IsLower(description[0]))
			{
				return description;
			}
			return Char.ToUpperInvariant(description[0]) + description.Substring(1);
		}

		private static string GetItemDescription(ListViewItem item)
		{
			return (item.SubItems.Count > DescriptionColumnIndex) ? item.SubItems[DescriptionColumnIndex].Text : String.Empty;
		}

		private static void SetItemDescription(ListViewItem item, string description)
		{
			while (item.SubItems.Count <= DescriptionColumnIndex)
			{
				item.SubItems.Add(String.Empty);
			}
			item.SubItems[DescriptionColumnIndex].Text = description;
		}

		const int DescriptionColumnIndex = 1;

		private void ClearButton_Click(object sender, EventArgs e)
		{
			//			ArgumentsTextBox.Text = "";
			DialogResult = System.Windows.Forms.DialogResult.OK;
			Close();
		}

		private void ArgumentsList_AfterLabelEdit(object sender, LabelEditEventArgs e)
		{
			// don't allow default editor arguments to have their text modified
			bool isItemDefaultArgument = (GetDefaultArgumentForItem(e.Item) != null);
			if (isItemDefaultArgument)
			{
				e.CancelEdit = true;
				return;
			}

			if ((e.Label == null && ArgumentsList.Items[e.Item].Text.Length == 0) || (e.Label != null && e.Label.Trim().Length == 0))
			{
				e.CancelEdit = true;
				ArgumentsList.Items.RemoveAt(e.Item);
			}
		}

		private void ArgumentsList_BeforeLabelEdit(object sender, LabelEditEventArgs e)
		{
			// don't allow default editor arguments to have their text modified
			bool isItemDefaultArgument = (GetDefaultArgumentForItem(e.Item) != null);
			if (isItemDefaultArgument)
			{
				e.CancelEdit = true;
				return;
			}

			if (e.Item == ArgumentsList.Items.Count - 1)
			{
				e.CancelEdit = true;
			}
		}

		private void ArgumentsList_MouseClick(object sender, MouseEventArgs e)
		{
			ListViewHitTestInfo info = ArgumentsList.HitTest(e.Location);
			if (info.Item == null)
			{
				return;
			}
			else if (info.Item.Index == ArgumentsList.Items.Count - 1)
			{
				ListViewItem newItem = CreateArgumentItem(String.Empty, true, String.Empty);
				newItem = ArgumentsList.Items.Insert(ArgumentsList.Items.Count - 1, newItem);
				newItem.BeginEdit();
			}
			else if (e.X >= ArgumentsList.Columns[0].Width)
			{
				// Descriptions are the user's own annotations, so they're editable even on locked default arguments.
				BeginEditDescription(info.Item);
			}
			else
			{
				// don't allow default editor arguments to have their text modified
				bool isItemDefaultArgument = (GetDefaultArgumentForItem(info.Item) != null);
				if (isItemDefaultArgument)
				{
					return;
				}

				using (Graphics graphics = ArgumentsList.CreateGraphics())
				{
					// Hit-test against the same rectangle the label is painted into, so the clickable area can't
					// drift from what's drawn.
					if (GetLabelRectangle(graphics, info.Item).Contains(e.Location))
					{
						info.Item.BeginEdit();
					}
				}
			}
		}

		const int CheckBoxPadding = 5;

		// Owner-draw in Details view paints per column: DrawItem covers the row, then DrawSubItem runs once per
		// column. Nothing is drawn here beyond the background, or the two columns would paint over each other.
		private void ArgumentsList_DrawItem(object sender, DrawListViewItemEventArgs e)
		{
			// Deliberately empty. Every cell clears and paints itself in DrawSubItem, so there is nothing left for
			// the row to do - and erasing here would be actively harmful. On a partial repaint, such as a tooltip
			// being dismissed, the list raises DrawItem for the row but only raises DrawSubItem for the cells that
			// intersect the invalidated rectangle. A row-wide erase here would blank the cells that are not about
			// to be redrawn, and they would stay blank until something forced a full repaint.
		}

		private void ArgumentsList_DrawColumnHeader(object sender, DrawListViewColumnHeaderEventArgs e)
		{
			using (SolidBrush backBrush = new SolidBrush(Theme.BackgroundColor))
			{
				e.Graphics.FillRectangle(backBrush, e.Bounds);
			}

			TextRenderer.DrawText(e.Graphics, e.Header!.Text, ArgumentsList.Font, Rectangle.Inflate(e.Bounds, -CheckBoxPadding, 0),
				Theme.TextColor, TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis);

			// The light theme leaves InputBorderColor unset, so fall back to something visible against the header.
			Color borderColor = (Theme.InputBorderColor.A == 0) ? SystemColors.ControlDark : Theme.InputBorderColor;
			using (Pen borderPen = new Pen(borderColor))
			{
				e.Graphics.DrawLine(borderPen, e.Bounds.Right - 1, e.Bounds.Top + 2, e.Bounds.Right - 1, e.Bounds.Bottom - 3);
				e.Graphics.DrawLine(borderPen, e.Bounds.Left, e.Bounds.Bottom - 1, e.Bounds.Right, e.Bounds.Bottom - 1);
			}
		}

		private void ArgumentsList_DrawSubItem(object sender, DrawListViewSubItemEventArgs e)
		{
			ListViewItem item = e.Item!;
			bool isAddRow = (e.ItemIndex == ArgumentsList.Items.Count - 1);

			// Each cell must clear itself. Windows often invalidates a single sub-item rectangle - on scroll, hover
			// or focus change - and raises only DrawSubItem for it, without DrawItem for the row, so relying on the
			// row to have cleared the background leaves stale pixels until something forces a full repaint.
			e.DrawBackground();

			if (item.Selected)
			{
				e.Graphics.FillRectangle(SystemBrushes.Highlight, e.Bounds);
			}

			Color textColor = item.Selected ? SystemColors.HighlightText : (isAddRow ? Theme.DimmedText : Theme.TextColor);

			if (e.ColumnIndex == DescriptionColumnIndex)
			{
				if (!isAddRow)
				{
					// Dimmed relative to the argument itself - it's documentation, not the thing being configured.
					Color descriptionColor = item.Selected ? SystemColors.HighlightText : Theme.DimmedText;
					TextRenderer.DrawText(e.Graphics, ToDisplayDescription(GetItemDescription(item)), ArgumentsList.Font,
						Rectangle.Inflate(e.Bounds, -CheckBoxPadding, 0), descriptionColor,
						TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis);
				}
				return;
			}

			if (!isAddRow)
			{
				CheckBoxState state = item.Checked ? CheckBoxState.CheckedNormal : CheckBoxState.UncheckedNormal;
				Size checkSize = CheckBoxRenderer.GetGlyphSize(e.Graphics, state);
				CheckBoxRenderer.DrawCheckBox(e.Graphics, new Point(e.Bounds.Left + 4, e.Bounds.Top + (e.Bounds.Height - checkSize.Height) / 2), state);
			}

			Rectangle labelRect = GetLabelRectangle(e.Graphics, item);
			TextRenderer.DrawText(e.Graphics, item.Text + GetDefaultArgumentDebugText(item), ArgumentsList.Font, labelRect,
				textColor, TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis);
		}

		/// <summary>
		/// The area of the first column holding the argument text, to the right of the checkbox. Clipped to the
		/// column so a long argument can't spill into the Functionality column.
		/// </summary>
		private Rectangle GetLabelRectangle(Graphics graphics, ListViewItem item)
		{
			CheckBoxState state = item.Checked ? CheckBoxState.CheckedNormal : CheckBoxState.UncheckedNormal;
			Size checkSize = CheckBoxRenderer.GetGlyphSize(graphics, state);

			int labelIndent = CheckBoxPadding + checkSize.Width + CheckBoxPadding;
			int available = Math.Max(ArgumentsList.Columns[0].Width - labelIndent, 0);
			int labelWidth = Math.Min(TextRenderer.MeasureText(item.Text + GetDefaultArgumentDebugText(item), ArgumentsList.Font).Width, available);

			return new Rectangle(item.Bounds.Left + labelIndent, item.Bounds.Top, labelWidth, item.Bounds.Height);
		}

		// Column widths feed the label rectangle and the in-place editor, so a resize has to repaint the rows too.
		private void ArgumentsList_ColumnWidthChanged(object sender, ColumnWidthChangedEventArgs e)
		{
			if (_updatingColumnWidths)
			{
				return;
			}

			// The overlay would be left behind at the old column position.
			EndEditDescription(/* commit = */ true);

			// A drag only moves the divider, leaving dead space on the right, so take the new Argument width as the
			// user's choice and hand the remainder back to Functionality. Dragging Functionality's own right edge also
			// lands here, but that only snaps back to fill the list - it isn't a choice of split, so nothing is recorded.
			if (e.ColumnIndex == 0)
			{
				_argumentColumnWidth = ArgumentsList.Columns[0].Width;
			}
			UpdateColumnWidths();

			ArgumentsList.Invalidate();
		}

		#region Cell tooltips

		// Both columns render with EndEllipsis, and the columns are sized to fill the list exactly so there is no
		// horizontal scrollbar to reveal the rest. A tooltip is how the full text is reachable - and it beats
		// restoring the scrollbar, which would mean scrolling the argument name out of view to read its description.
		private readonly ToolTip _cellToolTip;
		private ListViewItem? _toolTipItem;
		private int _toolTipColumn = -1;

		private void ArgumentsList_MouseMove(object? sender, MouseEventArgs e)
		{
			// Nothing should float over an open editor.
			if (_descriptionEditor != null)
			{
				ClearCellToolTip();
				return;
			}

			ListViewItem? item = ArgumentsList.HitTest(e.Location).Item;
			bool isAddRow = (item != null) && (item.Index == ArgumentsList.Items.Count - 1);
			if (item == null || isAddRow)
			{
				ClearCellToolTip();
				return;
			}

			int column = (e.X >= ArgumentsList.Columns[0].Width) ? DescriptionColumnIndex : 0;
			string text = (column == DescriptionColumnIndex)
				? ToDisplayDescription(GetItemDescription(item))
				: item.Text + GetDefaultArgumentDebugText(item);

			// Only worth a tooltip when the text is actually cut off.
			int available = ArgumentsList.Columns[column].Width - (CheckBoxPadding * 2);
			if (column == 0)
			{
				available -= GetCheckBoxIndent();
			}

			if (text.Length == 0 || TextRenderer.MeasureText(text, ArgumentsList.Font).Width <= available)
			{
				ClearCellToolTip();
				return;
			}

			// Re-setting the same tooltip on every mouse move makes it flicker, so only change it when the cell does.
			if (_toolTipItem != item || _toolTipColumn != column)
			{
				_toolTipItem = item;
				_toolTipColumn = column;
				_cellToolTip.SetToolTip(ArgumentsList, text);
			}
		}

		private void ClearCellToolTip()
		{
			if (_toolTipItem != null || _toolTipColumn != -1)
			{
				_toolTipItem = null;
				_toolTipColumn = -1;
				_cellToolTip.SetToolTip(ArgumentsList, null);
			}
		}

		private int _checkBoxIndent = -1;

		/// <summary>
		/// Width taken by the checkbox before the argument text starts. Cached because this is reached from
		/// MouseMove, and creating a Graphics for every mouse movement is both wasteful and a poor thing to be
		/// doing against a control that is busy painting.
		/// </summary>
		private int GetCheckBoxIndent()
		{
			if (_checkBoxIndent < 0)
			{
				using Graphics graphics = ArgumentsList.CreateGraphics();
				_checkBoxIndent = CheckBoxPadding + CheckBoxRenderer.GetGlyphSize(graphics, CheckBoxState.UncheckedNormal).Width;
			}
			return _checkBoxIndent;
		}

		#endregion

		#region Functionality column editing

		// ListView.LabelEdit only ever edits the first column, so editing a description means floating a TextBox
		// over the sub-item and reading it back when focus leaves.
		private TextBox? _descriptionEditor;
		private ListViewItem? _descriptionEditorItem;

		private Rectangle GetDescriptionRectangle(ListViewItem item)
		{
			int left = ArgumentsList.Columns[0].Width;
			int width = ArgumentsList.Columns[DescriptionColumnIndex].Width;
			return new Rectangle(left, item.Bounds.Top, width, item.Bounds.Height);
		}

		private void BeginEditDescription(ListViewItem item)
		{
			EndEditDescription(/* commit = */ true);

			Rectangle bounds = GetDescriptionRectangle(item);
			if (bounds.Width <= 0 || bounds.Height <= 0)
			{
				return;
			}

			_descriptionEditorItem = item;
			_descriptionEditor = new TextBox();
			_descriptionEditor.BorderStyle = BorderStyle.FixedSingle;
			_descriptionEditor.Font = ArgumentsList.Font;
			_descriptionEditor.Text = GetItemDescription(item);
			_descriptionEditor.Bounds = bounds;
			_descriptionEditor.LostFocus += DescriptionEditor_LostFocus;

			ArgumentsList.Controls.Add(_descriptionEditor);
			_descriptionEditor.Focus();
			_descriptionEditor.SelectAll();
		}

		private void EndEditDescription(bool commit)
		{
			if (_descriptionEditor == null)
			{
				return;
			}

			// Cleared up front: removing the control raises LostFocus, which would otherwise re-enter here.
			TextBox editor = _descriptionEditor;
			ListViewItem? item = _descriptionEditorItem;
			_descriptionEditor = null;
			_descriptionEditorItem = null;

			editor.LostFocus -= DescriptionEditor_LostFocus;

			if (commit && item != null && ArgumentsList.Items.Contains(item))
			{
				SetItemDescription(item, editor.Text.Trim());
			}

			ArgumentsList.Controls.Remove(editor);
			editor.Dispose();
			ArgumentsList.Invalidate();
		}

		/// <summary>
		/// Enter and Escape have to be caught here rather than in a KeyDown handler on the editor. The overlay is a
		/// single-line TextBox, so it doesn't claim either key as input, and the form routes them to AcceptButton and
		/// CancelButton before KeyDown ever runs - Escape would otherwise cancel the whole dialog and discard every
		/// unsaved change. Only intercepted while an edit is actually open, so the buttons behave normally otherwise.
		/// </summary>
		protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
		{
			if (_descriptionEditor != null)
			{
				if (keyData == Keys.Enter)
				{
					EndEditDescription(/* commit = */ true);
					return true;
				}
				if (keyData == Keys.Escape)
				{
					EndEditDescription(/* commit = */ false);
					return true;
				}
			}
			return base.ProcessCmdKey(ref msg, keyData);
		}

		private void DescriptionEditor_LostFocus(object? sender, EventArgs e)
		{
			EndEditDescription(/* commit = */ true);
		}

		protected override void OnShown(EventArgs e)
		{
			base.OnShown(e);

			// Only now is ClientSize the real drawable width, with borders and any scrollbar accounted for.
			UpdateColumnWidths();
		}

		protected override void OnFormClosing(FormClosingEventArgs e)
		{
			// Ok keeps whatever is half-typed in the editor; Cancel throws it away with everything else.
			EndEditDescription(DialogResult == DialogResult.OK);
			base.OnFormClosing(e);
		}

		#endregion

		private void ArgumentsList_KeyUp(object sender, KeyEventArgs e)
		{
			if (e.KeyCode == Keys.Delete && ArgumentsList.SelectedIndices.Count == 1)
			{
				int index = ArgumentsList.SelectedIndices[0];

				// don't allow default editor arguments to be deleted
				bool isItemDefaultArgument = (GetDefaultArgumentForItem(index) != null);
				if (isItemDefaultArgument)
				{
					return;
				}

				ArgumentsList.Items.RemoveAt(index);
				if (index < ArgumentsList.Items.Count - 1)
				{
					ArgumentsList.Items[index].Selected = true;
				}
			}
		}

		private void ArgumentsList_KeyPress(object sender, KeyPressEventArgs e)
		{
			if (ArgumentsList.SelectedItems.Count == 1 && !Char.IsControl(e.KeyChar))
			{
				ListViewItem item = ArgumentsList.SelectedItems[0];

				// don't allow default editor arguments to have their text modified
				bool isItemDefaultArgument = (GetDefaultArgumentForItem(item) != null);
				if (isItemDefaultArgument)
				{
					return;
				}

				if (item.Index == ArgumentsList.Items.Count - 1)
				{
					item = CreateArgumentItem(String.Empty, true, String.Empty);
					item = ArgumentsList.Items.Insert(ArgumentsList.Items.Count - 1, item);
				}

				IntPtr newHandle = SendMessage(ArgumentsList.Handle, LvmEditlabelw, new IntPtr(item.Index), IntPtr.Zero);
				SetWindowText(newHandle, e.KeyChar.ToString());
				SendMessage(newHandle, EmSetsel, new IntPtr(1), new IntPtr(1));

				e.Handled = true;
			}
		}

		private void MoveUpButton_Click(object sender, EventArgs e)
		{
			if (ArgumentsList.SelectedIndices.Count == 1)
			{
				int index = ArgumentsList.SelectedIndices[0];
				if (index > 0)
				{
					ListViewItem item = ArgumentsList.Items[index];
					ArgumentsList.Items.RemoveAt(index);
					ArgumentsList.Items.Insert(index - 1, item);
				}
			}
		}

		private void MoveDownButton_Click(object sender, EventArgs e)
		{
			if (ArgumentsList.SelectedIndices.Count == 1)
			{
				int index = ArgumentsList.SelectedIndices[0];
				if (index < ArgumentsList.Items.Count - 2)
				{
					ListViewItem item = ArgumentsList.Items[index];
					ArgumentsList.Items.RemoveAt(index);
					ArgumentsList.Items.Insert(index + 1, item);
				}
			}
		}

		private void ResetToDefaultsButton_Click(object sender, EventArgs e)
		{
			foreach (ListViewItem item in ArgumentsList.Items)
			{
				LockableEditorArgument? defaultArgument = GetDefaultArgumentForItem(item);

				if (defaultArgument != null)
				{
					item.Checked = defaultArgument.Enabled;
				}
				else
				{
					item.Checked = false;
				}
			}
		}

		private void ImportButton_Click(object sender, EventArgs e)
		{
			using OpenFileDialog dialog = new OpenFileDialog();
			dialog.Title = "Import Command Line Arguments";
			dialog.Filter = "Argument lists (*.txt;*.md)|*.txt;*.md|Text files (*.txt)|*.txt|Markdown files (*.md)|*.md|All files (*.*)|*.*";
			dialog.CheckFileExists = true;

			if (dialog.ShowDialog(this) != DialogResult.OK)
			{
				return;
			}

			List<(string Name, string Description)> importedArguments;
			try
			{
				importedArguments = ReadArgumentsFile(dialog.FileName);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException)
			{
				MessageBox.Show(String.Format("Couldn't read {0}:\n\n{1}", dialog.FileName, ex.Message), "Import Arguments", MessageBoxButtons.OK, MessageBoxIcon.Warning);
				return;
			}

			int addedCount = 0;
			int skippedCount = 0;
			int filledCount = 0;
			int keptCount = 0;
			List<string> suspectArguments = new List<string>();
			ListViewItem? lastAddedItem = null;

			foreach ((string name, string description) in importedArguments)
			{
				// Also catches duplicates within the file itself, since matches are found against items added above.
				ListViewItem? existingItem = FindArgumentItem(name);
				if (existingItem != null)
				{
					// Fill in a missing description from the file, but never replace one that's already there - a
					// description you wrote outranks the file's. Keeping shared text current is a matter of
					// updating the source the file is generated from, not of the importer overwriting people.
					if (description.Length > 0)
					{
						string existingDescription = GetItemDescription(existingItem);
						if (existingDescription.Length == 0)
						{
							SetItemDescription(existingItem, description);
							filledCount++;
						}
						else if (!String.Equals(existingDescription, description, StringComparison.Ordinal))
						{
							// Worth mentioning, or a file with corrected wording looks like it did nothing.
							keptCount++;
						}
					}
					skippedCount++;
					continue;
				}

				// Imported arguments always arrive inactive. Which ones are useful depends on the stream and on
				// what's being tested, so that's left as a deliberate choice rather than something a file dictates.
				lastAddedItem = ArgumentsList.Items.Insert(ArgumentsList.Items.Count - 1, CreateArgumentItem(name, false, description));
				addedCount++;

				// Still imported - dropping it would lose something the file deliberately contained - but a missing
				// dash is almost always a typo, and in a long file it would otherwise scroll past unnoticed.
				if (!name.StartsWith('-'))
				{
					suspectArguments.Add(name);
				}
			}

			lastAddedItem?.EnsureVisible();
			UpdateMoveButtons();

			// Updating a description changes no rows, so without this the new text sits in the list unpainted until
			// something else forces a repaint.
			ArgumentsList.Invalidate();

			if (addedCount == 0 && skippedCount == 0)
			{
				MessageBox.Show("That file didn't contain any arguments.", "Import Arguments", MessageBoxButtons.OK, MessageBoxIcon.Information);
				return;
			}

			if (addedCount == 0)
			{
				MessageBox.Show(String.Format("All {0} argument(s) in that file were already in the list.{1}", skippedCount, DescribeDescriptionChanges(filledCount, keptCount)),
					"Import Arguments", MessageBoxButtons.OK, MessageBoxIcon.Information);
				return;
			}

			// Worth saying out loud, since nothing appears ticked afterwards.
			StringBuilder message = new StringBuilder();
			message.AppendFormat("Added {0} argument(s), all inactive.\n\nTick the ones you want passed to the editor.", addedCount);
			if (skippedCount > 0)
			{
				message.AppendFormat("\n\nSkipped {0} that were already in the list.{1}", skippedCount, DescribeDescriptionChanges(filledCount, keptCount));
			}
			if (suspectArguments.Count > 0)
			{
				const int MaxListed = 8;
				List<string> listed = (suspectArguments.Count > MaxListed) ? suspectArguments.GetRange(0, MaxListed) : suspectArguments;
				string names = String.Join(", ", listed) + ((suspectArguments.Count > MaxListed) ? ", ..." : "");
				message.AppendFormat("\n\n{0} of them {1} start with '-' and may be typos:\n{2}",
					suspectArguments.Count, (suspectArguments.Count == 1) ? "doesn't" : "don't", names);
			}
			MessageBox.Show(message.ToString(), "Import Arguments", MessageBoxButtons.OK, MessageBoxIcon.Information);
		}

		private void ExportButton_Click(object sender, EventArgs e)
		{
			using SaveFileDialog dialog = new SaveFileDialog();
			dialog.Title = "Export Command Line Arguments";
			dialog.Filter = "Text file (*.txt)|*.txt|Markdown file (*.md)|*.md";
			dialog.DefaultExt = "txt";
			dialog.AddExtension = true;
			dialog.FileName = "UnrealGameSyncArguments.txt";

			if (dialog.ShowDialog(this) != DialogResult.OK)
			{
				return;
			}

			try
			{
				WriteArgumentsFile(dialog.FileName, GetItems());
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or System.Security.SecurityException)
			{
				MessageBox.Show(String.Format("Couldn't write {0}:\n\n{1}", dialog.FileName, ex.Message), "Export Arguments", MessageBoxButtons.OK, MessageBoxIcon.Warning);
			}
		}

		/// <summary>
		/// Writes the argument list to disk, one argument per line, verbatim. Every argument is written the same way
		/// regardless of whether it's currently ticked, because import doesn't carry active state across - see
		/// <see cref="ImportButton_Click"/>.
		/// </summary>
		private static void WriteArgumentsFile(string fileName, List<LockableEditorArgument> arguments)
		{
			List<string> lines = new List<string>
			{
				"# UnrealGameSync editor command line arguments",
				"#",
				"# One argument per line. A line is imported unless it starts with '#' or ';', so comment an",
				"# argument out to leave it behind on the next import, and delete the marker to bring it back.",
				"#",
				"# Text after a trailing '#' describes what the argument does and shows in the Functionality",
				"# column. It's documentation only and never reaches the editor command line.",
				"#",
				"# Everything imported arrives inactive - tick the ones you want in the Command Line Arguments",
				"# dialog afterwards, since the useful set varies by stream and by what you're testing.",
				"",
			};

			// Line up the descriptions so the file stays readable, but don't let one long argument push the
			// whole column off to the right.
			const int MaxPadding = 40;
			int padding = 0;
			foreach (LockableEditorArgument argument in arguments)
			{
				if (argument.Description.Length > 0)
				{
					padding = Math.Max(padding, Math.Min(argument.Name.Length, MaxPadding));
				}
			}

			foreach (LockableEditorArgument argument in arguments)
			{
				lines.Add((argument.Description.Length > 0)
					? String.Format("{0}  # {1}", argument.Name.PadRight(padding), argument.Description)
					: argument.Name);
			}

			File.WriteAllLines(fileName, lines);
		}

		/// <summary>
		/// Describes what happened to the descriptions of arguments that were already in the list. "Skipped" isn't
		/// the whole story if a blank description was filled in, and a file whose wording has moved on would
		/// otherwise look like it did nothing at all.
		/// </summary>
		private static string DescribeDescriptionChanges(int filledCount, int keptCount)
		{
			StringBuilder detail = new StringBuilder();
			if (filledCount > 0)
			{
				detail.AppendFormat(" {0} of those gained a description from the file.", filledCount);
			}
			if (keptCount > 0)
			{
				detail.AppendFormat(" {0} already had a description and kept {1}, so the file's wording was ignored.",
					keptCount, (keptCount == 1) ? "it" : "them");
			}
			return detail.ToString();
		}

		/// <summary>
		/// Reads an argument list from disk: one argument per line. A line is either imported or it isn't - blank
		/// lines are skipped, and so is anything starting with '#' or ';', whether that's a note or an argument
		/// someone has commented out to leave behind. Text after a trailing '#' is taken as the argument's
		/// description rather than part of the argument.
		/// </summary>
		private static List<(string Name, string Description)> ReadArgumentsFile(string fileName)
		{
			List<(string Name, string Description)> arguments = new List<(string, string)>();
			foreach (string line in File.ReadAllLines(fileName))
			{
				string argument = line.Trim();
				if (argument.Length == 0 || argument.StartsWith('#') || argument.StartsWith(';'))
				{
					continue;
				}

				// Only a '#' with whitespace in front of it starts a description, so an argument that contains a
				// hash of its own - -Foo=a#b - survives intact.
				string description = String.Empty;
				for (int idx = 1; idx < argument.Length; idx++)
				{
					if (argument[idx] == '#' && Char.IsWhiteSpace(argument[idx - 1]))
					{
						description = argument.Substring(idx + 1).Trim();
						argument = argument.Substring(0, idx).TrimEnd();
						break;
					}
				}

				if (argument.Length > 0)
				{
					arguments.Add((argument, description));
				}
			}
			return arguments;
		}

		private ListViewItem? FindArgumentItem(string argumentName)
		{
			// The final item is the "Click to add an item..." placeholder, so it's never a match.
			for (int idx = 0; idx < ArgumentsList.Items.Count - 1; idx++)
			{
				if (String.Equals(ArgumentsList.Items[idx].Text, argumentName, StringComparison.OrdinalIgnoreCase))
				{
					return ArgumentsList.Items[idx];
				}
			}
			return null;
		}

		private void ArgumentsList_SelectedIndexChanged(object sender, EventArgs e)
		{
			UpdateMoveButtons();
		}

		private void UpdateMoveButtons()
		{
			MoveUpButton.Enabled = (ArgumentsList.SelectedIndices.Count == 1 && ArgumentsList.SelectedIndices[0] > 0);
			MoveDownButton.Enabled = (ArgumentsList.SelectedIndices.Count == 1 && ArgumentsList.SelectedIndices[0] < ArgumentsList.Items.Count - 2);
			ResetToDefaultsButton.Enabled = true;
		}

		private LockableEditorArgument? GetDefaultArgumentForItem(ListViewItem item)
		{
			int defaultArgumentindex = _defaultEditorArguments.FindIndex(x => x.Name == item.Text);

			if (defaultArgumentindex != -1)
			{
				return _defaultEditorArguments[defaultArgumentindex];
			}

			return null;
		}

		private LockableEditorArgument? GetDefaultArgumentForItem(int index)
		{
			if (index < 0 || index >= ArgumentsList.Items.Count)
			{
				return null;
			}

			return GetDefaultArgumentForItem(ArgumentsList.Items[index]);
		}

		private string GetDefaultArgumentDebugText(ListViewItem item)
		{
			string extraInfo = "";

			LockableEditorArgument? defaultArgument = GetDefaultArgumentForItem(item);

			if (defaultArgument != null)
			{
				extraInfo = extraInfo + "    Default";

				if (defaultArgument.Locked)
				{
					extraInfo = extraInfo + ": Locked";
				}
				else if (item.Checked != defaultArgument.Enabled)
				{
					extraInfo = extraInfo + ": Modified";
				}
			}

			return extraInfo;
		}

		private void ArgumentsList_ItemCheck(object? sender, ItemCheckEventArgs e)
		{
			LockableEditorArgument? defaultArgument = GetDefaultArgumentForItem(e.Index);

			if ((defaultArgument != null) && defaultArgument.Locked)
			{ 
				e.NewValue = defaultArgument.Enabled ? CheckState.Checked : CheckState.Unchecked;
			}
		}
	}
}
