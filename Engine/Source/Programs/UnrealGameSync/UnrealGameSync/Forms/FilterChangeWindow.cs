// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using System.Windows.Forms.VisualStyles;
using EpicGames.Core;

namespace UnrealGameSync
{
	/// <summary>
	/// Delete prompt for a sync filter change that removes more files than DeleteWindow can list individually.
	/// Shows the removal grouped by location with sizes, so the decision is made on gigabytes rather than a bare file count.
	/// Checked locations are removed, unchecked ones are kept.
	/// The search box narrows the list so a large removal can be reviewed by name; hidden rows keep their check state.
	/// The download the sync performs afterwards is estimated only on request (WorkspaceUpdate.EstimateDownloadAsync).
	/// </summary>
	public partial class FilterChangeWindow : ThemedForm, IDpiLayoutFixupAware
	{
		readonly Dictionary<string, bool> _filesToDelete;
		readonly Func<Action<int>, CancellationToken, Task<(int Files, long Bytes)>>? _estimateDownload;
		CancellationTokenSource? _estimateCancellation;

		// Directory prefix shared by every location (empty when there is none), shown once in the column header instead of on each row.
		readonly string _commonLocationPrefix;

		// Every row, in impact order. The search shows a subset of these, so this is the full set.
		readonly List<ListViewItem> _allItems = new List<ListViewItem>();

		// Rows matching the current search, in impact order. GroupList is a virtual list over this, so filtering only swaps the list and its count;
		// hosting thousands of real items made every keystroke take seconds.
		List<ListViewItem> _shownItems = new List<ListViewItem>();

		// Returned for an index outside _shownItems (see GroupList_RetrieveVirtualItem). It has no check state and draws as an empty row.
		readonly ListViewItem _placeholderItem = new ListViewItem(new[] { String.Empty, String.Empty, String.Empty });

		// Check state of every row, shown or not. The list's native check boxes are off (a virtual list cannot keep them), so this is the only record;
		// the check boxes are drawn from it in DrawSubItem and toggled by GroupList_MouseDown and GroupList_KeyDown.
		readonly Dictionary<ListViewItem, bool> _itemChecked = new Dictionary<ListViewItem, bool>();

		// Space either side of the drawn check box; the box plus its margins is the click target that toggles a row.
		const int CheckBoxMargin = 4;

		// Width of the drawn check box glyph, measured on first paint (13 is the unscaled glyph).
		int _checkBoxWidth = 13;

		// Terms of the current search, highlighted in the Location column. Empty when no search is applied.
		string[] _searchTerms = Array.Empty<string>();

		/// <summary>
		/// True when the user asked not to see this prompt again.
		/// The caller stores it as the Always Delete Files option, so later syncs remove excluded files without stopping.
		/// </summary>
		public bool AlwaysRemove => AlwaysRemoveCheckBox.Checked;

		/// <param name="impact">The removal grouped by location, with sizes</param>
		/// <param name="filesToDelete">Depot path to delete flag, cleared for every file under a location the user unchecks</param>
		/// <param name="estimateDownload">Runs the download estimate with a progress callback (records enumerated so far, any thread) and a cancellation token, or null to hide the button</param>
		public FilterChangeWindow(FilterChangeImpact impact, Dictionary<string, bool> filesToDelete, Func<Action<int>, CancellationToken, Task<(int Files, long Bytes)>>? estimateDownload = null)
		{
			InitializeComponent();
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));

			_filesToDelete = filesToDelete;
			_estimateDownload = estimateDownload;

			// AcceptButton is Cancel (see the designer): Enter must never remove files, matching DeleteWindow.
			SummaryLabel.Text = BuildSummary(impact);
			EstimateButton.Visible = estimateDownload != null;
			EstimateLabel.Visible = estimateDownload != null;

			// The estimate label is one line with an ellipsis, so its tooltip carries the full text.
			EstimateLabel.TextChanged += (sender, args) => EstimateToolTip.SetToolTip(EstimateLabel, EstimateLabel.Text);

			_commonLocationPrefix = FindCommonLocationPrefix(impact.Groups.Select(g => g.Name));
			LocationHeader.Text = _commonLocationPrefix.Length > 0 ? $"Remove | Directories (under {_commonLocationPrefix}/)" : "Remove | Directories";

			foreach (FilterChangeImpactGroup group in impact.Groups)
			{
				ListViewItem item = new ListViewItem(StripLocationPrefix(group.Name));
				item.ToolTipText = group.Name;
				item.SubItems.Add(group.DepotPaths.Count.ToString("N0"));
				item.SubItems.Add(StringUtils.FormatBytesString(group.Bytes, 1));
				item.Tag = group;
				_itemChecked[item] = IsGroupChecked(group);
				_allItems.Add(item);
			}

