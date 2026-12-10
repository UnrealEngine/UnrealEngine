// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Windows.Forms;

namespace UnrealGameSync
{
	/// <summary>
	/// A ListView that reports when it scrolls.
	///
	/// ListView raises no scroll event of its own, and the usual stand-ins don't cover it: the scrollbar is part of
	/// the control's non-client area, so dragging or clicking it never moves focus off a child control, and a mouse
	/// wheel only reaches the control when nothing else has claimed it. Anything positioned over the list - such as
	/// an in-place cell editor - therefore has no way to notice that the rows beneath it have moved.
	///
	/// Follows the same approach as <see cref="BuildListControl"/>, which watches for these messages for its own
	/// scrolling needs.
	/// </summary>
	class ScrollNotifyListView : ListView
	{
		const int WmVscroll = 0x115;
		const int WmHscroll = 0x114;
		const int WmMousewheel = 0x020A;

		public delegate void OnScrollDelegate();

		public event OnScrollDelegate? OnScroll;

		protected override void WndProc(ref Message message)
		{
			base.WndProc(ref message);

			switch (message.Msg)
			{
				case WmVscroll:
				case WmHscroll:
				case WmMousewheel:
					OnScroll?.Invoke();
					break;
			}
		}
	}
}
