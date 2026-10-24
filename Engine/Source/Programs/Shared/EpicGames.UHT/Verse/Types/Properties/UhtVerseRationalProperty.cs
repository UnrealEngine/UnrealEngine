// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;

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
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		return property is UhtStructProperty structProperty && structProperty.CppForm == UhtStructCppForm.Struct && structProperty.ScriptStruct == OuterType.Session.FVerseRational;
	}
}
