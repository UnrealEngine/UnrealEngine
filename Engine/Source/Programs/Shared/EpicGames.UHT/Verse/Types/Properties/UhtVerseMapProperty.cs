// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse [k]v or weak_map(k, v)
/// </summary>
public sealed class UhtVerseMapProperty : UhtVerseContainerBaseProperty
{
	/// <summary>
	/// Key property
	/// </summary>
	public UhtVerseProperty KeyProperty { get; }

	/// <inheritdoc/>
	public override bool IsPassedByConstReference => true;

	/// <inheritdoc/>
	public override bool IsIncompleteType => base.IsIncompleteType || KeyProperty.IsIncompleteType;

	/// <summary>
	/// Construct a new instance of the given property
	/// </summary>
	/// <param name="outerType">Verse type containing the type expression the property was created from</param>
	/// <param name="keyProperty">Key</param>
	/// <param name="valueProperty">Value</param>
	public UhtVerseMapProperty(UhtVerseType outerType, UhtVerseProperty keyProperty, UhtVerseProperty valueProperty) : base(outerType, valueProperty)
	{
		KeyProperty = keyProperty;
		KeyProperty.OuterProperty = this;
	}

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"TMap<{KeyProperty.CppType}, {ValueProperty.CppType}>", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		return property is UhtMapProperty mapProperty && KeyProperty.IsExpectedProperty(mapProperty.KeyProperty) && ValueProperty.IsExpectedProperty(mapProperty.ValueProperty);
	}

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName)
	{
		UhtProperty? keyProperty = KeyProperty.CreateProperty(outer, sourceName);
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName);
		return keyProperty != null && valueProperty != null ? new UhtMapProperty(CreatePropertySettings(outer, sourceName), keyProperty, valueProperty) : null;
	}
}
