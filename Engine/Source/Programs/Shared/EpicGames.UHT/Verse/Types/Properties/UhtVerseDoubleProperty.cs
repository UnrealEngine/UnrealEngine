// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Globalization;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse float or a constrained float, i.e. type{X:float where 0.0 &lt;= X, X &lt;= 1.0}
/// </summary>
/// <param name="outerType">Verse type containing the type expression the property was created from</param>
/// <param name="min">Inclusive minimum value.  Negative infinity for float.</param>
/// <param name="max">Inclusive maximum value.  NaN for float, which unlike a constrained float includes NaN.</param>
public sealed class UhtVerseDoubleProperty(UhtVerseType outerType, double min, double max) : UhtVerseProperty(outerType)
{
	/// <summary>
	/// Inclusive minimum value.  Negative infinity for float.
	/// </summary>
	public double Min { get; } = min;

	/// <summary>
	/// Inclusive maximum value.  NaN for float, which unlike a constrained float includes NaN.
	/// </summary>
	public double Max { get; } = max;

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		return textType switch
		{
			UhtVersePropertyTextType.CppType => destination.TryWrite($"double", out charsWritten),
			_ => throw new NotImplementedException("Unexpected property text type"),
		};
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		// Based on CFloatType::AsCodeRecursive
		if (Double.IsNegativeInfinity(Min) && Double.IsNaN(Max))
		{
			return builder.Append("float");
		}
		if (Min == Max || Double.IsNaN(Max))
		{
			return AppendFloat(builder.Append("type{"), Min).Append('}');
		}

		// Unlike ints, both bounds are always printed
		AppendFloat(builder.Append("type{_X:float where "), Min).Append(" <= _X, _X <= ");
		return AppendFloat(builder, Max).Append('}');
	}

	/// <summary>
	/// Append a float the way the compiler does, which uses printf's %f, or %e for large and small exponents
	/// </summary>
	private static StringBuilder AppendFloat(StringBuilder builder, double value)
	{
		if (Double.IsPositiveInfinity(value))
		{
			return builder.Append("Inf");
		}
		if (Double.IsNegativeInfinity(value))
		{
			return builder.Append("-Inf");
		}
		if (Double.IsNaN(value))
		{
			return builder.Append("NaN");
		}

		// The exponent returned by frexp, where 0.5 <= |mantissa| < 1
		int exponent = value == 0.0 ? 0 : Math.ILogB(value) + 1;
		return builder.Append(value.ToString(Math.Abs(exponent) > 5 ? "0.000000e+00" : "F6", CultureInfo.InvariantCulture));
	}

	/// <inheritdoc/>
	protected override bool IsExpectedPropertyInternal(UhtProperty property) => property is UhtDoubleProperty;

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens) => new UhtDoubleProperty(CreatePropertySettings(outer, sourceName, typeTokens, null));
}
