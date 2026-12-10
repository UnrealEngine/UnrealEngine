// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.Core;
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

	/// <inheritdoc/>
	public override void BindToUEProperty(UhtProperty property)
	{
		if (property is UhtVerseFunctionProperty functionProperty)
		{
			// Like CreateProperty and IsExpectedPropertyInternal, an incomplete result is passed by reference ahead of the
			// parameters and the function returns EVerseNativeCallResult (except for coroutines)
			bool hasIncompleteResult = HasIncompleteResult;
			int firstParameterIndex = hasIncompleteResult ? 1 : 0;
			ReadOnlySpan<UhtProperty> rhsProperties = functionProperty.ParameterProperties.Span;
			if (Parameters.Count + firstParameterIndex == rhsProperties.Length)
			{
				for (int index = 0; index < Parameters.Count; index++)
				{
					Parameters[index].BindToUEProperty(rhsProperties[index + firstParameterIndex]);
				}
			}
			if (hasIncompleteResult)
			{
				if (!rhsProperties.IsEmpty)
				{
					ReturnProperty!.BindToUEProperty(rhsProperties[0]);
				}
			}
			else if (ReturnProperty != null && functionProperty.ReturnProperty != null)
			{
				ReturnProperty.BindToUEProperty(functionProperty.ReturnProperty);
			}
		}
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

				// Like VNI (WriteCppTypeStr), coroutines return FVerseResult and take the result as a leading TVerseCall<R>,
				// and other functions with an incomplete result return EVerseNativeCallResult and take the result by reference
				// following any FDecidesContext.
				// NOTE: The runtime (VVMNativeFunction.h) has no specialization for <decides> functions with an incomplete result.
				// TVerseFunction<EVerseNativeCallResult(FDecidesContext, R&, ...)> selects the generic decides specialization,
				// while the incomplete specialization would treat FDecidesContext as a Verse argument.  The VNI order is kept
				// until the runtime supports the combination.
				if (Effects.HasAnyFlags(UhtVerseEffects.Suspends))
				{
					if (!destination.TryWrite($"FVerseResult(TVerseCall<{UhtVersePropertyTextType.CppType.Get(ReturnProperty)}>", out scratchCharsWritten))
					{
						return false;
					}
					firstCheck.CheckNotFirst(); // Mark that we need commas after this
				}
				else if (HasIncompleteResult)
				{
					if (!destination.TryWrite($"EVerseNativeCallResult(", out scratchCharsWritten))
					{
						return false;
					}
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

				if (HasIncompleteResult)
				{
					if (!destination.TryWrite($"{(firstCheck.CheckNotFirst() ? ", " : "")}{ReturnProperty!.CppType}&", out scratchCharsWritten))
					{
						return false;
					}
					destination = destination[scratchCharsWritten..];
					charsWritten += scratchCharsWritten;
				}

				// Like VNI (WriteCppTypeStr with ECppTypeContext::Parameter), some types are passed by const reference
				foreach (UhtVerseProperty parameter in Parameters)
				{
					if (!destination.TryWrite($"{(firstCheck.CheckNotFirst() ? ", " : "")}{parameter.CppType}{(parameter.IsPassedByConstReference ? " const&" : "")}", out scratchCharsWritten))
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
	/// <remarks>The parameters, return value, and whether the signature is failable are compared.  The other effects are not.</remarks>
	protected override bool IsExpectedPropertyInternal(UhtProperty property)
	{
		if (property is not UhtVerseFunctionProperty functionProperty)
		{
			return false;
		}

		// The FDecidesContext argument of failable signatures isn't a property
		if (functionProperty.IsDecides != Effects.HasAnyFlags(UhtVerseEffects.Decides))
		{
			return false;
		}

		// An incomplete result is passed by reference ahead of the parameters (see CreateProperty)
		bool hasIncompleteResult = HasIncompleteResult;
		int firstParameterIndex = hasIncompleteResult ? 1 : 0;
		ReadOnlySpan<UhtProperty> parameterProperties = functionProperty.ParameterProperties.Span;
		if (parameterProperties.Length != Parameters.Count + firstParameterIndex)
		{
			return false;
		}
		if (hasIncompleteResult && !ReturnProperty!.IsExpectedProperty(parameterProperties[0]))
		{
			return false;
		}
		for (int index = 0; index < Parameters.Count; index++)
		{
			if (!Parameters[index].IsExpectedProperty(parameterProperties[index + firstParameterIndex]))
			{
				return false;
			}
		}

		UhtProperty? returnProperty = functionProperty.ReturnProperty;
		if (hasIncompleteResult)
		{
			return returnProperty is UhtEnumProperty enumProperty && enumProperty.Enum == property.Session.EVerseNativeCallResult;
		}
		return ReturnProperty == null ? returnProperty == null : returnProperty != null && ReturnProperty.IsExpectedProperty(returnProperty);
	}

	/// <summary>
	/// True if the result is an incomplete type that is passed by reference to a function returning EVerseNativeCallResult,
	/// i.e. TVerseFunction&lt;EVerseNativeCallResult(R&amp;, ...)&gt; (see VVMNativeFunction.h).  Coroutines aren't included
	/// since the coroutine specialization (TVerseFunction&lt;FVerseResult(TVerseCall&lt;R&gt;, ...)&gt;) already carries
	/// the result.  Unlike VNI (WriteCppTypeStr), which also adds the R&amp; argument to coroutines, the extra argument isn't
	/// generated since it would become a spurious Verse argument.
	/// </summary>
	private bool HasIncompleteResult => ReturnProperty != null && ReturnProperty.IsIncompleteType && !Effects.HasAnyFlags(UhtVerseEffects.Suspends);

	/// <inheritdoc/>
	/// <remarks>Like the header parser (UhtVerseFunctionProperty.VerseFunctionType), the parameters and return value of
	/// the signature are properties of the function property.  The signature delegate is created by the function property
	/// during the final resolve phase.</remarks>
	protected internal override UhtProperty? CreateProperty(UhtType outer, string sourceName, UhtTypeTokensRef typeTokens)
	{
		UhtVerseFunctionProperty functionProperty = new(CreatePropertySettings(outer, sourceName, typeTokens, null))
		{
			// Like the header parser, FDecidesContext (see TryFormatText) marks the signature as failable instead of being a property
			IsDecides = Effects.HasAnyFlags(UhtVerseEffects.Decides),
		};
		bool isSuspends = Effects.HasAnyFlags(UhtVerseEffects.Suspends);
		bool hasIncompleteResult = HasIncompleteResult;

		// Like UhtFunctionParser.ParseParameterList, unnamed parameters are named by their index.  An incomplete result is
		// passed by reference ahead of the parameters (see TryFormatText).
		int parameterIndex = 0;
		if (hasIncompleteResult)
		{
			UhtProperty? resultProperty = CreateSignatureProperty(functionProperty, ReturnProperty!, $"__{parameterIndex++}", UhtPropertyCategory.RegularParameter, null, true);
			if (resultProperty == null)
			{
				return null;
			}
			functionProperty.AddSignatureProperty(resultProperty);
		}
		foreach (UhtVerseProperty parameter in _parameters)
		{
			UhtProperty? parameterProperty = CreateSignatureProperty(functionProperty, parameter, $"__{parameterIndex++}", UhtPropertyCategory.RegularParameter, null);
			if (parameterProperty == null)
			{
				return null;
			}
			functionProperty.AddSignatureProperty(parameterProperty);
		}

		// Like UhtVerseFunction.CreateFunction, a non-coroutine with an incomplete result returns EVerseNativeCallResult
		if (hasIncompleteResult)
		{
			UhtProperty? returnProperty = UhtVerseFunction.CreateNativeCallResultProperty(functionProperty);
			if (returnProperty == null)
			{
				return null;
			}
			functionProperty.AddSignatureProperty(returnProperty);
		}

		// Like UhtFunctionParser.ParseFunctionSignature, a void return doesn't create a property and the return value follows
		// the parameters.  The result of a coroutine is a TVerseCall<R> (see TryFormatText) which doesn't create a property.
		// Unlike the native declarations of <decides> functions (see UhtVerseFunction.CreateFunction), VNI doesn't wrap the
		// result of a <decides> function type in TOptional.  Failure is reported through the FDecidesContext argument, so
		// the result is R (or void) as in TVerseFunction<R(FDecidesContext, ...)>.
		else if (ReturnProperty != null)
		{
			UhtProperty? returnProperty = CreateSignatureProperty(functionProperty, ReturnProperty, "ReturnValue", UhtPropertyCategory.Return,
				isSuspends ? "TVerseCall" : null);
			if (returnProperty == null)
			{
				return null;
			}
			functionProperty.AddSignatureProperty(returnProperty);
		}
		return functionProperty;
	}

	/// <summary>
	/// Create the UHT property for a parameter or the return value of the signature.  Like UhtFunctionParser.ParseFunctionSignature,
	/// each argument of the signature is parsed on its own, so the property has its own type tokens.
	/// </summary>
	/// <param name="functionProperty">Function property that will contain the property</param>
	/// <param name="verseProperty">Verse property of the parameter or return value</param>
	/// <param name="sourceName">Source name of the property</param>
	/// <param name="category">Parameter or return value</param>
	/// <param name="wrapper">Optional template wrapping the type that doesn't create a property, i.e. TVerseCall for the
	/// result of a coroutine</param>
	/// <param name="isReference">If true, the parameter is passed by non-const reference, i.e. an incomplete result</param>
	/// <returns>The new property or null when a referenced Verse type isn't bound to a UE type</returns>
	private static UhtProperty? CreateSignatureProperty(UhtVerseFunctionProperty functionProperty, UhtVerseProperty verseProperty, string sourceName,
		UhtPropertyCategory category, string? wrapper, bool isReference = false)
	{
		// Like VNI (WriteCppTypeStr with ECppTypeContext::Parameter) and UhtVerseProperty.CreateFunctionProperty, some parameter
		// types are passed by const reference
		bool isConstReference = category != UhtPropertyCategory.Return && !isReference && wrapper == null && verseProperty.IsPassedByConstReference;
		string referenceSuffix = isConstReference ? " const&" : isReference ? "&" : String.Empty;
		string cppType = wrapper != null ? $"{wrapper}<{verseProperty.CppType}>" : $"{verseProperty.CppType}{referenceSuffix}";
		UhtTypeTokensRef typeTokens = GatherTypeTokens(functionProperty, cppType);
		if (wrapper != null)
		{
			typeTokens = GetWrappedType(typeTokens);
		}

		UhtProperty? property = verseProperty.CreateProperty(functionProperty, sourceName, typeTokens);
		if (property == null)
		{
			return null;
		}

		// The arguments of the signature aren't Verse data, so they don't have the TVal, TPtr, or rest value representation
		// of the data containing the function type
		property.PropertyExportFlags &= ~(UhtPropertyExportFlags.TPtr | UhtPropertyExportFlags.TVal | UhtPropertyExportFlags.IsWrappedInRestValue);
		property.PropertyFlags &= ~EPropertyFlags.VerseOnly;
		property.MacroType = UhtPropertyMacroType.None;

		// Like the header parser (UhtPropertyParser and UhtFunctionParser), the property is a parameter (CPF_Parm), the
		// return value is also an output (CPF_OutParm | CPF_ReturnParm), and the name isn't mangled since the outer isn't
		// a Verse field.
		property.PropertyCategory = category;
		property.PropertyFlags |= EPropertyFlags.Parm;

		// Like UhtFunctionParser.ParseParameterList, the arguments of the signature don't have default values (the member
		// initializer created by CreatePropertySettings doesn't apply)
		property.DefaultValueTokens = null;
		if (category == UhtPropertyCategory.Return)
		{
			property.PropertyFlags |= EPropertyFlags.OutParm | EPropertyFlags.ReturnParm;
		}
		else if (isConstReference)
		{
			// Like UhtVerseProperty.CreateFunctionProperty (and the header parser)
			property.PropertyFlags |= EPropertyFlags.ConstParm | EPropertyFlags.OutParm | EPropertyFlags.ReferenceParm;
			property.RefQualifier = UhtPropertyRefQualifier.ConstRef;
			property.MetaData.Add(UhtNames.NativeConst, "");
		}
		else if (isReference)
		{
			// Like UhtVerseProperty.CreateFunctionProperty
			property.PropertyFlags |= EPropertyFlags.OutParm;
			property.RefQualifier = UhtPropertyRefQualifier.NonConstRef;
		}
		if (wrapper == "TVerseCall")
		{
			// Like UhtPropertyParser.VerseTaskCall
			property.PropertyExportFlags |= UhtPropertyExportFlags.TVerseCall;
		}
		property.EngineName = sourceName;
		return property;
	}
}
