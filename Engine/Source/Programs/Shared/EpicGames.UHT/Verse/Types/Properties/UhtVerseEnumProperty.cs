// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse enum
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="enumObj">Referenced enumeration</param>
public sealed class UhtVerseEnumProperty(UhtVerseType outerType, UhtVerseEnum enumObj) : UhtVerseProperty(outerType)
{
	/// <summary>
	/// Referenced enumeration
	/// </summary>
	public UhtVerseEnum Enum { get; } = enumObj;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"{Enum.UEFieldSourceName}", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		return property is UhtEnumProperty enumProperty && Enum.UEFieldType != null && enumProperty.Enum == Enum.UEFieldType;
	}

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		return Enum.UEFieldType is UhtEnum enumObj ? new UhtEnumProperty(CreatePropertySettings(outer, sourceName), enumObj) : null;
	}
}
