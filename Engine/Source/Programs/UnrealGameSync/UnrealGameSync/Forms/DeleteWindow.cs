// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Windows.Forms;
using EpicGames.Core;

namespace UnrealGameSync
{
	public partial class DeleteWindow : ThemedForm
	{
		readonly Dictionary<string, bool> _filesToDelete;

		public DeleteWindow(Dictionary<string, bool> inFilesToDelete, FilterChangeImpact? impact = null)
		{
			InitializeComponent();
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));

			_filesToDelete = inFilesToDelete;

			if (impact != null)
			{
				// The label is AutoSize, so push the list down by whatever the extra line added.
				int previousHeight = label1.Height;
				label1.Text = $"{impact.RemoveFileCount:N0} files ({StringUtils.FormatBytesString(impact.RemoveBytes, 1)}) are excluded by your sync filter.\nSelect which files you want to remove:";
				int delta = label1.Height - previousHeight;
				FileList.Top += delta;
				FileList.Height -= delta;
			}

			foreach (KeyValuePair<string, bool> fileToDelete in _filesToDelete)
			{
				ListViewItem item = new ListViewItem(fileToDelete.Key);
				item.Tag = fileToDelete.Key;
				item.Checked = fileToDelete.Value;
				FileList.Items.Add(item);
			}
		}

		private void UncheckAll_Click(object sender, EventArgs e)
		{
			foreach (ListViewItem? item in FileList.Items)
			{
				item!.Checked = false;
			}
		}

		private void CheckAll_Click(object sender, EventArgs e)
		{
			foreach (ListViewItem? item in FileList.Items)
			{
				item!.Checked = true;
			}
		}

		private void ContinueButton_Click(object sender, EventArgs e)
		{
			foreach (ListViewItem? item in FileList.Items)
			{
				_filesToDelete[(string)item!.Tag!] = item.Checked;
			}
		}
	}
}
