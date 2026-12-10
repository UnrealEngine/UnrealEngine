// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.ComponentModel;
using System.Drawing;
using System.Windows.Forms;

namespace UnrealGameSync
{
	public class LogSplitContainer : SplitContainer, ICustomThemeHandler
	{
		const int WmSetcursor = 0x0020;

		bool _hoverOverClose;
		bool _mouseDownOverClose;
		// Where the current press started. Unlike _mouseDownOverClose, which drives painting, it isn't cleared when the
		// pointer leaves the control mid-press.
		bool _pressStartedOnButton;
		bool _logVisible = true;
		bool _splitterMoved = false;
		bool _changingLogVisibility = false;
		bool _restoringLogHeight = false;

		const int CaptionPadding = 4;

		int _logHeight = 200;

		// Set when a caller has asked for a specific log height but the control isn't laid out yet. Applied on the
		// next layout that gives us a usable size.
		int? _pendingLogHeight;

		// While the splitter is being repositioned by us rather than the user, _logHeight must not be recomputed
		// from SplitterDistance - doing so would immediately overwrite the value we're trying to apply.
		private bool TrackingLogHeight => _logVisible && !_changingLogVisibility && !_restoringLogHeight;

		/// <summary>
		/// Height of the log panel, in pixels. Assigning this while the log is hidden - or before the control has
		/// been sized - defers the change until the log is next shown at a usable size.
		/// </summary>
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public int LogHeight
		{
			get => _logHeight;
			set
			{
				_pendingLogHeight = value;
				ApplyPendingLogHeight();
			}
		}

		/// <summary>
		/// Applies a pending log height once the control is large enough for it to mean anything. Returns true if the
		/// splitter was repositioned, in which case the caller must not recompute <see cref="_logHeight"/> from it.
		/// </summary>
		private bool ApplyPendingLogHeight()
		{
			if (_pendingLogHeight == null || !_logVisible)
			{
				return false;
			}

			int maxLogHeight = Height - SplitterWidth - Panel1MinSize;
			if (maxLogHeight < Panel2MinSize)
			{
				// Not laid out yet, or too small to honour the request. Leave it pending and try again next layout.
				return false;
			}

			int logHeight = Math.Clamp(_pendingLogHeight.Value, Panel2MinSize, maxLogHeight);

			// Only treat the request as satisfied once it could be honoured in full. WorkspaceControl assigns
			// LogHeight from its constructor, before the tab is docked, while this control still has its designer
			// size - clamping against that and clearing the request there would permanently shrink a height the real
			// window has room for. Leaving it pending lets a later layout at the true size restore it exactly.
			if (logHeight == _pendingLogHeight.Value)
			{
				_pendingLogHeight = null;
			}

			_restoringLogHeight = true;
			SplitterDistance = Height - logHeight - SplitterWidth;
			_restoringLogHeight = false;

			_logHeight = logHeight;
			return true;
		}

		Color _textColor = SystemColors.ControlText;
		Color _borderColor = SystemColors.ControlDark;
		Color _activeCaption = SystemColors.ActiveCaption;
		Color _inactiveCaption = SystemColors.InactiveCaption;
		Color _inactiveCaptionText = SystemColors.InactiveCaptionText;
		readonly InvertibleImage _logIcon = new InvertibleImage(Properties.Resources.Log, false);

		public event Action<bool>? OnVisibilityChanged;

		/// <summary>
		/// Raised once the user finishes dragging the splitter, with the resulting log height. Deliberately not
		/// raised for every intermediate position, so handlers can persist the value without throttling.
		/// </summary>
		public event Action<int>? OnLogHeightChanged;

		/// <summary>
		/// Menu shown when the button at the right of the caption is clicked. Without one, that button toggles the log
		/// like the rest of the caption.
		/// </summary>
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public ContextMenuStrip? CaptionMenu { get; set; }

		/// <summary>
		/// Whether clicking the caption shows and hides the log. Turning it off stops the log being collapsed by
		/// accident; it can still be resized by dragging.
		/// </summary>
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public bool AllowCaptionToggle { get; set; } = true;

