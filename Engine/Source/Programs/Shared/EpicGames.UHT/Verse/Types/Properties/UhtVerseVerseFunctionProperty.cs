// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Types;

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

	/// <inheritdoc/>
	/// <remarks>The parameters and return value of the signature are compared.  The effects are not.</remarks>
	public override bool IsExpectedProperty(UhtProperty property)
	{
		if (property is not UhtVerseFunctionProperty functionProperty)
		{
			return false;
		}

		UhtFunction signature = functionProperty.SignatureDelegate;
		ReadOnlySpan<UhtProperty> parameterProperties = signature.ParameterProperties.Span;
		if (parameterProperties.Length != Parameters.Count)
		{
			return false;
		}
		for (int index = 0; index < parameterProperties.Length; index++)
		{
			if (!Parameters[index].IsExpectedProperty(parameterProperties[index]))
			{
				return false;
			}
		}

		UhtProperty? returnProperty = signature.ReturnProperty;
		return ReturnProperty == null ? returnProperty == null : returnProperty != null && ReturnProperty.IsExpectedProperty(returnProperty);
	}

	// Creating the property requires creating the anonymous signature function, so CreateProperty is not supported.

	private StringBuilder AppendReturnType(StringBuilder builder)
	{
		return ReturnProperty != null ? ReturnProperty.AppendCppType(builder) : builder.Append("void");
	}
}
