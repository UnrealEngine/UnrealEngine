// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using EpicGames.Core;

namespace UnrealGameSync
{
	/// <summary>
	/// Delete prompt for a sync filter change that removes more files than DeleteWindow can list individually.
	/// Shows the removal grouped by location with sizes, so the decision is made on gigabytes rather than a bare file count.
	/// Checked locations are removed, unchecked ones are kept.
	/// The download the sync performs afterwards is estimated only on request (WorkspaceUpdate.EstimateDownloadAsync).
	/// </summary>
	public partial class FilterChangeWindow : ThemedForm
	{
		readonly Dictionary<string, bool> _filesToDelete;
		readonly Func<Action<int>, CancellationToken, Task<(int Files, long Bytes)>>? _estimateDownload;
		CancellationTokenSource? _estimateCancellation;
		// Directory prefix shared by every location (empty when there is none), shown once in the column header instead of on each row.
		readonly string _commonLocationPrefix;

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

			_commonLocationPrefix = FindCommonLocationPrefix(impact.Groups.Select(g => g.Name));
			LocationHeader.Text = _commonLocationPrefix.Length > 0 ? $"Remove | Location (under {_commonLocationPrefix}/)" : "Remove | Location";

			foreach (FilterChangeImpactGroup group in impact.Groups)
			{
				ListViewItem item = new ListViewItem(StripLocationPrefix(group.Name));
				item.ToolTipText = group.Name;
				item.SubItems.Add(group.DepotPaths.Count.ToString("N0"));
				item.SubItems.Add(StringUtils.FormatBytesString(group.Bytes, 1));
				item.Tag = group;
				item.Checked = IsGroupChecked(group);
				GroupList.Items.Add(item);
			}

			GroupList.ClientSizeChanged += (sender, args) => UpdateLocationColumnWidth();
			UpdateLocationColumnWidth();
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
			text.Append($"The sync filter has changed. {impact.RemoveFileCount:N0} files ({StringUtils.FormatBytesString(impact.RemoveBytes, 1)}) in {impact.Groups.Count:N0} locations will be removed from disk.");
			if (impact.RemoveMissingOnDisk > 0)
			{
				text.Append($" {impact.RemoveMissingOnDisk:N0} of them are already missing on disk.");
			}
			text.AppendLine();
			text.Append("Checked locations are removed from disk; unchecked ones stay for now (they remain excluded by the filter and are listed again next time).");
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

		// Keep all is a commit, not a selection helper: it answers the prompt with "remove nothing" and the sync continues.
		// The designer gives the button DialogResult.OK, so it closes the window after this handler.
		private void KeepAll_Click(object sender, EventArgs e)
		{
			foreach (ListViewItem? item in GroupList.Items)
			{
				item!.Checked = false;
			}
			ApplySelection();
		}

		private void SelectAll_Click(object sender, EventArgs e)
		{
			foreach (ListViewItem? item in GroupList.Items)
			{
				item!.Checked = true;
			}
		}

		// Writes the per-location checks back as per-file decisions, which is what the sync stage removes.
		private void ApplySelection()
		{
			foreach (ListViewItem? item in GroupList.Items)
			{
				FilterChangeImpactGroup group = (FilterChangeImpactGroup)item!.Tag!;
				foreach (string depotPath in group.DepotPaths)
				{
					_filesToDelete[depotPath] = item.Checked;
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