			SearchTextBox.CueBanner = "Search";
			RebuildList();

			// Owner-drawn rows flicker while scrolling and hovering unless the list is double buffered (as in SdkInfoWindow).
			typeof(Control).GetProperty("DoubleBuffered", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance)!.SetValue(GroupList, true, null);

			GroupList.ClientSizeChanged += (sender, args) => UpdateLocationColumnWidth();
			UpdateLocationColumnWidth();

			SummaryLabel.SizeChanged += (sender, args) => LayoutSearchRow();
			LayoutSearchRow();
		}

		// The DPI layout repair restores the search row and list from their anchors; fit them to the summary again
		void IDpiLayoutFixupAware.OnDpiLayoutRestored()
		{
			LayoutSearchRow();
			LayoutShownLabel();
		}

		/// <summary>
		/// Fits the summary to its wrapped text and sits the search row and list directly below it, so the gap stays small however the text wraps.
		/// The list keeps its bottom edge, taking whatever height the summary leaves.
		/// </summary>
		void LayoutSearchRow()
		{
			const int Gap = 6;
			int summaryHeight = SummaryLabel.GetPreferredSize(new Size(SummaryLabel.Width, 0)).Height;
			if (SummaryLabel.Height != summaryHeight)
			{
				// Re-enters through SizeChanged with the fitted height, which is then a no-op.
				SummaryLabel.Height = summaryHeight;
				return;
			}

			int searchTop = SummaryLabel.Bottom + Gap;
			int listBottom = GroupList.Bottom;
			SearchTextBox.Top = searchTop;
			ShownLabel.Top = searchTop;
			ShownLabel.Height = SearchTextBox.Height;
			GroupList.Top = SearchTextBox.Bottom + Gap;
			GroupList.Height = Math.Max(0, listBottom - GroupList.Top);
		}

		/// <summary>
		/// Sizes the shown count to its text at the list's right edge and stretches the search box up to it, leaving a small margin.
		/// </summary>
		void LayoutShownLabel()
		{
			const int Margin = 6;
			int width = TextRenderer.MeasureText(ShownLabel.Text, ShownLabel.Font).Width + 2;
			ShownLabel.SetBounds(GroupList.Right - width, ShownLabel.Top, width, ShownLabel.Height);
			SearchTextBox.Width = Math.Max(50, ShownLabel.Left - Margin - SearchTextBox.Left);
		}

		/// <summary>
		/// The Location column takes whatever width the Files and Size columns leave, so widening the window widens the
		/// paths instead of adding an empty fourth column.
		/// </summary>
		void UpdateLocationColumnWidth()
		{
			int available = GroupList.ClientSize.Width - FilesHeader.Width - SizeHeader.Width - SystemInformation.VerticalScrollBarWidth;
			LocationHeader.Width = Math.Max(200, available);
		}

		/// <summary>
		/// Longest directory prefix (on "/" boundaries) shared by every location,
		/// at least two segments long and strictly shorter than every location so no row ends up empty.
		/// Empty string when there is none.
		/// </summary>
		static string FindCommonLocationPrefix(IEnumerable<string> locations)
		{
			List<string[]> split = locations.Select(l => l.Split('/', StringSplitOptions.RemoveEmptyEntries)).ToList();
			if (split.Count == 0)
			{
				return String.Empty;
			}
			int common = split.Min(s => s.Length);
			for (int idx = 0; idx < common; idx++)
			{
				string segment = split[0][idx];
				if (split.Any(s => !s[idx].Equals(segment, StringComparison.OrdinalIgnoreCase)))
				{
					common = idx;
					break;
				}
			}
			// Strictly shorter than the shortest location, so a location equal to the prefix keeps a visible name.
			common = Math.Min(common, split.Min(s => s.Length) - 1);
			return common >= 2 ? String.Join("/", split[0].Take(common)) : String.Empty;
		}

		string StripLocationPrefix(string location)
		{
			if (_commonLocationPrefix.Length > 0 && location.StartsWith(_commonLocationPrefix + "/", StringComparison.OrdinalIgnoreCase))
			{
				return location.Substring(_commonLocationPrefix.Length + 1);
			}
			return location;
		}

		static string BuildSummary(FilterChangeImpact impact)
		{
			StringBuilder text = new StringBuilder();
			text.Append($"The sync filter has changed. {impact.RemoveFileCount:N0} files ({StringUtils.FormatBytesString(impact.RemoveBytes, 1)}) in {impact.Groups.Count:N0} directories will be removed from disk.");
			if (impact.RemoveMissingOnDisk > 0)
			{
				text.Append($" {impact.RemoveMissingOnDisk:N0} of them are already missing on disk.");
			}
			text.AppendLine();
			text.Append("Checked directories are removed from disk; unchecked ones stay for now (they remain excluded by the filter and are listed again next time).");
			return text.ToString();
		}

		bool IsGroupChecked(FilterChangeImpactGroup group)
		{
			foreach (string depotPath in group.DepotPaths)
			{
				if (_filesToDelete.TryGetValue(depotPath, out bool delete) && !delete)
				{
					return false;
				}
			}
			return true;
		}

		/// <summary>
		/// True when the location contains every search term, case-insensitively.
		/// Matches the full location, including the prefix the column header strips, so a search for a parent folder still finds its rows.
		/// </summary>
		static bool MatchesSearch(string location, string[] terms)
		{
			return terms.All(term => location.Contains(term, StringComparison.OrdinalIgnoreCase));
		}

		// Shows only the rows matching the search. Hidden rows keep their check state and are still applied on removal.
		void RebuildList()
		{
			string[] terms = SearchTextBox.Text.Split(' ', StringSplitOptions.RemoveEmptyEntries);
			_searchTerms = terms;
			// Selected indices refer to the previous rows, so drop them while those rows are still the ones the list retrieves:
			// clearing makes the list fetch the rows it deselects, which may lie beyond the end of the new, shorter list.
			GroupList.SelectedIndices.Clear();
			_shownItems = _allItems.Where(item => MatchesSearch(((FilterChangeImpactGroup)item.Tag!).Name, terms)).ToList();
			GroupList.VirtualListSize = _shownItems.Count;
			GroupList.Invalidate();

			ShownLabel.Text = terms.Length > 0 ? $"{_shownItems.Count:N0} of {_allItems.Count:N0} shown" : $"{_allItems.Count:N0} directories";
			LayoutShownLabel();
		}

		private void SearchTextBox_TextChanged(object sender, EventArgs e)
		{
			RebuildList();
		}

		/// <summary>
		/// Character ranges of the text covered by any search term, sorted and merged so overlapping terms highlight once.
		/// </summary>
		static List<(int Start, int Length)> FindMatchRanges(string text, string[] terms)
		{
			List<(int Start, int End)> ranges = new List<(int Start, int End)>();
			foreach (string term in terms)
			{
				for (int idx = text.IndexOf(term, StringComparison.OrdinalIgnoreCase); idx >= 0; idx = text.IndexOf(term, idx + term.Length, StringComparison.OrdinalIgnoreCase))
				{
					ranges.Add((idx, idx + term.Length));
				}
			}
			ranges.Sort();

			List<(int Start, int Length)> merged = new List<(int Start, int Length)>();
			int start = -1, end = -1;
			foreach ((int rangeStart, int rangeEnd) in ranges)
			{
				if (rangeStart > end)
				{
					if (end > start)
					{
						merged.Add((start, end - start));
					}
					start = rangeStart;
				}
				end = Math.Max(end, rangeEnd);
			}
			if (end > start)
			{
				merged.Add((start, end - start));
			}
			return merged;
		}

		// The list is owner drawn so the Location column can highlight the search terms; the header stays native.
		private void GroupList_DrawColumnHeader(object? sender, DrawListViewColumnHeaderEventArgs e)
		{
			e.DrawDefault = true;
		}

		// Rows are painted cell by cell in DrawSubItem. Painting the row here as well flickers, because hovering repaints only the item.
		private void GroupList_DrawItem(object? sender, DrawListViewItemEventArgs e)
		{
		}

		private void GroupList_DrawSubItem(object? sender, DrawListViewSubItemEventArgs e)
		{
			if (e.Item == null || e.SubItem == null)
			{
				e.DrawDefault = true;
				return;
			}

			// The first cell reports the whole row as its bounds, so clamp it to the Location column.
			Rectangle bounds = e.ColumnIndex == 0 ? new Rectangle(e.Bounds.X, e.Bounds.Y, LocationHeader.Width, e.Bounds.Height) : e.Bounds;

			using (SolidBrush backgroundBrush = new SolidBrush(e.Item.Selected ? Theme.MenuHighlightBGColor : GroupList.BackColor))
			{
				e.Graphics.FillRectangle(backgroundBrush, bounds);
			}

			// The placeholder row has no check state; leave it blank.
			if (!_itemChecked.TryGetValue(e.Item, out bool isChecked))
			{
				return;
			}

			const TextFormatFlags Flags = TextFormatFlags.SingleLine | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.NoPadding;
			if (e.ColumnIndex != 0)
			{
				Rectangle textBounds = Rectangle.FromLTRB(bounds.Left + 4, bounds.Top, bounds.Right - 6, bounds.Bottom);
				TextRenderer.DrawText(e.Graphics, e.SubItem.Text, GroupList.Font, textBounds, Theme.TextColor, Flags | TextFormatFlags.Right | TextFormatFlags.EndEllipsis);
				return;
			}

			Size glyphSize = CheckBoxRenderer.GetGlyphSize(e.Graphics, CheckBoxState.UncheckedNormal);
			_checkBoxWidth = glyphSize.Width;
			Point glyphLocation = new Point(bounds.Left + CheckBoxMargin, bounds.Top + (bounds.Height - glyphSize.Height) / 2);
			CheckBoxRenderer.DrawCheckBox(e.Graphics, glyphLocation, isChecked ? CheckBoxState.CheckedNormal : CheckBoxState.UncheckedNormal);

			int labelLeft = glyphLocation.X + glyphSize.Width + CheckBoxMargin;
			Rectangle labelBounds = Rectangle.FromLTRB(labelLeft + 2, bounds.Top, bounds.Right - 2, bounds.Bottom);
			string text = e.SubItem.Text;
			List<(int Start, int Length)> matches = FindMatchRanges(text, _searchTerms);
			if (matches.Count == 0)
			{
				TextRenderer.DrawText(e.Graphics, text, GroupList.Font, labelBounds, Theme.TextColor, Flags | TextFormatFlags.EndEllipsis);
				return;
			}

			// Draw the text in runs, filling behind the matched runs. A path wider than the column is clipped rather than ellipsized.
			Color highlightColor = Theme.UseDarkMode ? Color.FromArgb(110, 90, 20) : Color.FromArgb(255, 225, 110);
			GraphicsState state = e.Graphics.Save();
			e.Graphics.SetClip(labelBounds);
			int x = labelBounds.Left;
			int position = 0;
			foreach ((int start, int length) in matches.Append((text.Length, 0)))
			{
				foreach ((int runStart, int runLength, bool highlight) in new[] { (position, start - position, false), (start, length, true) })
				{
					if (runLength == 0 || x >= labelBounds.Right)
					{
						continue;
					}
					string run = text.Substring(runStart, runLength);
					int width = TextRenderer.MeasureText(e.Graphics, run, GroupList.Font, new Size(Int32.MaxValue, labelBounds.Height), Flags).Width;
					Rectangle runBounds = new Rectangle(x, labelBounds.Top, width, labelBounds.Height);
					if (highlight)
					{
						using SolidBrush highlightBrush = new SolidBrush(highlightColor);
						e.Graphics.FillRectangle(highlightBrush, Rectangle.Inflate(runBounds, 0, -1));
					}
					TextRenderer.DrawText(e.Graphics, run, GroupList.Font, runBounds, Theme.TextColor, Flags);
					x += width;
				}
				position = start + length;
			}
			e.Graphics.Restore(state);
		}

		private void GroupList_RetrieveVirtualItem(object? sender, RetrieveVirtualItemEventArgs e)
		{
			// The list can still ask for an index from before the last search (its focused row, say) while VirtualListSize catches up.
			// It must be given an item, so hand back an empty placeholder rather than throwing out of a window message.
			e.Item = e.ItemIndex >= 0 && e.ItemIndex < _shownItems.Count ? _shownItems[e.ItemIndex] : _placeholderItem;
		}

		// Pressing a row's check box (or its margins) toggles that row, as the native check box did.
		// MouseDown rather than MouseClick: ListView raises MouseClick only from the native click notification, which a press does not always produce,
		// while MouseDown fires for every press, including the second press of a double click.
		private void GroupList_MouseDown(object? sender, MouseEventArgs e)
		{
			if (e.Button != MouseButtons.Left)
			{
				return;
			}
			ListViewItem? item = GroupList.HitTest(e.Location).Item;
			if (item != null && e.X - item.Bounds.Left < _checkBoxWidth + 2 * CheckBoxMargin && _itemChecked.TryGetValue(item, out bool isChecked))
			{
				SetChecked(new[] { item }, !isChecked);
			}
		}

		// Space toggles the selected rows together, following the focused row, like a native check box list.
		private void GroupList_KeyDown(object? sender, KeyEventArgs e)
		{
			if (e.KeyCode != Keys.Space || e.Modifiers != Keys.None)
			{
				return;
			}
			List<ListViewItem> selected = GroupList.SelectedIndices.Cast<int>().Where(idx => idx < _shownItems.Count).Select(idx => _shownItems[idx]).ToList();
			if (selected.Count == 0)
			{
				return;
			}
			ListViewItem lead = GroupList.FocusedItem is ListViewItem focused && selected.Contains(focused) ? focused : selected[0];
			SetChecked(selected, !_itemChecked[lead]);
			e.Handled = true;
			e.SuppressKeyPress = true;
		}

		// AcceptButton is Cancel, so Enter in the search box would close the prompt mid-search; swallow it there.
		// Escape clears a non-empty search before it can cancel the prompt.
		protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
		{
			if (SearchTextBox.Focused)
			{
				if (keyData == Keys.Enter)
				{
					return true;
				}
				if (keyData == Keys.Escape && SearchTextBox.TextLength > 0)
				{
					SearchTextBox.Clear();
					return true;
				}
			}
			return base.ProcessCmdKey(ref msg, keyData);
		}

		void SetChecked(IEnumerable<ListViewItem> items, bool value)
		{
			foreach (ListViewItem item in items)
			{
				_itemChecked[item] = value;
			}
			GroupList.Invalidate();
		}

		// Keep all is a commit, not a selection helper: it answers the prompt with "remove nothing" and the sync continues.
		// The designer gives the button DialogResult.OK, so it closes the window after this handler.
		// Covers rows the search hides too.
		private void KeepAll_Click(object sender, EventArgs e)
		{
			SetChecked(_allItems, false);
			ApplySelection();
		}

		// Checks every location, including rows the search hides.
		private void SelectAll_Click(object sender, EventArgs e)
		{
			SetChecked(_allItems, true);
		}

		// Writes the per-location checks back as per-file decisions, which is what the sync stage removes.
		// Reads _itemChecked rather than GroupList so rows the search hides are applied too.
		private void ApplySelection()
		{
			foreach (ListViewItem item in _allItems)
			{
				FilterChangeImpactGroup group = (FilterChangeImpactGroup)item.Tag!;
				bool delete = _itemChecked[item];
				foreach (string depotPath in group.DepotPaths)
				{
					_filesToDelete[depotPath] = delete;
				}
			}
		}

		private async void EstimateButton_Click(object sender, EventArgs e)
		{
			if (_estimateCancellation != null)
			{
				_estimateCancellation.Cancel();
				return;
			}
			if (_estimateDownload == null)
			{
				return;
			}

			_estimateCancellation = new CancellationTokenSource();
			EstimateButton.Text = "Cancel estimate";
			EstimateLabel.Text = "Estimating download...";
			try
			{
				// Progress arrives from the Perforce client's thread, so marshal onto the UI thread and drop it once the window is gone.
				void OnProgress(int records)
				{
					try
					{
						BeginInvoke(() => EstimateLabel.Text = $"Estimating download... ({records:N0} records)");
					}
					catch (InvalidOperationException)
					{
						// The window closed before the marshal, so there is nothing left to show.
					}
				}
				(int files, long bytes) = await _estimateDownload(OnProgress, _estimateCancellation.Token);
				SetEstimateText($"Download after removal: {files:N0} files ({StringUtils.FormatBytesString(bytes, 1)})");
			}
			catch (OperationCanceledException)
			{
				SetEstimateText("Estimate cancelled.");
			}
			catch (Exception ex)
			{
				SetEstimateText("Estimate failed: " + ex.Message);
			}
			finally
			{
				// Dispose(bool) may have released the source already when the window closed mid-estimate.
				_estimateCancellation?.Dispose();
				_estimateCancellation = null;
				if (!IsDisposed)
				{
					EstimateButton.Text = "Estimate download...";
				}
			}
		}

		// The estimate continues on the UI thread after the await, which may be after the user closed the window.
		// Closing cancels the estimate, so the continuation lands here on a disposed form.
		void SetEstimateText(string text)
		{
			if (!IsDisposed)
			{
				EstimateLabel.Text = text;
			}
		}

		protected override void OnFormClosing(FormClosingEventArgs e)
		{
			_estimateCancellation?.Cancel();
			base.OnFormClosing(e);
		}

		private void RemoveAndSyncButton_Click(object sender, EventArgs e)
		{
			ApplySelection();
		}
	}
}
