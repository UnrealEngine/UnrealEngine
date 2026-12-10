// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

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
			UhtVersePropertyTextType.CppType => destination.TryWrite($"{Enum.UEFieldFullyQualifiedSourceName}", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.AppendVerseNominalType(Enum, qualified);
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		return property is UhtEnumProperty enumProperty && Enum.UEFieldType != null && enumProperty.Enum == Enum.UEFieldType;
	}

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		return Enum.UEFieldType is UhtEnum enumObj ? new UhtEnumProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), enumObj) : null;
	}
}
