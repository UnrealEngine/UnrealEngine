// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Verse.Utils;

/// <summary>
/// Format property text into the destination
/// </summary>
/// <param name="Property">The type in question</param>
/// <param name="TextType">Type of text being formatted</param>
public record struct UhtVersePropertyTextFormattable(UhtVerseProperty? Property, UhtVersePropertyTextType TextType) : ISpanFormattable
{
	/// <inheritdoc/>
	public override readonly string ToString() => $"{this}";

	/// <inheritdoc/>
	public readonly string ToString(string? format, IFormatProvider? formatProvider) => $"{this}";

	/// <inheritdoc/>
	public readonly bool TryFormat(Span<char> destination, out int charsWritten, ReadOnlySpan<char> format, IFormatProvider? provider)
	{
		if (Property == null)
		{
			return TextType switch
			{
				UhtVersePropertyTextType.CppType => destination.TryWrite($"void", out charsWritten),
				_ => throw new NotImplementedException("Unexpected property text type"),
			};
		}

		switch (TextType)
		{
			case UhtVersePropertyTextType.MemberDecl:
				{
					string name = Property.SourceName;
					string? initializer = Property.GetDefaultMemberPropertyInitializer();
					UhtPropertyExportFlags verseExportFlags = Property.GetPropertyExportFlags();
					if (verseExportFlags.HasAnyFlags(UhtPropertyExportFlags.IsWrappedInRestValue))
					{
						string cppType = Property.CppType.ToString();
						if (verseExportFlags.HasAnyFlags(UhtPropertyExportFlags.TVal))
						{
							cppType = $"TVal<{cppType}>";
						}
						else if (verseExportFlags.HasAnyFlags(UhtPropertyExportFlags.TPtr))
						{
							cppType = $"TPtr<{cppType}>";
						}
						if (cppType.Contains(',', StringComparison.Ordinal))
						{
							cppType = $"({cppType})";
						}

						if (String.IsNullOrEmpty(initializer))
						{
							initializer = "{}";
						}
						else if (initializer.Contains(',', StringComparison.Ordinal))
						{
							initializer = $"({initializer})";
						}

						return destination.TryWrite($"UE_VERSE_FIELD({cppType}, {name}, {initializer})", out charsWritten);
					}
					else
					{
						initializer = initializer != null ? " " + initializer : initializer;
						if (verseExportFlags.HasAnyFlags(UhtPropertyExportFlags.TVal))
						{
							return destination.TryWrite($"TVal<{Property.CppType}> {name}{initializer}", out charsWritten);
						}
						if (verseExportFlags.HasAnyFlags(UhtPropertyExportFlags.TPtr))
						{
							return destination.TryWrite($"TPtr<{Property.CppType}> {name}{initializer}", out charsWritten);
						}
						return destination.TryWrite($"{Property.CppType} {name}{initializer}", out charsWritten);
					}
				}

			default:
				return Property.TryFormatText(TextType, destination, out charsWritten);
		}
	}
}

static class UhtVersePropertyFormattables
{
	extension(UhtVerseProperty property)
	{
		/// <summary>
		/// Format the CppType of the property
		/// </summary>
		public UhtVersePropertyTextFormattable CppType => new(property, UhtVersePropertyTextType.CppType);

		/// <summary>
		/// Format the CppType of the property
		/// </summary>
		public UhtVersePropertyTextFormattable MemberDecl => new(property, UhtVersePropertyTextType.MemberDecl);

		/// <summary>
		/// Return the source name as it should appear in the source code
		/// </summary>
		public string SourceName => property.OuterType.IsNative ? property.OuterType.Name : $"{UhtNames.VerseNotNativePrefix}{property.OuterType.Name}";
	}

	extension(UhtVersePropertyTextType textType)
	{

		/// <summary>
		/// Format the text type for the given property. Useful when the property can be null
		/// </summary>
		/// <param name="property">Property in question</param>
		public UhtVersePropertyTextFormattable Get(UhtVerseProperty? property) => new(property, textType);
	}
}
