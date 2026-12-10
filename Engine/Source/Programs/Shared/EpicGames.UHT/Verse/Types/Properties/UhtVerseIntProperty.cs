// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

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
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.Append(CppForm == UhtIntProperty.UhtIntCppForm.Utf32Char ? "char32" : "int");
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtIntProperty intProperty && intProperty.CppForm == CppForm;

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens) => 
		new UhtIntProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), CppForm);
}
