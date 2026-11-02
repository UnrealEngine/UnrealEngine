// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse ?t
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="valueProperty">Optional value</param>
public sealed class UhtVerseOptionalProperty(UhtVerseType outerType, UhtVerseProperty valueProperty) : UhtVerseContainerBaseProperty(outerType, valueProperty)
{
	/// <inheritdoc/>
	public override bool IsPassedByConstReference => true;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"TOptional<{ValueProperty.CppType}>", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtOptionalProperty optionalProperty && ValueProperty.IsExpectedProperty(optionalProperty.ValueProperty);

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName);
		return valueProperty != null ? new UhtOptionalProperty(CreatePropertySettings(outer, sourceName), valueProperty) : null;
	}
}
