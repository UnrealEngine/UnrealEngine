// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;

namespace UnrealToolbox.Plugins.UnrealOnboard;

partial class BoardingPassDiskView : UserControl
{
	public BoardingPassDiskView()
	{
		InitializeComponent();
	}

	// Rebuild the per-drive rows whenever the bound BoardingPassDetail changes (re-selecting a different pass).
	// Drive enumeration is a fast, local OS query — permitted on selection (no package resolve / no depot I/O).
	protected override void OnDataContextChanged(EventArgs e)
	{
		base.OnDataContextChanged(e);
		long? required = (DataContext as BoardingPassDetail)?.BuiltBytes;
		DrivesList.ItemsSource = EnumerateFixedDrives(required, DriveInfo.GetDrives);
	}

	internal static IReadOnlyList<DiskUsageRowViewModel> EnumerateFixedDrives(long? requiredBytes, Func<DriveInfo[]> getDrives)
	{
		List<DiskUsageRowViewModel> rows = new List<DiskUsageRowViewModel>();
		DriveInfo[] drives;
		try
		{
			drives = getDrives();
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			return rows;
		}

		foreach (DriveInfo drive in drives)
		{
			try
			{
				if (drive.DriveType != DriveType.Fixed || !drive.IsReady)
				{
					continue;
				}
				rows.Add(new DiskUsageRowViewModel(drive.Name, drive.TotalSize, drive.AvailableFreeSpace, requiredBytes));
			}
			catch (IOException)
			{
				// Skip a drive whose size can't be read; not fatal.
			}
			catch (UnauthorizedAccessException)
			{
			}
		}
		return rows;
	}
}
