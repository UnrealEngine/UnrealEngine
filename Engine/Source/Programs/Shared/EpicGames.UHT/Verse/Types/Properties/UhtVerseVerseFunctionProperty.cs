// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Text;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse function type, i.e. type{_(:int):float}
/// </summary>
/// <param name="effects">Effects of the function</param>
/// <param name="returnProperty">Return value of the function or null if the function returns void</param>
public sealed class UhtVerseVerseFunctionProperty(UhtVerseEffects effects, UhtVerseProperty? returnProperty) : UhtVerseProperty
{
	/// <summary>
	/// Parameters of the function
	/// </summary>
	public List<UhtVerseProperty> Parameters { get; } = [];

	/// <summary>
	/// Return value of the function or null if the function returns void
	/// </summary>
	public UhtVerseProperty? ReturnProperty { get; } = returnProperty;

	/// <summary>
	/// Effects of the function
	/// </summary>
	public UhtVerseEffects Effects { get; } = effects;

	/// <inheritdoc/>
	public override StringBuilder AppendCppType(StringBuilder builder)
	{
		builder.Append("TVerseFunction<");
		bool needsComma = false;
		if (Effects.HasAnyFlags(UhtVerseEffects.Suspends))
		{
			builder.Append("FVerseResult(TVerseCall<");
			AppendReturnType(builder).Append('>');
			needsComma = true;
		}
		else
		{
			AppendReturnType(builder).Append('(');
		}
		if (Effects.HasAnyFlags(UhtVerseEffects.Decides))
		{
			builder.Append(needsComma ? ", " : "").Append("FDecidesContext");
			needsComma = true;
		}
		foreach (UhtVerseProperty parameter in Parameters)
		{
			builder.Append(needsComma ? ", " : "");
			parameter.AppendCppType(builder);
			needsComma = true;
		}
		return builder.Append(")>");
	}

	private StringBuilder AppendReturnType(StringBuilder builder)
	{
		return ReturnProperty != null ? ReturnProperty.AppendCppType(builder) : builder.Append("void");
	}
}
