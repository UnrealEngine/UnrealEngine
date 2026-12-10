// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace UnrealGameSync
{
	/// <summary>
	/// Keeps custom tab labels short so tabs stay narrow. A cut label ends in "..." and the full name goes to the tooltip.
	/// </summary>
	public static class TabNameLabel
	{
		/// <summary>
		/// The longest label shown before the name is cut.
		/// </summary>
		public const int MaxLength = 25;

		/// <param name="name">The full tab name.</param>
		/// <param name="toolTip">The full name when the label is cut, otherwise null.</param>
		/// <returns>The label to show on the tab.</returns>
		public static string Shorten(string name, out string? toolTip)
		{
			if (name.Length > MaxLength)
			{
				toolTip = name;
				// Do not split a character stored as a surrogate pair, such as an emoji, at the cut.
				int length = Char.IsHighSurrogate(name[MaxLength - 1]) ? MaxLength - 1 : MaxLength;
				return name.Substring(0, length) + "...";
			}
			toolTip = null;
			return name;
		}
	}
}
