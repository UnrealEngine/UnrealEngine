// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Globalization;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse int or a constrained int, i.e. type{X:int where 0 &lt;= X, X &lt; 256}
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="min">Inclusive minimum value or null if there is no minimum</param>
/// <param name="max">Inclusive maximum value or null if there is no maximum</param>
public sealed class UhtVerseInt64Property(UhtVerseType outerType, long? min, long? max) : UhtVerseProperty(outerType)
{
	/// <summary>
	/// Inclusive minimum value or null if there is no minimum
	/// </summary>
	public long? Min { get; } = min;

	/// <summary>
	/// Inclusive maximum value or null if there is no maximum
	/// </summary>
	public long? Max { get; } = max;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"int64", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		// Based on CIntType::AsCodeRecursive
		if (Min == null && Max == null)
		{
			return builder.Append("int");
		}
		if (Min != null && Max != null)
		{
			if (Min > Max)
			{
				return builder.Append("false");
			}
			if (Min == Max)
			{
				return builder.Append(CultureInfo.InvariantCulture, $"type{{{Min}}}");
			}
		}

		builder.Append("type{_X:int where ");
		if (Min != null)
		{
			builder.Append(CultureInfo.InvariantCulture, $"{Min} <= _X");
		}
		if (Max != null)
		{
			builder.Append(Min != null ? ", " : "").Append(CultureInfo.InvariantCulture, $"_X <= {Max}");
		}
		return builder.Append('}');
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtInt64Property;

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens) => new UhtInt64Property(CreatePropertySettings(outer, sourceName, typeTokens, null));
}
