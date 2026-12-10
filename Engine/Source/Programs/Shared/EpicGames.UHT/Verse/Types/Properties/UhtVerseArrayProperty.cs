// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse []t or generator(t)
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="valueProperty">Element</param>
/// <param name="isGenerator">If true, this is a generator</param>
public sealed class UhtVerseArrayProperty(UhtVerseType outerType, UhtVerseProperty valueProperty, bool isGenerator) : UhtVerseContainerBaseProperty(outerType, valueProperty)
{
	/// <summary>
	/// If true, this is a generator.  VNI represents generators as arrays.
	/// </summary>
	public bool IsGenerator { get; } = isGenerator;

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
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		if (IsGenerator)
		{
			return builder.Append("generator(").AppendVerseTypeCode(ValueProperty, UhtVerseTypeSyntaxPrecedence.Call, qualified).Append(')');
		}
		return builder.Append("[]").AppendVerseTypeCode(ValueProperty, UhtVerseTypeSyntaxPrecedence.Call, qualified);
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtArrayProperty arrayProperty && ValueProperty.IsExpectedProperty(arrayProperty.ValueProperty);

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		UhtProperty? valueProperty = ValueProperty.CreateProperty(outer, sourceName, GetTemplateArgument(typeTokens, 0));
		return valueProperty != null ? new UhtArrayProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), valueProperty) : null;
	}
}
