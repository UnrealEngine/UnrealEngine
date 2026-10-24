// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using EpicGames.UHT.Types;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse char32 or int
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="cppForm">Form of the integer</param>
public sealed class UhtVerseIntProperty(UhtVerseType outerType, UhtIntProperty.UhtIntCppForm cppForm) : UhtVerseProperty(outerType)
{
	/// <summary>
	/// Form of the integer
	/// </summary>
	public UhtIntProperty.UhtIntCppForm CppForm { get; } = cppForm;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"{(CppForm == UhtIntProperty.UhtIntCppForm.Utf32Char ? "verse::char32" : "int32")}", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtIntProperty intProperty && intProperty.CppForm == CppForm;

	/// <inheritdoc/>
	public override UhtProperty? CreateProperty(UhtType outer, string sourceName) => new UhtIntProperty(CreatePropertySettings(outer, sourceName), CppForm);
}
