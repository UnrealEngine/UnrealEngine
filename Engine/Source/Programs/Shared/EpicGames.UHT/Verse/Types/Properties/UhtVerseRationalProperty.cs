// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse rational
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
public sealed class UhtVerseRationalProperty(UhtVerseType outerType) : UhtVerseProperty(outerType)
{
	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"FVerseRational", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.Append("rational");
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		return property is UhtStructProperty structProperty && structProperty.CppForm == UhtStructCppForm.Struct && structProperty.ScriptStruct == OuterType.Session.FVerseRational;
	}

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		return new UhtStructProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), UhtStructCppForm.Struct, OuterType.Session.FVerseRational!);
	}
}
