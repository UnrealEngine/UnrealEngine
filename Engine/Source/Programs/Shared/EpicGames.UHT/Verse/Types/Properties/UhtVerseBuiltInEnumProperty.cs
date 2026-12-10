// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse false or true, which VNI represents with the EVerseFalse and EVerseTrue enumerations
/// (FNativeInterfaceWriter::WriteCppTypeStr).  Reflects <see cref="UhtEnumProperty"/>.
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="isTrue">If true, the type is true (EVerseTrue), otherwise false (EVerseFalse)</param>
public sealed class UhtVerseBuiltInEnumProperty(UhtVerseType outerType, bool isTrue) : UhtVerseProperty(outerType)
{
	/// <summary>
	/// If true, the type is true (EVerseTrue), otherwise false (EVerseFalse)
	/// </summary>
	public bool IsTrue { get; } = isTrue;

	/// <summary>
	/// Name of the C++ enumeration
	/// </summary>
	public string EnumName => IsTrue ? "EVerseTrue" : "EVerseFalse";

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"{EnumName}", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.Append(IsTrue ? "true" : "false");
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		UhtEnum? enumObj = GetEnum(property.Session);
		return property is UhtEnumProperty enumProperty && enumObj != null && enumProperty.Enum == enumObj;
	}

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		UhtEnum? enumObj = GetEnum(outer.Session);
		return enumObj != null ? new UhtEnumProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), enumObj) : null;
	}

	private UhtEnum? GetEnum(UhtSession session)
	{
		return IsTrue ? session.EVerseTrue : session.EVerseFalse;
	}
}
