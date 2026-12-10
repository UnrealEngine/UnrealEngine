// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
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
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.Append('?').AppendVerseTypeCode(ValueProperty, UhtVerseTypeSyntaxPrecedence.Call, qualified);
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtOptionalProperty optionalProperty && ValueProperty.IsExpectedProperty(optionalProperty.ValueProperty);

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName, GetTemplateArgument(typeTokens, 0));
		return valueProperty != null ? new UhtOptionalProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), valueProperty) : null;
	}
}
