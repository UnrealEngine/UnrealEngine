// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse struct
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="classObj">Referenced structure</param>
public sealed class UhtVerseStructProperty(UhtVerseType outerType, UhtVerseClass classObj) : UhtVerseProperty(outerType)
{
	/// <summary>
	/// Referenced structure
	/// </summary>
	public UhtVerseClass Class { get; } = classObj;

	/// <inheritdoc/>
	public override bool IsPassedByConstReference => true;

	/// <inheritdoc/>
	public override bool IsIncompleteType => true;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"{Class.UEFieldFullyQualifiedSourceName}", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		return builder.AppendVerseNominalType(Class, qualified);
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		return property is UhtStructProperty structProperty && structProperty.IsStruct && Class.UEFieldType != null && structProperty.ScriptStruct == Class.UEFieldType;
	}

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		return Class.UEFieldType is UhtScriptStruct scriptStruct ? new UhtStructProperty(CreatePropertySettings(outer, sourceName, typeTokens, null), scriptStruct) : null;
	}
}