		[Browsable(true)]
		[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
		public string Caption
		{
			get;
			set => field = value ?? string.Empty;
		}

		public LogSplitContainer()
		{
			DoubleBuffered = true;

			Caption = "Log";
			Orientation = System.Windows.Forms.Orientation.Horizontal;

			// Keep the log at a fixed height when the window resizes, so the build list takes the extra space. The
			// default (FixedPanel.None) scales both panels proportionally, which silently rescaled a restored log
			// height moments after it was applied - and the rescaled value was then what got saved.
			FixedPanel = FixedPanel.Panel2;

			SplitterMoved += OnSplitterMoved;
		}

		Font? _captionFont;
		int _captionFontDpi;
		(string Name, float Size, FontStyle Style) _captionSystemFont;

		/// <summary>
		/// System fonts are sized for the system DPI (the primary monitor's scale), so scale the caption font to the monitor this control is on.
		/// </summary>
		protected Font CaptionFont
		{
			get
			{
				// Each SystemFonts property returns a new Font that belongs to the caller, so this one is disposed here. Compare it with the one
				// the cached font was made from, in case the user changes the system font.
				using Font systemFont = SystemFonts.IconTitleFont!;
				(string Name, float Size, FontStyle Style) systemFontKey = (systemFont.Name, systemFont.SizeInPoints, systemFont.Style);
				if (_captionFont == null || _captionFontDpi != DeviceDpi || _captionSystemFont != systemFontKey)
				{
					_captionFont?.Dispose();
					using Graphics screenGraphics = Graphics.FromHwnd(IntPtr.Zero);
					_captionFont = new Font(systemFont.FontFamily, systemFont.SizeInPoints * DeviceDpi / screenGraphics.DpiY, systemFont.Style);
					_captionFontDpi = DeviceDpi;
					_captionSystemFont = systemFontKey;
				}
				return _captionFont;
			}
		}

		protected override void Dispose(bool disposing)
		{
			base.Dispose(disposing);

			if (disposing)
			{
				_logIcon.Dispose();
				_captionFont?.Dispose();
				_captionFont = null;
			}
		}

		protected override void OnCreateControl()
		{
			base.OnCreateControl();

			UpdateMetrics();
		}

		protected override void OnKeyUp(KeyEventArgs e)
		{
			// Base implementation directly repaints the splitter control in response to this message, which bypasses our custom paint handler. Invalidate the window to get it drawn again.
			SuspendLayout();
			base.OnKeyUp(e);
			ResumeLayout();
			Invalidate();

			// SplitContainer also moves the splitter with the arrow keys. That updates _logHeight through
			// SplitterMoved but used to persist nothing, since only the mouse path raised this - so a
			// keyboard-adjusted log was forgotten on exit. Mirrors OnMouseUp, including dropping any pending
			// restore now that the user has chosen a height themselves.
			if (_logVisible && IsSplitterNudgeKey(e.KeyCode))
			{
				_pendingLogHeight = null;
				OnLogHeightChanged?.Invoke(_logHeight);
			}
		}

		/// <summary>
		/// The keys SplitContainer uses to nudge the splitter. All four are accepted rather than just the pair
		/// matching the current orientation, so this keeps working if the splitter is ever turned round.
		/// </summary>
		private static bool IsSplitterNudgeKey(Keys keyCode)
		{
			return keyCode == Keys.Up || keyCode == Keys.Down || keyCode == Keys.Left || keyCode == Keys.Right;
		}

		private void OnSplitterMoved(object? obj, EventArgs args)
		{
			_splitterMoved = true;

			UpdateLogHeightFromSplitter();

			Invalidate();
		}

		/// <summary>
		/// Records the log height implied by the current splitter position. Layout runs before the control has a
		/// usable size, which would otherwise record a meaningless height - and zero doubles as "never set" once
		/// persisted, so a bad value doesn't just resize the log, it silently discards the saved one.
		/// </summary>
		private void UpdateLogHeightFromSplitter()
		{
			if (!TrackingLogHeight)
			{
				return;
			}

			int logHeight = Height - (SplitterDistance + SplitterWidth);
			if (logHeight >= Panel2MinSize)
			{
				_logHeight = logHeight;
			}
		}

		public void SetLogVisibility(bool visible)
		{
			if (visible != _logVisible)
			{
				SuspendLayout();

				_logVisible = visible;
				_changingLogVisibility = true;
				UpdateMetrics();
				if (_logVisible)
				{
					SplitterDistance = Math.Max(Height - _logHeight - SplitterWidth, Panel1MinSize);
				}
				else
				{
					SplitterDistance = Height - SplitterWidth;
				}

				_changingLogVisibility = false;

				ResumeLayout();

				if (OnVisibilityChanged != null)
				{
					OnVisibilityChanged(visible);
				}
			}
		}

		private void UpdateMetrics()
		{
			if (_logVisible)
			{
				IsSplitterFixed = false;
				SplitterWidth = CaptionFont.Height + (CaptionPadding * 2) + 4;
				Panel2MinSize = 50;
				Panel2.Show();
			}
			else
			{
				IsSplitterFixed = true;
				Panel2MinSize = 0;
				SplitterWidth = CaptionFont.Height + CaptionPadding + 4;
				Panel2.Hide();
			}
		}

		protected override void OnSizeChanged(EventArgs e)
		{
			base.OnSizeChanged(e);

			// Check it's not minimized; if our minimum size is not being respected, we can't resize properly
			if (Height >= SplitterWidth)
			{
				UpdateMetrics();

				if (!_logVisible)
				{
					SplitterDistance = Height - SplitterWidth;
				}
			}
		}

		protected override void OnLayout(LayoutEventArgs e)
		{
			base.OnLayout(e);

			if (ApplyPendingLogHeight())
			{
				return;
			}

			UpdateLogHeightFromSplitter();
		}

		public bool IsLogVisible()
		{
			return _logVisible;
		}

		protected override void OnFontChanged(EventArgs e)
		{
			base.OnFontChanged(e);

			UpdateMetrics();
		}

		// The caption font follows this control's DPI, so the splitter has to be resized for it even when the control's size stays the same
		protected override void OnDpiChangedAfterParent(EventArgs e)
		{
			base.OnDpiChangedAfterParent(e);

			if (Height >= SplitterWidth)
			{
				UpdateMetrics();

				if (!_logVisible)
				{
					SplitterDistance = Height - SplitterWidth;
				}
			}
		}

		protected override void OnMouseMove(MouseEventArgs e)
		{
			base.OnMouseMove(e);

			bool newHoverOverClose = CloseButtonRectangle.Contains(e.Location);
			if (_hoverOverClose != newHoverOverClose)
			{
				_hoverOverClose = newHoverOverClose;
				Invalidate();
			}
		}

		protected override void OnMouseLeave(EventArgs e)
		{
			base.OnMouseLeave(e);

			if (_hoverOverClose)
			{
				_hoverOverClose = false;
				_mouseDownOverClose = false;
				Invalidate();
			}
		}

		protected override void OnMouseDown(MouseEventArgs e)
		{
			_splitterMoved = false;
			_pressStartedOnButton = CloseButtonRectangle.Contains(e.Location);

			if (_pressStartedOnButton)
			{
				_mouseDownOverClose = _hoverOverClose;
			}
			else
			{
				base.OnMouseDown(e);
			}
		}

		protected override void OnMouseUp(MouseEventArgs e)
		{
			bool pressStartedOnButton = _pressStartedOnButton;
			bool releasedOnButton = CloseButtonRectangle.Contains(e.Location);
			_pressStartedOnButton = false;
			_mouseDownOverClose = false;

			base.OnMouseUp(e);

			if (e.Button.HasFlag(MouseButtons.Left))
			{
				if (CaptionMenu != null && pressStartedOnButton)
				{
					// A press that starts on the button belongs to the button, as with any button: releasing elsewhere
					// cancels it, rather than counting as a click on the caption and collapsing the log.
					if (releasedOnButton)
					{
						// Right-aligned under the button, so the menu opens towards the log rather than off-screen.
						Rectangle button = CloseButtonRectangle;
						CaptionMenu.Show(this, new Point(button.Right, button.Bottom), ToolStripDropDownDirection.BelowLeft);
						ProgramApplicationContext.GetThemeManager()?.ApplyThemeRecursively(CaptionMenu);
					}
				}
				else if (!_splitterMoved)
				{
					if (AllowCaptionToggle)
					{
						SetLogVisibility(!IsLogVisible());
					}
				}
				else if (_logVisible)
				{
					// The user has now chosen a height, so abandon any restore still waiting to be applied -
					// otherwise a request that never fit would keep reasserting itself over the drag.
					_pendingLogHeight = null;

					OnLogHeightChanged?.Invoke(_logHeight);
				}
			}
		}

		protected override bool ShowFocusCues => false;

		protected override void OnResize(EventArgs e)
		{
			base.OnResize(e);

			Invalidate(false);
		}

		protected override void OnPaintBackground(PaintEventArgs e)
		{
		}

		protected override void OnPaint(PaintEventArgs e)
		{
			base.OnPaint(e);

			int captionMinY = SplitterDistance + CaptionPadding;
			int captionMaxY = SplitterDistance + SplitterWidth;
			int buttonSize = SplitterWidth - CaptionPadding - 2 - 4;
			if (IsLogVisible())
			{
				captionMaxY -= CaptionPadding;
				buttonSize -= CaptionPadding;
			}

			using (Pen captionBorderPen = new Pen(_borderColor, 1.0f))
			{
				e.Graphics.DrawRectangle(captionBorderPen, 0, captionMinY, ClientRectangle.Width - 1, captionMaxY - captionMinY - 1);
			}

			using (Brush backgroundBrush = new SolidBrush(BackColor))
			{
				e.Graphics.FillRectangle(backgroundBrush, 0, 0, ClientRectangle.Width, captionMinY);
				e.Graphics.FillRectangle(backgroundBrush, 0, captionMaxY, ClientRectangle.Width, Height - captionMaxY);
				e.Graphics.FillRectangle(backgroundBrush, 1, captionMinY + 1, ClientRectangle.Width - 2, captionMaxY - captionMinY - 2);
			}

			int crossX = ClientRectangle.Right - (buttonSize / 2) - 4;
			int crossY = (captionMinY + captionMaxY) / 2;
			if (_hoverOverClose)
			{
				using (Brush activeCaptionBrush = new SolidBrush(_activeCaption))
				{
					e.Graphics.FillRectangle(activeCaptionBrush, crossX - buttonSize / 2, crossY - buttonSize / 2, buttonSize, buttonSize);
				}
			}
			else if (_mouseDownOverClose)
			{
				using (Brush inactiveCaptionBrush = new SolidBrush(_inactiveCaption))
				{
					e.Graphics.FillRectangle(inactiveCaptionBrush, crossX - buttonSize / 2, crossY - buttonSize / 2, buttonSize - 2,buttonSize - 2);
				}
			}
			if (_hoverOverClose || _mouseDownOverClose)
			{
				using (Pen borderPen = new Pen(_inactiveCaptionText, 1.0f))
				{
					e.Graphics.DrawRectangle(borderPen, crossX - buttonSize / 2, crossY - buttonSize / 2, buttonSize, buttonSize);
				}
			}

			if (SplitterDistance >= Height - SplitterWidth)
			{
				e.Graphics.DrawImage(_logIcon.ResolveImage() ?? Properties.Resources.Log, new Rectangle(crossX - (buttonSize / 2) - 1, crossY - (buttonSize / 2) - 1, buttonSize + 2, buttonSize + 2), new Rectangle(16, 0, 16, 16), GraphicsUnit.Pixel);
			}
			else
			{
				e.Graphics.DrawImage(_logIcon.ResolveImage() ?? Properties.Resources.Log, new Rectangle(crossX - (buttonSize / 2) - 1, crossY - (buttonSize / 2) - 1, buttonSize + 2, buttonSize + 2), new Rectangle(0, 0, 16, 16), GraphicsUnit.Pixel);
			}

			TextRenderer.DrawText(e.Graphics, Caption, CaptionFont, new Rectangle(2, captionMinY, ClientRectangle.Width - 20, captionMaxY - captionMinY), _textColor, TextFormatFlags.Left | TextFormatFlags.VerticalCenter);
		}

		protected override void WndProc(ref Message message)
		{
			base.WndProc(ref message);

			switch (message.Msg)
			{
				case WmSetcursor:
					if (RectangleToScreen(CloseButtonRectangle).Contains(Cursor.Position))
					{
						Cursor.Current = Cursors.Default;
						message.Result = new IntPtr(1);
					}
					return;
			}
		}

		public void ApplyTheme(ApplicationThemeManager themeManager)
		{
			themeManager.DefaultApplyThemeToControl(this);

			BackColor = themeManager.Theme.InputBackgroundColor;
			ForeColor = themeManager.Theme.TextColor;

			_textColor = themeManager.Theme.TextColor;
			_borderColor = themeManager.Theme.InputBorderColor;
			_activeCaption = themeManager.Theme.ActiveCaption;
			_inactiveCaption = themeManager.Theme.InactiveCaption;
			_inactiveCaptionText = themeManager.Theme.InactiveCaptionText;
		}

		// A square as tall as the caption. SplitterWidth follows the caption font, as the drawn button does, so the
		// clickable area grows with display scaling instead of staying a fixed 20px that the button outgrows.
		Rectangle CloseButtonRectangle => new Rectangle(ClientRectangle.Right - SplitterWidth, SplitterDistance, SplitterWidth, SplitterWidth);
	}
}
