// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Drawing;
using System.Windows.Forms;

namespace UnrealGameSync
{
	/// <summary>
	/// Temporarily replaces a host control's content with an overlay: a panel that fills the host, with an optional title
	/// header along the top and a single hosted content control filling the area below it. The host's currently-visible
	/// children are hidden while the overlay is shown and restored when it is closed.
	/// </summary>
	sealed class ControlOverlay : Panel
	{
		readonly Control _host;
		readonly Label _titleLabel;
		readonly List<Control> _hiddenControls = new List<Control>();
		bool _closed;

		private ControlOverlay(Control host, string title)
		{
			_host = host;
			DoubleBuffered = true;
			Dock = DockStyle.Fill;

			ApplicationTheme theme = ProgramApplicationContext.GetTheme();
			BackColor = theme.BackgroundColor;

			_titleLabel = new Label();
			_titleLabel.Text = title;
			_titleLabel.Dock = DockStyle.Top;
			_titleLabel.AutoSize = false;
			_titleLabel.Height = 36;
			_titleLabel.TextAlign = ContentAlignment.MiddleLeft;
			_titleLabel.Padding = new Padding(14, 0, 0, 0);
			_titleLabel.Font = new Font("Segoe UI", 12F, FontStyle.Bold, GraphicsUnit.Point);
			_titleLabel.ForeColor = theme.TextColor;
			Controls.Add(_titleLabel);
		}

		/// <summary>
		/// Shows an empty overlay over <paramref name="host"/> beneath a <paramref name="title"/> header, hiding the host's
		/// currently-visible children until the overlay is closed. Call <see cref="SetContent"/> to fill it. Content is added
		/// as a separate step so the caller can finish wiring it up (e.g. to a handle) before it's shown and runs its startup.
		/// </summary>
		public static ControlOverlay Show(Control host, string title)
		{
			ControlOverlay overlay = new ControlOverlay(host, title);

			// Capture the host's currently-visible children before adding the overlay, then hide them.
			foreach (Control child in host.Controls)
			{
				if (child.Visible)
				{
					overlay._hiddenControls.Add(child);
				}
			}
			foreach (Control child in overlay._hiddenControls)
			{
				child.Visible = false;
			}

			host.Controls.Add(overlay);
			overlay.BringToFront();

			return overlay;
		}

		/// <summary>Fills the overlay with its content, beneath the header.</summary>
		public void SetContent(Control content)
		{
			// Added after the overlay is in place and sized, so it docks/anchors/themes against the real size. The BringToFront
			// puts it first in the z-order, so it docks last - filling the space the Top-docked header leaves.
			content.Dock = DockStyle.Fill;
			Controls.Add(content);
			content.BringToFront();
		}

		/// <summary>Shows or hides the header. The Fill-docked content reflows automatically when it's shown/hidden.</summary>
		public void SetTitleVisible(bool visible)
		{
			_titleLabel.Visible = visible;
		}

		/// <summary>
		/// Restores the host's hidden controls and removes/disposes the overlay. Safe to call from within an event raised by
		/// the hosted content - the removal is deferred until the current message has unwound.
		/// </summary>
		public void Close()
		{
			if (_closed)
			{
				return;
			}
			_closed = true;

			// If the host is going away it will dispose us as one of its children, so just dispose here and don't touch it.
			if (_host.IsDisposed || _host.Disposing)
			{
				Dispose();
				return;
			}

			foreach (Control child in _hiddenControls)
			{
				if (!child.IsDisposed)
				{
					child.Visible = true;
				}
			}
			_hiddenControls.Clear();

			// Defer removal/disposal until the current event unwinds (Close is typically called from the content's own event).
			_host.BeginInvoke(new MethodInvoker(() =>
			{
				if (!_host.IsDisposed)
				{
					_host.Controls.Remove(this);
				}
				Dispose();
			}));
		}

		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				_titleLabel.Dispose();
			}
			base.Dispose(disposing);
		}
	}
}
