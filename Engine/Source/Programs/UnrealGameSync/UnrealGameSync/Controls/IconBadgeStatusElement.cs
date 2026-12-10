// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Drawing;
using System.Drawing.Drawing2D;

namespace UnrealGameSync;

/// <summary>
/// A badge that is an image, such as the icon of a program, which is already a rounded box: drawn a little taller than the text
/// of the line, scaled to the DPI
/// </summary>
/// <param name="image">The image, drawn scaled to the badge, so a larger image stays sharp at a high DPI</param>
class IconBadgeStatusElement(Image image) : StatusElement
{
	/// <summary>
	/// The size of the badge in logical pixels
	/// </summary>
	const int LogicalSize = 20;

	/// <summary>
	/// The space on the right of the badge, as <see cref="BadgeStatusElement"/> leaves, in logical pixels
	/// </summary>
	const int LogicalGap = 2;

	/// <inheritdoc/>
	public override Size Measure(Graphics graphics, StatusElementResources resources)
	{
		int size = (int)(LogicalSize * resources.DpiScale);
		return new Size(size + (int)(LogicalGap * resources.DpiScale), size);
	}

	/// <inheritdoc/>
	public override void Draw(Graphics graphics, StatusElementResources resources)
	{
		InterpolationMode previousMode = graphics.InterpolationMode;
		graphics.InterpolationMode = InterpolationMode.HighQualityBicubic;
		graphics.DrawImage(image, new Rectangle(Bounds.X, Bounds.Y, Bounds.Height, Bounds.Height));
		graphics.InterpolationMode = previousMode;
	}
}
