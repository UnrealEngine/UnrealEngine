// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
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

	/// <summary>
	/// If true, this is a weak map
	/// </summary>
	public bool IsWeak { get; }

	/// <inheritdoc/>
	public override bool IsPassedByConstReference => true;

	/// <inheritdoc/>
	public override bool IsIncompleteType => base.IsIncompleteType || KeyProperty.IsIncompleteType;

	/// <inheritdoc/>
	public override IEnumerable<UhtVerseProperty> ChildProperties
	{
		get
		{
			yield return KeyProperty;
			yield return ValueProperty;
		}
	}

	/// <inheritdoc/>
	public override void BindToUEProperty(UhtProperty property)
	{
		if (property is UhtMapProperty mapProperty)
		{
			KeyProperty.BindToUEProperty(mapProperty.KeyProperty);
			ValueProperty.BindToUEProperty(mapProperty.ValueProperty);
		}
	}

	/// <summary>
	/// Construct a new instance of the given property
	/// </summary>
	/// <param name="outerType">Verse type containing the type expression the property was created from</param>
	/// <param name="keyProperty">Key</param>
	/// <param name="valueProperty">Value</param>
	/// <param name="isWeak">If true, this is a weak_map</param>
	public UhtVerseMapProperty(UhtVerseType outerType, UhtVerseProperty keyProperty, UhtVerseProperty valueProperty, bool isWeak) : base(outerType, valueProperty)
	{
		KeyProperty = keyProperty;
		KeyProperty.OuterProperty = this;
		IsWeak = isWeak;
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
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		if (IsWeak)
		{
			return builder
				.Append("weak_map(").AppendVerseTypeCode(KeyProperty, UhtVerseTypeSyntaxPrecedence.Min, qualified)
				.Append(", ").AppendVerseTypeCode(ValueProperty, UhtVerseTypeSyntaxPrecedence.Min, qualified).Append(')');
		}
		else
		{
			return builder
				.Append('[').AppendVerseTypeCode(KeyProperty, UhtVerseTypeSyntaxPrecedence.Min, qualified)
				.Append(']').AppendVerseTypeCode(ValueProperty, UhtVerseTypeSyntaxPrecedence.Call, qualified);
		}
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		return property is UhtMapProperty mapProperty && KeyProperty.IsExpectedProperty(mapProperty.KeyProperty) && ValueProperty.IsExpectedProperty(mapProperty.ValueProperty);
	}

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		UhtProperty? keyProperty = KeyProperty.CreateProperty(outer, sourceName, GetTemplateArgument(typeTokens, 0));
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName, GetTemplateArgument(typeTokens, 1));
		return keyProperty != null && valueProperty != null ? new UhtMapProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), keyProperty, valueProperty) : null;
	}
}
