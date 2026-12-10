// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse any or comparable
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="verseTypeName">Name of the Verse type, either any or comparable</param>
public sealed class UhtVerseVerseValueProperty(UhtVerseType outerType, string verseTypeName) : UhtVerseProperty(outerType)
{
	/// <summary>
	/// Name of the Verse type, either any or comparable
	/// </summary>
	public string VerseTypeName { get; } = verseTypeName;

	/// <inheritdoc/>
	public override bool IsPassedByConstReference => true;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"FVerseValue", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		// The canonical form of comparable is any (SemanticTypeUtils::Canonicalize)
		return builder.Append("any");
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtVerseValueProperty;

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens) => 
		new UhtVerseValueProperty(CreatePropertySettings(outer, sourceName, typeTokens, ["{", "FVerseValue", "::", "EConstruct", "::", "UninitializedValue", "}"]));
}
