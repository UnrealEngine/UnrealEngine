// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse array
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="valueProperty">Element</param>
public sealed class UhtVerseArrayProperty(UhtVerseType outerType, UhtVerseProperty valueProperty) : UhtVerseContainerBaseProperty(outerType, valueProperty)
{
	/// <inheritdoc/>
	public override bool IsPassedByConstReference => true;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"TArray<{ValueProperty.CppType}>", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtArrayProperty arrayProperty && ValueProperty.IsExpectedProperty(arrayProperty.ValueProperty);

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName);
		return valueProperty != null ? new UhtArrayProperty(CreatePropertySettings(outer, sourceName), valueProperty) : null;
	}
}
