// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse char
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="cppForm">Form of the byte</param>
public sealed class UhtVerseByteProperty(UhtVerseType outerType, UhtByteCppForm cppForm) : UhtVerseProperty(outerType)
{
	/// <summary>
	/// Form of the byte
	/// </summary>
	public UhtByteCppForm CppForm { get; } = cppForm;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"{(CppForm == UhtByteCppForm.Utf8Char ? "verse::char8" : "uint8")}", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.Append("char");
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtByteProperty byteProperty && byteProperty.CppForm == CppForm && byteProperty.Enum == null;

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens) => 
		new UhtByteProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), CppForm, null);
}
