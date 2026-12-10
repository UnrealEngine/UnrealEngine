// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// A package's identicon avatar — initials over one of the <c>UcAvatarPalette{0..PaletteSize-1}</c> brushes,
/// derived deterministically from the identifier (FNV-1a hash → palette index). The identity-defining logic shared
/// by the catalog row avatar and the journey detail; a view renders it via <see cref="AvatarPaletteConverter"/> and
/// the palette brushes (binding <see cref="PaletteIndex"/> + <see cref="Initials"/>).
/// </summary>
readonly record struct PackageAvatar(string Initials, int PaletteIndex)
{
	// Palette size; the identifier's stable hash selects one of the UcAvatarPalette{0..PaletteSize-1} brushes.
	const int PaletteSize = 8;

	/// <summary>Builds the avatar for a package identifier — initials + a stable palette index.</summary>
	public static PackageAvatar For(string identifier)
		=> new PackageAvatar(ComputeInitials(identifier), StableHash(identifier) % PaletteSize);

	// FNV-1a over the identifier — deterministic across runs (unlike string.GetHashCode), so an avatar keeps its color.
	static int StableHash(string value)
	{
		uint hash = 2166136261;
		foreach (char c in value)
		{
			hash ^= c;
			hash *= 16777619;
		}
		return (int)(hash & 0x7FFFFFFF);
	}

	static string ComputeInitials(string identifier)
	{
		string[] parts = (identifier ?? "").Split(new[] { '-', '_', '.', '~', ' ' }, StringSplitOptions.RemoveEmptyEntries);
		if (parts.Length >= 2)
		{
			return $"{char.ToUpperInvariant(parts[0][0])}{char.ToUpperInvariant(parts[1][0])}";
		}
		if (parts.Length == 1)
		{
			string seg = parts[0];
			return (seg.Length >= 2 ? seg.Substring(0, 2) : seg).ToUpperInvariant();
		}
		return "?";
	}
}
