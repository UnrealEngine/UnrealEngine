// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.ComponentModel;
using System.Drawing;
using System.Windows.Forms;

namespace UnrealGameSync.Controls;

/// <summary>
/// How a category row is drawn, one style per reason a row is not a plain toggle.
/// </summary>
public enum CategoryRowStyle
{
	/// <summary>Regular row, drawn by the stock CheckedListBox.</summary>
	Plain,
	/// <summary>Bold: the row differs from the value it would inherit (a workspace override).</summary>
	Emphasized,
	/// <summary>Dimmed italic: the applied preset owns the row and must change before it can be edited.</summary>
	PresetLocked,
	/// <summary>Dimmed text with the half-checked glyph: another checked row turns it on through Requires.</summary>
	RequiredOn,
	/// <summary>Dimmed: a checked row it conflicts with blocks it.</summary>
	ConflictLocked,
}

/// <summary>
/// CheckedListBox that draws rows in the style the owner reports for them.
/// A style that only changes the colour is handed to the base class as the row's fore colour, which keeps the base
/// class's own glyph and text layout. CheckedListBox ignores the font handed to OnDrawItem and always uses the control
/// font, so bold and italic still have to repaint the text over the base drawing, and a locked row's glyph is faded.
/// Plain rows keep the base drawing.
/// </summary>
public class LockableCheckedListBox : CheckedListBox
{
	/// <summary>Alpha of the background wash painted over a locked row's glyph.</summary>
	private const int LockedGlyphFadeAlpha = 150;

	/// <summary>
	/// Logical (96 dpi) metrics of the base class's row layout, mirrored for the repaint below.
	/// </summary>
	private const int GlyphLogical = 13;
	private const int TextInsetLogical = 4;
	private const int GlyphFadeTrailLogical = 3;
	private const int TextBackfillLogical = 2;

	private Font? _italicFont;
	private Font? _boldFont;

	/// <summary>
	/// Returns the style to draw an item with.
	/// Null means every row is plain.
	/// </summary>
	[Browsable(false)]
	[DesignerSerializationVisibility(DesignerSerializationVisibility.Hidden)]
	public Func<object, CategoryRowStyle>? GetItemStyle { get; set; }

	protected override void OnDrawItem(DrawItemEventArgs e)
	{
		if (e.Index < 0 || e.Index >= Items.Count)
		{
			base.OnDrawItem(e);
			return;
		}

		object item = Items[e.Index];
		CategoryRowStyle style = GetItemStyle?.Invoke(item) ?? CategoryRowStyle.Plain;
		bool selected = (e.State & DrawItemState.Selected) != 0;
		
		// Every row the user cannot toggle reads as locked: dimmed text, and a dimmed glyph where the row is repainted.
		bool dimmed = style == CategoryRowStyle.PresetLocked || style == CategoryRowStyle.ConflictLocked || style == CategoryRowStyle.RequiredOn;
		Color foreColor = (dimmed && !selected) ? ProgramApplicationContext.GetTheme().DimmedText : e.ForeColor;
		bool restyled = style == CategoryRowStyle.Emphasized || style == CategoryRowStyle.PresetLocked;

		Font baseFont = e.Font ?? Font;
#pragma warning disable CA2000 // The styled fonts are cached in fields and disposed with the control; the event args borrow e.Graphics.
		if (!restyled)
		{
			base.OnDrawItem(new DrawItemEventArgs(e.Graphics, baseFont, e.Bounds, e.Index, e.State, foreColor, e.BackColor));
			return;
		}

		Font font = style == CategoryRowStyle.Emphasized
			? GetStyledFont(ref _boldFont, baseFont, FontStyle.Bold)
			: GetStyledFont(ref _italicFont, baseFont, FontStyle.Italic);

		// The base class draws the glyph the way the theme wants it, unlike CheckBoxRenderer, which paints the light
		// system glyph. Let it draw the whole row without the focus rectangle, then repaint the text part in the
		// styled font, mirroring its layout in device units.
		base.OnDrawItem(new DrawItemEventArgs(e.Graphics, baseFont, e.Bounds, e.Index, e.State & ~DrawItemState.Focus, e.ForeColor, e.BackColor));
#pragma warning restore CA2000
		int glyphWidth = LogicalToDeviceUnits(GlyphLogical);
		if (dimmed && !selected)
		{
			// Fade the glyph the base class just drew, whatever theme drew it, so it matches the dimmed text.
			using (SolidBrush fade = new SolidBrush(Color.FromArgb(LockedGlyphFadeAlpha, e.BackColor)))
			{
				e.Graphics.FillRectangle(fade, new Rectangle(e.Bounds.X, e.Bounds.Y, glyphWidth + LogicalToDeviceUnits(GlyphFadeTrailLogical), e.Bounds.Height));
			}
		}
		int textLeft = e.Bounds.X + glyphWidth + LogicalToDeviceUnits(TextInsetLogical);
		int backfill = LogicalToDeviceUnits(TextBackfillLogical);
		Rectangle textBounds = new Rectangle(textLeft - backfill, e.Bounds.Y, Math.Max(0, e.Bounds.Right - textLeft + backfill), e.Bounds.Height);
		using (SolidBrush background = new SolidBrush(e.BackColor))
		{
			e.Graphics.FillRectangle(background, textBounds);
		}
		TextRenderer.DrawText(e.Graphics, GetItemText(item), font, new Rectangle(textLeft, e.Bounds.Y, Math.Max(0, e.Bounds.Right - textLeft), e.Bounds.Height), foreColor, TextFormatFlags.Left | TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine | TextFormatFlags.EndEllipsis);

		if ((e.State & DrawItemState.Focus) != 0)
		{
			e.DrawFocusRectangle();
		}
	}

	private static Font GetStyledFont(ref Font? cached, Font baseFont, FontStyle style)
	{
		if (cached == null || !cached.FontFamily.Equals(baseFont.FontFamily) || Math.Abs(cached.Size - baseFont.Size) > 0.01f)
		{
			cached?.Dispose();
			cached = new Font(baseFont, style);
		}
		return cached;
	}

	protected override void Dispose(bool disposing)
	{
		if (disposing)
		{
			_italicFont?.Dispose();
			_italicFont = null;
			_boldFont?.Dispose();
			_boldFont = null;
		}
		base.Dispose(disposing);
	}
}

/// <summary>
/// Label drawn in the theme's dimmed text colour, kept dimmed when the theme manager restyles the form (a plain Label
/// would be reset to the regular text colour).
/// </summary>
public class DimmedLabel : Label, ICustomThemeHandler
{
	public void ApplyTheme(ApplicationThemeManager themeManager)
	{
		BackColor = themeManager.Theme.BackgroundColor;
		ForeColor = themeManager.Theme.DimmedText;
	}
}
