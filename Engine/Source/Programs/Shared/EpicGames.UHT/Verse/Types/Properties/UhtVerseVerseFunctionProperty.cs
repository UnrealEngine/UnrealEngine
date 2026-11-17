// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types.Properties;

/// <summary>
/// Verse function type, i.e. type{_(:int):float}
/// </summary>
public sealed class UhtVerseVerseFunctionProperty : UhtVerseProperty
{
	private readonly List<UhtVerseProperty> _parameters = [];

	/// <summary>
	/// Parameters of the function
	/// </summary>
	public IReadOnlyList<UhtVerseProperty> Parameters => _parameters;

	/// <summary>
	/// Return value of the function or null if the function returns void
	/// </summary>
	public UhtVerseProperty? ReturnProperty { get; }

	/// <summary>
	/// Effects of the function
	/// </summary>
	public UhtVerseEffects Effects { get; }

	/// <inheritdoc/>
	public override IEnumerable<UhtVerseProperty> ChildProperties
	{
		get
		{
			foreach (UhtVerseProperty parameter in _parameters)
			{
				yield return parameter;
			}
			if (ReturnProperty != null)
			{
				yield return ReturnProperty;
			}
		}
	}

	/// <summary>
	/// Construct a new instance
	/// </summary>
	/// <param name="outerType">Verse type containing the type expression the property was created from</param>
	/// <param name="effects">Effects of the function</param>
	/// <param name="returnProperty">Return value of the function or null if the function returns void</param>
	public UhtVerseVerseFunctionProperty(UhtVerseType outerType, UhtVerseEffects effects, UhtVerseProperty? returnProperty) 
		: base(outerType)
	{
		ReturnProperty = returnProperty;
		ReturnProperty?.OuterProperty = this;
		Effects = effects;
	}

	/// <summary>
	/// Add a new parameter to the function
	/// </summary>
	/// <param name="parameter"></param>
	public void AddParameter(UhtVerseProperty parameter)
	{
		parameter.OuterProperty = this;
		_parameters.Add(parameter);
	}

	/// <inheritdoc/>
	public override bool TryFormatText(UhtVersePropertyTextType textType, Span<char> destination, out int charsWritten)
	{
		switch (textType)
		{
			case UhtVersePropertyTextType.CppType:
				UhtFirstCheck firstCheck = new();
				int scratchCharsWritten;

				charsWritten = 0;
				if (!destination.TryWrite($"TVerseFunction<", out scratchCharsWritten))
				{
					return false;
				}
				destination = destination[scratchCharsWritten..];
				charsWritten += scratchCharsWritten;

				if (Effects.HasAnyFlags(UhtVerseEffects.Suspends))
				{
					if (!destination.TryWrite($"FVerseResult(TVerseCall<{UhtVersePropertyTextType.CppType.Get(ReturnProperty)}>", out scratchCharsWritten))
					{
						return false;
					}
					firstCheck.CheckNotFirst(); // Mark that we need commas after this
				}
				else
				{
					if (!destination.TryWrite($"{UhtVersePropertyTextType.CppType.Get(ReturnProperty)}(", out scratchCharsWritten))
					{
						return false;
					}
				}
				destination = destination[scratchCharsWritten..];
				charsWritten += scratchCharsWritten;

				if (Effects.HasAnyFlags(UhtVerseEffects.Decides))
				{
					if (!destination.TryWrite($"{(firstCheck.CheckNotFirst() ? ", " : "")}FDecidesContext", out scratchCharsWritten))
					{
						return false;
					}
					destination = destination[scratchCharsWritten..];
					charsWritten += scratchCharsWritten;
				}

				foreach (UhtVerseProperty parameter in Parameters)
				{
					if (!destination.TryWrite($"{(firstCheck.CheckNotFirst() ? ", " : "")}{parameter.CppType}", out scratchCharsWritten))
					{
						return false;
					}
					destination = destination[scratchCharsWritten..];
					charsWritten += scratchCharsWritten;
				}

				if (!destination.TryWrite($")>", out scratchCharsWritten))
				{
					return false;
				}
				charsWritten += scratchCharsWritten;
				return true;

			default:
				throw new NotImplementedException("Unexpected property text type");
		}
	}

	/// <inheritdoc/>
	public override StringBuilder AppendVerseTypeCode(StringBuilder builder, UhtVerseTypeSyntaxPrecedence outerPrecedence, bool qualified)
	{
		// Based on (CFunctionType::AsCodeRecursive)

		// The specifiers are converted to an effect set, so only the effect set FunctionDefault (transacts and
		// no_rollback) is printed without specifiers.  An explicit <transacts> removes no_rollback.
		if (Effects.IsNonDefaultFunctionEffects())
		{
			builder.Append("type{_(").AppendVerseTypeCodeList(Parameters, true, UhtVerseTypeSyntaxPrecedence.Definition, qualified).Append(')');
			builder.AppendFunctionEffectSpecifiers(Effects);
			builder.Append(':').AppendVerseReturnType(ReturnProperty, UhtVerseTypeSyntaxPrecedence.Definition, qualified);
			return builder.Append('}');
		}

		bool needsParentheses = outerPrecedence >= UhtVerseTypeSyntaxPrecedence.To;
		if (needsParentheses)
		{
			builder.Append('(');
		}

		// A single parameter is the parameter type, otherwise the parameters form a tuple
		if (Parameters.Count == 1)
		{
			builder.AppendVerseTypeCode(Parameters[0], UhtVerseTypeSyntaxPrecedence.To, qualified);
		}
		else
		{
			builder.Append("tuple(").AppendVerseTypeCodeList(Parameters, false, UhtVerseTypeSyntaxPrecedence.List, qualified).Append(')');
		}

		builder.Append("->").AppendVerseReturnType(ReturnProperty, UhtVerseTypeSyntaxPrecedence.To, qualified);

		if (needsParentheses)
		{
			builder.Append(')');
		}
		return builder;
	}

	/// <inheritdoc/>
	/// <remarks>The parameters and return value of the signature are compared.  The effects are not.</remarks>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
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

	/// <inheritdoc/>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		throw new NotImplementedException();
	}
}
