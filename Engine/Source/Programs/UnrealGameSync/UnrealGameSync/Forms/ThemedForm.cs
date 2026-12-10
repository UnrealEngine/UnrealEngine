// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Windows.Forms;

namespace UnrealGameSync
{
	public class ThemedForm : Form
	{
		// WinForms raises WM_DPICHANGED from inside CreateHandle, and can nest one DPI change inside another. Only the outermost call
		// records and repairs the layout: inner calls run while layout is suspended, where any anchors we set would be overwritten.
		int _dpiLayoutFixupDepth;

		// Number of DPI changes seen, including nested ones. A dialog shown over an owner on another monitor can be rescaled to one DPI and
		// straight back again inside a single DPI change, so the layout has to be repaired even when the DPI ends up where it started.
		int _dpiChangeCount;

		protected override void CreateHandle()
		{
			// The window is laid out for the system DPI until it has a handle. If the handle is created on a monitor with a different
			// scale, WinForms rescales the window and breaks its anchored controls; put them back afterwards.
			RunWithDpiLayoutFixup(DeviceDpi, () => base.CreateHandle());
		}

		protected override void OnDpiChanged(DpiChangedEventArgs e)
		{
			// Moved to a monitor with a different scale. Same repair as above; DeviceDpi already has the new value here.
			_dpiChangeCount++;
			RunWithDpiLayoutFixup(e.DeviceDpiOld, () => base.OnDpiChanged(e));
		}

		void RunWithDpiLayoutFixup(int dpi, Action action)
		{
			if (_dpiLayoutFixupDepth > 0)
			{
				action();
				return;
			}

			_dpiLayoutFixupDepth++;
			try
			{
				// Take the snapshot before creating any missing handles: during a DPI change the window already has the new DPI, so creating a
				// hidden container's handle now would rescale it before it is recorded, and the repair would then scale it a second time.
				DpiLayoutFixup.Snapshot snapshot = DpiLayoutFixup.Capture(this, dpi);
				int dpiChangeCount = _dpiChangeCount;
				action();
				DpiLayoutFixup.CreateNestedContainerHandles(this);

				// Resizing the window in Apply can move it onto another monitor and rescale it again, inside Apply. That inner change only runs
				// the rescale (see above), so apply the snapshot again for the new DPI. The snapshot is the layout from before any of these
				// changes, so it can be applied any number of times; give up after a few in case the window keeps crossing between monitors.
				bool force = _dpiChangeCount != dpiChangeCount;
				for (int pass = 0; pass < 3; pass++)
				{
					int applyDpiChangeCount = _dpiChangeCount;
					DpiLayoutFixup.Apply(this, snapshot, force);
					if (_dpiChangeCount == applyDpiChangeCount)
					{
						break;
					}
					force = true;
				}
			}
			finally
			{
				_dpiLayoutFixupDepth--;
			}
		}

		protected override void OnHandleCreated(EventArgs e)
		{
			base.OnHandleCreated(e);

			ThemeManager?.ApplyThemeRecursively(this);
		}

		protected static ApplicationThemeManager? ThemeManager => ProgramApplicationContext.GetThemeManager();
		protected static ApplicationTheme Theme => ProgramApplicationContext.GetTheme();
	}
}
