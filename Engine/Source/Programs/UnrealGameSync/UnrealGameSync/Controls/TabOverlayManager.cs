// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Windows.Forms;

namespace UnrealGameSync
{
	/// <summary>
	/// Manages the overlay shown over a host control (see <see cref="ControlOverlay"/>). At most one overlay is shown at a
	/// time; it's represented by a <see cref="TabOverlayHandle"/> that its content uses to drive the tab's status indicator,
	/// toggle the overlay header, and dismiss itself. <see cref="TabState"/> lets the host surface a single tab indicator for
	/// whatever overlay is open.
	/// </summary>
	sealed class TabOverlayManager
	{
		readonly Control _host;
		readonly Action _onStateChanged;
		TabOverlayHandle? _handle;

		/// <param name="host">The control overlays are shown over.</param>
		/// <param name="onStateChanged">Invoked when <see cref="TabState"/> may have changed.</param>
		public TabOverlayManager(Control host, Action onStateChanged)
		{
			_host = host;
			_onStateChanged = onStateChanged;
		}

		/// <summary>Whether an overlay is currently shown.</summary>
		public bool ShowingOverlay => _handle != null;

		/// <summary>The state of the open overlay.</summary>
		public TabState TabState => _handle?.State ?? TabState.None;

		/// <summary>
		/// Shows an overlay oer the host beneath <paramref name="title"/>. The content is built by <paramref name="createContent"/>,
		/// which is handed the overlay's <see cref="TabOverlayHandle"/> so it can wire its callbacks (state / header / close) to it.
		/// Only one overlay may be shown at a time; throws if one is already open (check <see cref="ShowingOverlay"/> first).
		/// </summary>
		public TabOverlayHandle Show(string title, Func<TabOverlayHandle, Control> createContent)
		{
			if (_handle != null)
			{
				throw new InvalidOperationException("An overlay is already shown; only one can be shown at a time.");
			}

			ControlOverlay overlay = ControlOverlay.Show(_host, title);
			TabOverlayHandle handle = new TabOverlayHandle(this);
			handle.Attach(overlay);
			_handle = handle;

			// Set the content only after the handle is attached and registered, so anything the content does on startup (e.g.
			// hiding the header or reporting busy state) is applied to the live overlay rather than being lost.
			overlay.SetContent(createContent(handle));

			_onStateChanged();
			return handle;
		}

		internal void NotifyStateChanged()
		{
			_onStateChanged();
		}

		internal void Remove(TabOverlayHandle handle)
		{
			if (_handle == handle)
			{
				_handle = null;
				_onStateChanged();
			}
		}
	}

	/// <summary>
	/// The overlay registered with a <see cref="TabOverlayManager"/>. The overlay's content uses it to report the tab status
	/// it contributes, show/hide the overlay header, and close the overlay.
	/// </summary>
	sealed class TabOverlayHandle
	{
		readonly TabOverlayManager _manager;
		ControlOverlay? _overlay;
		TabState _state = TabState.None;

		internal TabOverlayHandle(TabOverlayManager manager)
		{
			_manager = manager;
		}

		internal void Attach(ControlOverlay overlay)
		{
			_overlay = overlay;
		}

		/// <summary>The tab status.</summary>
		public TabState State
		{
			get => _state;
			set
			{
				if (_state != value)
				{
					_state = value;
					_manager.NotifyStateChanged();
				}
			}
		}

		/// <summary>Shows or hides the overlay's title header.</summary>
		public void SetTitleVisible(bool visible)
		{
			_overlay?.SetTitleVisible(visible);
		}

		/// <summary>Closes the overlay, restoring the host content it covered.</summary>
		public void Close()
		{
			ControlOverlay? overlay = _overlay;
			_overlay = null;
			_state = TabState.None;
			_manager.Remove(this);
			overlay?.Close();
		}
	}
}
