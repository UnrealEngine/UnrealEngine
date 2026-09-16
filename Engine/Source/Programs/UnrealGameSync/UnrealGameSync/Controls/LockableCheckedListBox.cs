// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.ComponentModel;
using System.Drawing;
using System.Windows.Forms;
using System.Windows.Forms.VisualStyles;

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
	/// <summary>Dimmed strikethrough: a checked row it conflicts with blocks it.</summary>
	ConflictLocked,
}

/// <summary>
/// CheckedListBox that draws rows in the style the owner reports for them.
/// CheckedListBox ignores the font handed to OnDrawItem and always uses the control font, so for styled rows the base class
/// draws the row with the theme's glyph, the text is repainted here in the styled font, and locked rows get a faded glyph.
/// Plain rows keep the base drawing.
/// </summary>
public class LockableCheckedListBox : CheckedListBox
{
	/// <summary>Alpha of the background wash painted over a locked row's glyph.</summary>
	private const int LockedGlyphFadeAlpha = 150;

	private Font? _italicFont;
	private Font? _boldFont;
	private Font? _strikeoutFont;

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
		// Half-checked rows are drawn here too even when reported plain, so the mixed glyph matches the other custom rows.
		if (style == CategoryRowStyle.Plain && GetItemCheckState(e.Index) != CheckState.Indeterminate)
		{
			base.OnDrawItem(e);
			return;
		}

		Font baseFont = e.Font ?? Font;
#pragma warning disable CA2000 // The styled fonts are cached in fields and disposed with the control; the event args borrow e.Graphics.
		Font font = style switch
		{
			CategoryRowStyle.Emphasized => GetStyledFont(ref _boldFont, baseFont, FontStyle.Bold),
			CategoryRowStyle.PresetLocked => GetStyledFont(ref _italicFont, baseFont, FontStyle.Italic),
			CategoryRowStyle.ConflictLocked => GetStyledFont(ref _strikeoutFont, baseFont, FontStyle.Strikeout),
			_ => baseFont,
		};
		bool selected = (e.State & DrawItemState.Selected) != 0;
		// Every row the user cannot toggle reads as locked: dimmed text and a dimmed glyph.
		// The reason keeps its own cue on top (italic = preset, strikethrough = conflict, mixed glyph = on through another row).
		bool dimmed = style == CategoryRowStyle.PresetLocked || style == CategoryRowStyle.ConflictLocked || style == CategoryRowStyle.RequiredOn;
		Color foreColor = (dimmed && !selected) ? ProgramApplicationContext.GetTheme().DimmedText : e.ForeColor;

		// The base class draws the glyph the way the theme wants it, unlike CheckBoxRenderer, which paints the light system glyph.
		// Let it draw the whole row without the focus rectangle, then repaint the text part.
		base.OnDrawItem(new DrawItemEventArgs(e.Graphics, baseFont, e.Bounds, e.Index, e.State & ~DrawItemState.Focus, e.ForeColor, e.BackColor));
#pragma warning restore CA2000
		int glyphWidth = CheckBoxRenderer.GetGlyphSize(e.Graphics, CheckBoxState.UncheckedNormal).Width;
		if (dimmed && !selected)
		{
			// Fade the glyph the base class just drew, whatever theme drew it, so it matches the dimmed text.
			using (SolidBrush fade = new SolidBrush(Color.FromArgb(LockedGlyphFadeAlpha, e.BackColor)))
			{
				e.Graphics.FillRectangle(fade, new Rectangle(e.Bounds.X, e.Bounds.Y, glyphWidth + 3, e.Bounds.Height));
			}
		}
		int textLeft = e.Bounds.X + 1 + glyphWidth + 3;
		Rectangle textBounds = new Rectangle(textLeft - 2, e.Bounds.Y, Math.Max(0, e.Bounds.Right - textLeft + 2), e.Bounds.Height);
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
			_strikeoutFont?.Dispose();
			_strikeoutFont = null;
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
