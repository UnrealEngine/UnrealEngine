// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Types;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Tokenizer;
using EpicGames.UHT.Verse.Types;
using EpicGames.UHT.Verse.Types.Properties;

namespace EpicGames.UHT.Verse.Utils;

/// <summary>
/// Creates Verse properties from Verse type expressions.  These properties are used to validate or generate 
/// UE properties.
/// </summary>
public sealed partial class UhtVersePropertyFactory : IUhtMessageSite
{
	/// <summary>
	/// Matches the start of a constrained int or float type macro, i.e. "type{X:int where"
	/// </summary>
	[GeneratedRegex(@"^type\s*\{\s*[A-Za-z_][A-Za-z0-9_]*\s*:\s*(int|float)\s+where\b", RegexOptions.CultureInvariant)]
	private static partial Regex ConstrainedNumberTypeMacro { get; }
	private readonly IUhtMessageSite _messageSite;
	private readonly IUhtReadOnlyVerseSymbolTable _verseSymbolTable;
	private readonly UhtVerseType _outerType;
	private readonly UhtVerseType _contextType;
	private HashSet<UhtVerseType>? _resolvingAliases;
	private readonly StringView _text;
	private readonly int _textLineNumber;
	private readonly UhtVerseTokenBufferReader _tokenReader;
	private bool _hasErrors = false;

	private UhtVersePropertyFactory(IUhtMessageSite messageSite, IUhtReadOnlyVerseSymbolTable verseSymbolTable, HashSet<UhtVerseType>? resolvingAliases, 
		UhtVerseType outerType, UhtVerseType contextType, StringView text, int textLineNumber)
	{
		_messageSite = messageSite;
		_verseSymbolTable = verseSymbolTable;
		_outerType = outerType;
		_contextType = contextType;
		_resolvingAliases = resolvingAliases;
		_text = text;
		_textLineNumber = textLineNumber;
		_tokenReader = new(this, _text.Memory, _textLineNumber);
	}

	/// <summary>
	/// Create a property from a Verse type expression
	/// </summary>
	/// <param name="verseSymbolTable">Verse symbol table</param>
	/// <param name="type">Type of the property</param>
	/// <param name="outerType">Verse definition containing the type.</param>
	/// <param name="contextType">Verse definition containing the type.  Used for messages and to resolve type names.</param>
	/// <returns>The property, or null if the type isn't supported.  Errors are logged against the OuterType.</returns>
	public static UhtVerseProperty? CreateProperty(IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseExpression type, UhtVerseType outerType, UhtVerseType contextType)
	{
		return CreatePropertyInternal(contextType, verseSymbolTable, null, outerType, contextType, type.Text, type.LineNumber);
	}

	/// <summary>
	/// Return the code the compiler prints for a constrained int or float type macro, i.e. type{_X:int where 0 &lt;= _X, _X &lt;= 255}
	/// for type{X:int where 0 &lt;= X, X &lt; 256}.  Only "int" and "float" are accepted as the constrained type, so no
	/// names are resolved.  Nothing is logged, so this can be used when formatting text that is validated elsewhere.
	/// </summary>
	/// <param name="contextType">Verse definition containing the type</param>
	/// <param name="text">Source text of the type macro</param>
	/// <param name="outerPrecedence">Precedence of the context containing the type</param>
	/// <returns>The code or null if the text isn't a valid constrained int or float</returns>
	public static string? GetConstrainedNumberTypeCode(UhtVerseType contextType, string text, UhtVerseTypeSyntaxPrecedence outerPrecedence)
	{
		if (!ConstrainedNumberTypeMacro.IsMatch(text))
		{
			return null;
		}
		try
		{
			UhtVersePropertyFactory parser = new(contextType, contextType.Session.VerseSymbolTable, null, contextType, contextType, new(text), contextType.LineNumber);
			UhtVerseProperty? property = parser.ParseTopLevel();
			return property?.AppendVerseTypeCode(new StringBuilder(), outerPrecedence, false).ToString();
		}
		catch (UhtException)
		{
			return null;
		}
	}

	/// <summary>
	/// Create a property from a Verse type expression
	/// </summary>
	/// <param name="messageSite">Message site used for logging errors</param>
	/// <param name="resolvingAliases">Type aliases currently being resolved, used to detect aliases that refer to themselves</param>
	/// <param name="verseSymbolTable">Verse symbol table</param>
	/// <param name="outerType">Verse definition containing the type.</param>
	/// <param name="contextType">Verse definition containing the type.  Used for messages and to resolve type names.</param>
	/// <param name="text">Text of the type being parsed</param>
	/// <param name="textLineNumber">Line number where the text appears in the source</param>
	/// <returns>The property, or null if the type isn't supported.  Errors are logged against the OuterType.</returns>
	private static UhtVerseProperty? CreatePropertyInternal(IUhtMessageSite messageSite, IUhtReadOnlyVerseSymbolTable verseSymbolTable, HashSet<UhtVerseType>? resolvingAliases, 
		UhtVerseType outerType, UhtVerseType contextType, StringView text, int textLineNumber)
	{
		UhtVersePropertyFactory parser = new(messageSite, verseSymbolTable, resolvingAliases, outerType, contextType, text, textLineNumber);
		try
		{
			return parser.ParseTopLevel();
		}
		catch (UhtException e)
		{
			parser.AddMessage(e.UhtMessage);
			return null;
		}
	}

	private UhtVerseProperty? ParseTopLevel()
	{
		UhtVerseProperty? property = ParseTypeExpression();

		// The failure has already been logged, and parsing stops at the failure without consuming the rest of the
		// type, so remaining tokens aren't an error (i.e. ", int)" in "[]tuple(unknown_type, int)")
		if (property == null)
		{
			return null;
		}

		if (!_hasErrors)
		{
			ref UhtVerseToken token = ref _tokenReader.PeekToken();
			if (!token.IsEndOfFile())
			{
				throw Error(token, $"unexpected {token.Describe()}");
			}
		}
		return property;
	}

	/// <summary>
	/// Parse a type that can be a function type in the arrow form, "params->return".  Like the Verse grammar, "->" has
	/// a lower precedence than the prefix operators ([]int->int is ([]int)->int) and is right associative
	/// (int->int->int is int->(int->int)).  A function type in this form has the default effects.
	/// </summary>
	/// <returns>The property or null if a referenced type could not be found</returns>
	private UhtVerseProperty? ParseTypeExpression()
	{
		UhtVerseProperty? property = ParseType();
		if (!_tokenReader.TryOptional("->"))
		{
			return property;
		}

		UhtVerseProperty? returnProperty = null;
		if (_tokenReader.PeekToken().IsIdentifier("void"))
		{
			_tokenReader.ConsumeToken();
		}
		else
		{
			returnProperty = ParseTypeExpression();
			if (returnProperty == null)
			{
				return null;
			}
		}
		if (property == null)
		{
			return null;
		}

		// Like CFunctionType, the parameters of the function are the elements when the parameter type is a tuple
		// (tuple()->t has no parameters and tuple(a, b)->t has two), otherwise the parameter type is the only parameter
		UhtVerseVerseFunctionProperty functionProperty = new(_outerType, UhtVerseEffects.None, returnProperty);
		if (property is UhtVerseTupleProperty tupleProperty)
		{
			foreach (UhtVerseProperty parameter in tupleProperty.Types)
			{
				functionProperty.AddParameter(parameter);
			}
		}
		else
		{
			functionProperty.AddParameter(property);
		}
		return functionProperty;
	}

	private UhtVerseProperty? ParseType()
	{
		UhtVerseToken token = _tokenReader.GetToken();

		// ?t
		if (token.IsSymbol('?'))
		{
			UhtVerseProperty? valueProperty = ParseType();
			return valueProperty != null ? new UhtVerseOptionalProperty(_outerType, valueProperty) : null;
		}

		// []t or [k]v
		if (token.IsSymbol('['))
		{
			if (_tokenReader.TryOptional(']'))
			{
				UhtVerseProperty? valueProperty = ParseType();
				return valueProperty != null ? new UhtVerseArrayProperty(_outerType, valueProperty, false) : null;
			}
			else
			{
				UhtVerseProperty? keyProperty = ParseTypeExpression();
				_tokenReader.Require(']');
				UhtVerseProperty? valueProperty = ParseType();
				return keyProperty != null && valueProperty != null ? new UhtVerseMapProperty(_outerType, keyProperty, valueProperty, false) : null;
			}
		}

		if (token.IsSymbol('('))
		{
			// (type), i.e. ?(int->int)
			if (!IsQualifier())
			{
				UhtVerseProperty? innerProperty = ParseTypeExpression();
				_tokenReader.Require(')');
				return innerProperty;
			} 
			else
			{
				// (/Path:)name, which like an unqualified name can be dotted or have arguments, i.e. (/Path:)generic(int)
				UhtVerseTokenList tokenList = ParseQualifier(token);
				tokenList.AddToken(_tokenReader.GetIdentifier());
				tokenList = ParseMemberName(tokenList);
				return CreateNamedProperty(tokenList);
			}
		}

		if (!token.IsIdentifier())
		{
			throw Error(token, token.TokenType == UhtVerseTokenType.Path ?
				"paths are only supported as a qualifier, i.e. \"(/Fortnite.com/Foo:)bar\"" :
				$"unexpected {token.Describe()}");
		}

		switch (token.Value.ToString())
		{
			case "logic":
				return new UhtVerseBoolProperty(_outerType);

			case "int":
				return new UhtVerseInt64Property(_outerType, null, null);

			case "float":
				return new UhtVerseDoubleProperty(_outerType, Double.NegativeInfinity, Double.NaN);

			case "char":
				return new UhtVerseByteProperty(_outerType, UhtByteCppForm.Utf8Char);

			case "char32":
				return new UhtVerseIntProperty(_outerType, UhtIntProperty.UhtIntCppForm.Utf32Char);

			case "string":
				return new UhtVerseVerseStringProperty(_outerType);

			case "any":
				return new UhtVerseVerseValueProperty(_outerType, "any");

			case "comparable":
				return new UhtVerseVerseValueProperty(_outerType, "comparable");

			case "type":
				return _tokenReader.TryOptional('{') ? ParseTypeMacro(token) : new UhtVerseVerseClassProperty(_outerType, UhtObjectCppForm.VerseType, null);

			case "castable_type":
				return new UhtVerseVerseClassProperty(_outerType, UhtObjectCppForm.VerseCastableType, null);

			case "concrete_type":
				return new UhtVerseVerseClassProperty(_outerType, UhtObjectCppForm.VerseConcreteType, null);

			case "castable_concrete_type":
				return new UhtVerseVerseClassProperty(_outerType, UhtObjectCppForm.VerseCastableConcreteType, null);

			case "subtype":
				return ParseSubtype(UhtObjectCppForm.VerseSubtype);

			case "castable_subtype":
				return ParseSubtype(UhtObjectCppForm.VerseCastableSubtype);

			case "concrete_subtype":
				return ParseSubtype(UhtObjectCppForm.VerseConcreteSubtype);

			case "castable_concrete_subtype":
				return ParseSubtype(UhtObjectCppForm.VerseCastableConcreteSubtype);

			case "generator":
				{
					_tokenReader.Require('(');
					UhtVerseProperty? valueProperty = ParseTypeExpression();
					_tokenReader.Require(')');
					return valueProperty != null ? new UhtVerseArrayProperty(_outerType, valueProperty, true) : null;
				}

			case "weak_map":
				{
					_tokenReader.Require('(');
					UhtVerseProperty? keyProperty = ParseTypeExpression();
					_tokenReader.Require(',');
					UhtVerseProperty? valueProperty = ParseTypeExpression();
					_tokenReader.Require(')');
					return keyProperty != null && valueProperty != null ? new UhtVerseMapProperty(_outerType, keyProperty, valueProperty, true) : null;
				}

			case "rational":
				return new UhtVerseRationalProperty(_outerType);

			case "tuple":
				{
					UhtVerseTupleProperty tupleProperty = new(_outerType);
					_tokenReader.Require('(');
					if (!_tokenReader.TryOptional(')'))
					{
						while (true)
						{
							UhtVerseProperty? childType = ParseTypeExpression();
							if (childType == null)
							{
								return null;
							}
							tupleProperty.AddType(childType);

							UhtVerseToken trailingToken = _tokenReader.GetToken();
							if (trailingToken.IsSymbol(')'))
							{
								break;
							}
							if (!trailingToken.IsSymbol(','))
							{
								throw Error(trailingToken, $"unexpected {trailingToken.Describe()} when a ',' or ')' was expected");
							}
						}
					}
					return tupleProperty;
				}

			case "false":
				return new UhtVerseBuiltInEnumProperty(_outerType, false);

			case "true":
				return new UhtVerseBuiltInEnumProperty(_outerType, true);

			case "void":
			case "object":
			case "persistable":
				throw Error(token, $"the Verse type \"{token.Value}\" is not supported");

			default:
				{
					UhtVerseTokenList tokenList = new();
					tokenList.AddToken(token);
					tokenList = ParseMemberName(tokenList);
					return CreateNamedProperty(tokenList);
				}
		}
	}

	/// <summary>
	/// Parse the body of a type macro, "type{...}", where the opening brace has been consumed.  Like the compiler
	/// (AnalyzeMacroCall_Type), only two forms are supported:
	/// <list type="bullet">
	/// <item><description>A function declaration without a body, i.e. type{_(D:data_type)&lt;decides&gt;:ab_type}, which
	/// results in a function property</description></item>
	/// <item><description>A constrained value, i.e. type{X:int where 0 &lt;= X, X &lt; 256}, which results in the property of
	/// the constrained type since the constraint doesn't affect the C++ type</description></item>
	/// </list>
	/// </summary>
	/// <param name="typeToken">The "type" token</param>
	/// <returns>The property or null if a referenced type could not be found</returns>
	private UhtVerseProperty? ParseTypeMacro(UhtVerseToken typeToken)
	{
		// The name of the function or the constrained value.  It is just a placeholder and doesn't affect the type.
		UhtVerseToken nameToken = _tokenReader.GetToken();
		if (!nameToken.IsIdentifier())
		{
			throw Error(nameToken, $"expected a function declaration or a 'where' clause in the type macro but found {nameToken.Describe()}");
		}

		UhtVerseProperty? property;
		ref UhtVerseToken token = ref _tokenReader.PeekToken();
		if (token.IsSymbol('('))
		{
			property = ParseFunctionType(typeToken);
		}
		else if (token.IsSymbol(':'))
		{
			// X:type where ...
			_tokenReader.ConsumeToken();
			property = ParseType();
			token = ref _tokenReader.PeekToken();
			if (!token.IsIdentifier("where"))
			{
				throw Error(token, $"expected 'where' but found {token.Describe()}");
			}
			switch (property)
			{
				case UhtVerseInt64Property:
					_tokenReader.ConsumeToken();
					return ParseIntConstraints(nameToken);

				case UhtVerseDoubleProperty:
					_tokenReader.ConsumeToken();
					return ParseFloatConstraints(nameToken);

				default:
					SkipToClosingBrace(typeToken);
					return property;
			}
		}
		else
		{
			throw Error(token, $"unexpected {token.Describe()} when a '(' or ':' was expected");
		}

		_tokenReader.Require('}');
		return property;
	}

	/// <summary>
	/// Parse a function declaration without a body, "(params)&lt;effects&gt;:return_type", in a type macro where the
	/// name has been consumed
	/// </summary>
	/// <param name="typeToken">The "type" token</param>
	/// <returns>The property or null if a referenced type could not be found</returns>
	private UhtVerseVerseFunctionProperty? ParseFunctionType(UhtVerseToken typeToken)
	{
		List<UhtVerseParameter>? parameters = _tokenReader.ParseParameters();
		List<UhtVerseSpecifier> effectSpecifiers = [];
		if (parameters == null || !_tokenReader.ParseSpecifiers(effectSpecifiers))
		{
			throw Error(typeToken, "unable to parse the function declaration in the type macro");
		}

		UhtVerseEffects effects = UhtVerseEffects.None;
		foreach (UhtVerseSpecifier specifier in effectSpecifiers)
		{
			effects |= specifier.Name switch
			{
				"suspends" => UhtVerseEffects.Suspends,
				"decides" => UhtVerseEffects.Decides,
				"transacts" => UhtVerseEffects.Transacts,
				"varies" => UhtVerseEffects.Varies,
				"computes" => UhtVerseEffects.Computes,
				"converges" => UhtVerseEffects.Converges,
				"reads" => UhtVerseEffects.Reads,
				"writes" => UhtVerseEffects.Writes,
				"allocates" => UhtVerseEffects.Allocates,
				"predicts" => UhtVerseEffects.Predicts,
				_ => UhtVerseEffects.None,
			};
		}

		// The return type is required since the compiler requires a function declaration without a body to have one
		_tokenReader.Require(':');
		UhtVerseProperty? returnProperty = null;
		if (_tokenReader.PeekToken().IsIdentifier("void"))
		{
			_tokenReader.ConsumeToken();
		}
		else
		{
			returnProperty = ParseTypeExpression();
			if (returnProperty == null)
			{
				return null;
			}
		}

		List<UhtVerseProperty> parameterProperties = [];
		foreach (UhtVerseParameter parameter in parameters)
		{
			UhtVerseProperty? parameterProperty = CreateFunctionTypeParameterProperty(parameter, typeToken);
			if (parameterProperty == null)
			{
				return null;
			}
			parameterProperties.Add(parameterProperty);
		}

		// The parameters of a function are a tuple, so if the only parameter is a tuple (a tuple pattern or a tuple type), the
		// elements of the tuple are the parameters (CFunctionType::GetParamTypes), i.e. type{_((A:int, B:int)):void} is
		// TVerseFunction<void(int64,int64)>.  Tuples among other parameters remain a single parameter.
		if (parameterProperties is [UhtVerseTupleProperty onlyTupleProperty])
		{
			parameterProperties = [.. onlyTupleProperty.Types];
		}

		UhtVerseVerseFunctionProperty functionProperty = new(_outerType, effects, returnProperty);
		foreach (UhtVerseProperty parameterProperty in parameterProperties)
		{
			functionProperty.AddParameter(parameterProperty);
		}
		return functionProperty;
	}

	/// <summary>
	/// Create the property for a parameter of a function declaration in a type macro.  Like UhtVerseParameter.Resolve, the
	/// type of a tuple pattern, i.e. (A:int, ?B:int=1) in type{_(:int, (A:int, ?B:int=1)):void}, is a tuple of the types of
	/// its elements, except a single element only groups the element.
	/// </summary>
	/// <param name="parameter">Parameter or element of a tuple pattern</param>
	/// <param name="typeToken">The "type" token, used for messages</param>
	/// <returns>The property or null if a referenced type could not be found</returns>
	/// <exception cref="UhtException">Thrown if the parameter doesn't have a type</exception>
	private UhtVerseProperty? CreateFunctionTypeParameterProperty(UhtVerseParameter parameter, UhtVerseToken typeToken)
	{
		if (parameter.Elements != null)
		{
			List<UhtVerseProperty> elementProperties = [];
			foreach (UhtVerseParameter element in parameter.Elements)
			{
				UhtVerseProperty? elementProperty = CreateFunctionTypeParameterProperty(element, typeToken);
				if (elementProperty == null)
				{
					return null;
				}
				elementProperties.Add(elementProperty);
			}
			if (elementProperties.Count == 1)
			{
				return elementProperties[0];
			}
			UhtVerseTupleProperty tupleProperty = new(_outerType);
			foreach (UhtVerseProperty elementProperty in elementProperties)
			{
				tupleProperty.AddType(elementProperty);
			}
			return tupleProperty;
		}

		if (parameter.Type == null)
		{
			throw Error(typeToken, $"the parameter \"{parameter.Text}\" in the type macro must have a type");
		}

		// Parse the parameter type with its line number relative to the source file
		UhtVerseExpression parameterType = parameter.Type.Value;
		UhtVersePropertyFactory parameterParser = new(this, _verseSymbolTable, _resolvingAliases, _outerType, _contextType, parameterType.Text, parameterType.LineNumber);
		UhtVerseProperty? parameterProperty = parameterParser.ParseTopLevel();
		if (parameterProperty == null)
		{
			return null;
		}

		// Named parameters are optional (?X:t = default)
		return parameter.IsNamed ? new UhtVerseOptionalProperty(_outerType, parameterProperty) : parameterProperty;
	}

	/// <summary>
	/// Comparison in the where clause of a constrained numeric type, with the constrained value on the left
	/// </summary>
	private enum ConstraintComparison
	{
		Less,
		LessEqual,
		Greater,
		GreaterEqual,
	}

	/// <summary>
	/// Parse the where clause of a constrained int, i.e. "0 &lt;= X, X &lt; 256}", where "where" has been consumed.  Like
	/// the compiler (AnalyzeWhere), the bounds start unconstrained, strict bounds are converted to inclusive bounds,
	/// and the tightest bounds are kept.
	/// </summary>
	/// <param name="nameToken">Name of the constrained value</param>
	/// <returns>The constrained int</returns>
	private UhtVerseInt64Property ParseIntConstraints(UhtVerseToken nameToken)
	{
		long? min = null;
		long? max = null;
		ParseConstraints(nameToken, ParseIntBound, (token, comparison, bound) =>
		{
			switch (comparison)
			{
				case ConstraintComparison.Less:
					if (bound == Int64.MinValue)
					{
						throw Error(token, "ints are currently only 64-bit so it's not possible for an int to be strictly less than the minimum int64");
					}
					max = Math.Min(max ?? Int64.MaxValue, bound - 1);
					break;

				case ConstraintComparison.LessEqual:
					max = Math.Min(max ?? Int64.MaxValue, bound);
					break;

				case ConstraintComparison.Greater:
					if (bound == Int64.MaxValue)
					{
						throw Error(token, "ints are currently only 64-bit so it's not possible for an int to be strictly greater than the maximum int64");
					}
					min = Math.Max(min ?? Int64.MinValue, bound + 1);
					break;

				case ConstraintComparison.GreaterEqual:
					min = Math.Max(min ?? Int64.MinValue, bound);
					break;
			}
		});
		return new UhtVerseInt64Property(_outerType, min, max);
	}

	/// <summary>
	/// Parse the where clause of a constrained float, i.e. "0.0 &lt;= X, X &lt;= 1.0}", where "where" has been consumed.
	/// Like the compiler (AnalyzeWhere), strict bounds are converted to the next representable value.
	/// </summary>
	/// <param name="nameToken">Name of the constrained value</param>
	/// <returns>The constrained float</returns>
	private UhtVerseDoubleProperty ParseFloatConstraints(UhtVerseToken nameToken)
	{
		double min = Double.NegativeInfinity;
		double max = Double.PositiveInfinity;
		ParseConstraints(nameToken, ParseFloatBound, (token, comparison, bound) =>
		{
			switch (comparison)
			{
				case ConstraintComparison.Less:
					if (Double.IsNegativeInfinity(bound))
					{
						throw Error(token, "it's not possible for a float to be strictly less than negative infinity");
					}

					// Verse doesn't distinguish between zeros, so -0.0 is used to get the next value below zero
					max = Math.Min(max, Double.IsPositiveInfinity(bound) ? Double.MaxValue : Math.BitDecrement(bound != 0.0 ? bound : -0.0));
					break;

				case ConstraintComparison.LessEqual:
					max = Math.Min(max, bound);
					break;

				case ConstraintComparison.Greater:
					if (Double.IsPositiveInfinity(bound))
					{
						throw Error(token, "it's not possible for a float to be strictly greater than infinity");
					}
					min = Math.Max(min, Double.IsNegativeInfinity(bound) ? -Double.MaxValue : Math.BitIncrement(bound != 0.0 ? bound : 0.0));
					break;

				case ConstraintComparison.GreaterEqual:
					min = Math.Max(min, bound);
					break;
			}
		});
		return new UhtVerseDoubleProperty(_outerType, min, max);
	}

	/// <summary>
	/// Parse the comma separated comparisons of a where clause up to and including the closing brace.  Each comparison
	/// compares the constrained value with a literal, i.e. "X &lt; 256" or "0 &lt;= X".
	/// </summary>
	/// <typeparam name="T">Type of the bounds</typeparam>
	/// <param name="nameToken">Name of the constrained value</param>
	/// <param name="parseBound">Parse a literal bound given the optional '-' token and the literal token</param>
	/// <param name="updateBounds">Update the bounds with a comparison where the constrained value is on the left</param>
	private void ParseConstraints<T>(UhtVerseToken nameToken, Func<UhtVerseToken?, UhtVerseToken, T> parseBound, Action<UhtVerseToken, ConstraintComparison, T> updateBounds)
	{
		const string NotRange = "the 'where' clause is limited to numeric range-like clauses with literal bounds, i.e. \"type{X:int where 0 <= X, X < 256}\"";
		while (true)
		{
			UhtVerseToken lhsToken = _tokenReader.GetToken();
			bool isNameOnLeft = IsName(lhsToken);
			T bound = isNameOnLeft ? default! : ParseOperand(lhsToken);

			UhtVerseToken comparisonToken = _tokenReader.GetToken();
			ConstraintComparison comparison = comparisonToken.Value.ToString() switch
			{
				"<" => ConstraintComparison.Less,
				"<=" => ConstraintComparison.LessEqual,
				">" => ConstraintComparison.Greater,
				">=" => ConstraintComparison.GreaterEqual,
				_ => throw Error(comparisonToken, $"{NotRange}.  A comparison is not one of <, <=, >, >="),
			};

			UhtVerseToken rhsToken = _tokenReader.GetToken();
			if (isNameOnLeft)
			{
				bound = ParseOperand(rhsToken);
			}
			else
			{
				if (!IsName(rhsToken))
				{
					throw Error(rhsToken, $"{NotRange}.  A comparison doesn't refer to \"{nameToken.Value}\"");
				}

				// Canonicalize so that comparisons are X <op> <number>
				comparison = comparison switch
				{
					ConstraintComparison.Less => ConstraintComparison.Greater,
					ConstraintComparison.LessEqual => ConstraintComparison.GreaterEqual,
					ConstraintComparison.Greater => ConstraintComparison.Less,
					_ => ConstraintComparison.LessEqual,
				};
			}
			updateBounds(comparisonToken, comparison, bound);

			UhtVerseToken separatorToken = _tokenReader.GetToken();
			if (separatorToken.IsSymbol('}'))
			{
				return;
			}
			if (!separatorToken.IsSymbol(','))
			{
				throw Error(separatorToken, $"unexpected {separatorToken.Describe()} when a ',' or '}}' was expected");
			}
		}

		bool IsName(UhtVerseToken token)
		{
			return token.IsIdentifier() && token.Value.Span.Equals(nameToken.Value.Span, StringComparison.Ordinal);
		}

		T ParseOperand(UhtVerseToken token)
		{
			if (token.IsSymbol('-'))
			{
				return parseBound(token, _tokenReader.GetToken());
			}
			if (token.IsIdentifier() && !token.IsIdentifier("Inf"))
			{
				throw Error(token, $"{NotRange}.  A comparison refers to \"{token.Value}\" instead of \"{nameToken.Value}\"");
			}
			return parseBound(null, token);
		}
	}

	/// <summary>
	/// Parse an int literal bound
	/// </summary>
	/// <param name="minusToken">Leading '-' or null</param>
	/// <param name="token">Literal</param>
	/// <returns>Value of the literal</returns>
	private long ParseIntBound(UhtVerseToken? minusToken, UhtVerseToken token)
	{
		ReadOnlySpan<char> text = token.Value.Span;
		ulong magnitude;
		if (token.TokenType == UhtVerseTokenType.HexNumber)
		{
			if (!UInt64.TryParse(text[2..], NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out magnitude))
			{
				throw Error(token, $"the int literal {token.Value} is out of range");
			}
		}
		else if (token.TokenType == UhtVerseTokenType.Number)
		{
			if (text.ContainsAny('.', 'e', 'E'))
			{
				throw Error(token, "the 'where' clause is comparing an int to a floating point literal");
			}
			if (!UInt64.TryParse(text, NumberStyles.None, CultureInfo.InvariantCulture, out magnitude))
			{
				throw Error(token, $"the int literal {token.Value} is out of range or has units");
			}
		}
		else
		{
			throw Error(token, $"expected an int literal but found {token.Describe()}");
		}

		if (minusToken != null)
		{
			if (magnitude > (ulong)Int64.MaxValue + 1)
			{
				throw Error(token, $"the int literal -{token.Value} is out of range");
			}
			return (long)(0 - magnitude);
		}
		if (magnitude > Int64.MaxValue)
		{
			throw Error(token, $"the int literal {token.Value} is out of range");
		}
		return (long)magnitude;
	}

	/// <summary>
	/// Parse a float literal bound or Inf
	/// </summary>
	/// <param name="minusToken">Leading '-' or null</param>
	/// <param name="token">Literal</param>
	/// <returns>Value of the literal</returns>
	private double ParseFloatBound(UhtVerseToken? minusToken, UhtVerseToken token)
	{
		double value;
		if (token.IsIdentifier("Inf"))
		{
			value = Double.PositiveInfinity;
		}
		else if (token.TokenType == UhtVerseTokenType.Number)
		{
			ReadOnlySpan<char> text = token.Value.Span;
			if (!text.ContainsAny('.', 'e', 'E'))
			{
				throw Error(token, "the 'where' clause is comparing a float to an integer literal");
			}
			if (!Double.TryParse(text, NumberStyles.AllowDecimalPoint | NumberStyles.AllowExponent, CultureInfo.InvariantCulture, out value))
			{
				throw Error(token, $"the float literal {token.Value} is invalid or has units");
			}
		}
		else
		{
			throw Error(token, $"expected a float literal or Inf but found {token.Describe()}");
		}
		return minusToken != null ? -value : value;
	}

	/// <summary>
	/// Skip all the tokens up to and including the brace that closes a type macro
	/// </summary>
	/// <param name="typeToken">The "type" token</param>
	private void SkipToClosingBrace(UhtVerseToken typeToken)
	{
		for (int depth = 0; ;)
		{
			UhtVerseToken token = _tokenReader.GetToken();
			if (token.IsEndOfFile())
			{
				throw Error(typeToken, "missing '}' at the end of the type macro");
			}
			if (token.IsOpener(out _))
			{
				++depth;
			}
			else if (token.IsCloser())
			{
				if (depth == 0)
				{
					if (!token.IsSymbol('}'))
					{
						throw Error(token, $"unexpected {token.Describe()} when a '}}' was expected");
					}
					return;
				}
				--depth;
			}
		}
	}

	/// <summary>
	/// Parse the remainder of a qualifier, "(/Path:)", where the opening parenthesis has been consumed
	/// </summary>
	/// <summary>
	/// Test to see if the tokens following an opening parenthesis are a qualifier, "/Path:)" or "local:)", instead of
	/// a parenthesized type.  The tokens are not consumed.
	/// </summary>
	/// <returns>True if a qualifier follows</returns>
	private bool IsQualifier()
	{
		using UhtVerseTokenSaveState saveState = new(_tokenReader);
		UhtVerseToken firstToken = _tokenReader.GetToken();
		return (firstToken.TokenType == UhtVerseTokenType.Path || firstToken.IsIdentifier()) && _tokenReader.PeekToken().IsSymbol(":)");
	}

	private UhtVerseTokenList ParseQualifier(UhtVerseToken openToken)
	{
		UhtVerseTokenList tokenList = new();
		UhtVerseToken pathToken = _tokenReader.GetToken();
		bool isValid = false;
		switch (pathToken.TokenType)
		{
			case UhtVerseTokenType.Path:
				isValid = UhtVerseTokenList.TryFromVerseName(pathToken.Value.ToString(), out tokenList);
				tokenList.QualifiedPathCount = tokenList.Tokens.Count;
				break;

			case UhtVerseTokenType.Identifier:
				// TODO - Add support for local qualifier
				isValid = pathToken.IsIdentifier("local");
				break;
		}
		_tokenReader.Require(":)");
		if (!isValid)
		{
			throw Error(openToken, "expected a qualifier of the form \"(/Path:)\" or \"(local:)\"");
		}
		return tokenList;
	}

	/// <summary>
	/// Parse a dotted name (module.name) and any arguments of a parametric type.  Only the final name
	/// is used, and since VNI erases the arguments of parametric types, the arguments are skipped.
	/// </summary>
	private UhtVerseTokenList ParseMemberName(UhtVerseTokenList tokenList)
	{
		int initialCount = tokenList.Tokens.Count;
		while (_tokenReader.TryOptional('.'))
		{
			tokenList.AddToken(_tokenReader.GetIdentifier());
		}
		if (initialCount != tokenList.Tokens.Count)
		{
			tokenList.DotCount = tokenList.Tokens.Count - initialCount + 1;
		}
		if (_tokenReader.TryPeekOptional('('))
		{
			_tokenReader.SkipBalanced(out _);
		}
		return tokenList;
	}

	/// <summary>
	/// Parse the class argument of a subtype, i.e. subtype(my_class)
	/// </summary>
	private UhtVerseVerseClassProperty? ParseSubtype(UhtObjectCppForm cppForm)
	{
		_tokenReader.Require('(');
		UhtVerseTokenList tokenList = new();
		UhtVerseToken token = _tokenReader.GetToken();
		if (token.IsSymbol('('))
		{
			tokenList = ParseQualifier(token);
			tokenList.AddToken(_tokenReader.GetIdentifier());
		}
		else if (!token.IsIdentifier())
		{
			throw Error(token, $"expected a class name but found {token.Describe()}");
		}
		else
		{
			tokenList.AddToken(token);
		}
		tokenList = ParseMemberName(tokenList);
		_tokenReader.Require(')');

		// A subtype is a type of types, so the argument is resolved as a type and not as a value.  Like VNI
		// (FNativeInterfaceWriter::WriteCppTypeStr), only a class gives the subtype forms (verse::subtype<c>).
		// Anything else, including type parameters (subtype(t) where t:type), interfaces, and built-in types
		// such as comparable, gives the corresponding plain form (verse::type).
		string name = tokenList.Tokens[^1].Value.ToString();
		if (tokenList.Tokens.Count == 1 && s_builtInTypeNames.Contains(name))
		{
			return new UhtVerseVerseClassProperty(_outerType, GetNonSubtypeForm(cppForm), null);
		}
		bool isTypeParameter = tokenList.Tokens.Count == 1 && _contextType.FindAlias(name, _verseSymbolTable.FindName(name)).IsSet;
		if (!isTypeParameter)
		{
			UhtVerseClass? classObj = FindType(tokenList) switch
			{
				UhtVerseClass foundClass => foundClass,

				// Type aliases are transparent (CAliasType::GetNormalType), so an alias of a class is the class.  This includes
				// aliases written as data (Alias := my_class).
				UhtVerseTypeAlias typeAlias => CreateAliasProperty(typeAlias, typeAlias.Value, tokenList.Tokens[^1]) is UhtVerseObjectProperty objectProperty ? objectProperty.Class : null,
				UhtVerseData dataTypeAlias => CreateAliasProperty(dataTypeAlias, dataTypeAlias.Value!.Value, tokenList.Tokens[^1]) is UhtVerseObjectProperty objectProperty ? objectProperty.Class : null,
				_ => null,
			};
			if (classObj != null && classObj.ClassKind == UhtVerseClassKind.Class)
			{
				return new UhtVerseVerseClassProperty(_outerType, cppForm, classObj);
			}
		}
		return new UhtVerseVerseClassProperty(_outerType, GetNonSubtypeForm(cppForm), null);
	}

	/// <summary>
	/// Built-in types from /Verse.org/Verse that the compiler creates by hand (CSemanticProgram::PopulateCoreAPI)
	/// and that aren't in the Verse symbol table
	/// </summary>
	private static readonly HashSet<string> s_builtInTypeNames = new(StringComparer.Ordinal)
	{
		"any", "comparable", "false", "true", "void", "logic", "int", "float", "rational", "char", "char32", "string", "type",
	};

	/// <summary>
	/// Return the form of a type reference that isn't a subtype for the given subtype form
	/// (i.e. verse::castable_type for verse::castable_subtype)
	/// </summary>
	private static UhtObjectCppForm GetNonSubtypeForm(UhtObjectCppForm cppForm) => cppForm switch
	{
		UhtObjectCppForm.VerseCastableSubtype => UhtObjectCppForm.VerseCastableType,
		UhtObjectCppForm.VerseConcreteSubtype => UhtObjectCppForm.VerseConcreteType,
		UhtObjectCppForm.VerseCastableConcreteSubtype => UhtObjectCppForm.VerseCastableConcreteType,
		_ => UhtObjectCppForm.VerseType,
	};

	/// <summary>
	/// Parse the type of a type parameter (i.e. "type" in success_result(success_type:type)) and return the property
	/// for a value of that parameter.  This matches VNI, which uses the positive type of the parameter's type
	/// (TypeVariable.GetPositiveType()->CTypeType.PositiveType() in FNativeInterfaceWriter::WriteCppTypeStr):
	/// <list type="bullet">
	/// <item><description>type, castable_type, concrete_type, castable_concrete_type: any value, so FVerseValue</description></item>
	/// <item><description>subtype(t), castable_subtype(t), concrete_subtype(t), castable_concrete_subtype(t): a value of t</description></item>
	/// </list>
	/// </summary>
	/// <returns>The property or null if a referenced type could not be found</returns>
	private UhtVerseProperty? ParseTypeParameterBound()
	{
		UhtVerseToken token = _tokenReader.GetToken();
		if (!token.IsIdentifier())
		{
			throw Error(token, $"expected the type of a type parameter but found {token.Describe()}");
		}

		UhtVerseProperty? property;
		switch (token.Value.ToString())
		{
			case "type":
			case "castable_type":
			case "concrete_type":
			case "castable_concrete_type":
				if (_tokenReader.PeekToken().IsSymbol('{'))
				{
					throw Error(token, "type parameters constrained by a type macro are not supported");
				}

				// The upper bound of an unconstrained type parameter is any
				property = new UhtVerseVerseValueProperty(_outerType, "any");
				break;

			case "subtype":
			case "castable_subtype":
			case "concrete_subtype":
			case "castable_concrete_subtype":
				_tokenReader.Require('(');
				property = ParseTypeExpression();
				if (property == null)
				{
					// The failure has already been logged and the rest of the bound wasn't consumed
					return null;
				}
				_tokenReader.Require(')');
				break;

			default:
				throw Error(token, $"the type of a type parameter must be a type or subtype but found \"{token.Value}\"");
		}

		if (!_hasErrors)
		{
			ref UhtVerseToken trailingToken = ref _tokenReader.PeekToken();
			if (!trailingToken.IsEndOfFile())
			{
				throw Error(trailingToken, $"unexpected {trailingToken.Describe()}");
			}
		}
		return property;
	}

	/// <summary>
	/// Create the property for a reference to a class, interface, structure or enumeration
	/// </summary>
	private UhtVerseProperty? CreateNamedProperty(UhtVerseTokenList tokenList)
	{

		// Look for a match with a parameter name
		// TODO: Add support for qualified names
		if (tokenList.Tokens.Count == 1)
		{
			string name = tokenList.Tokens[^1].Value.ToString();
			int nameIndex = _verseSymbolTable.FindName(name);
			if (nameIndex >= 0)
			{
				UhtVerseFindAliasResult result = _contextType.FindAlias(name, nameIndex);
				switch (result.Container)
				{
					case UhtVerseParameter:
						{
							// The name is a type parameter (i.e. success_type in success_result(success_type:type)).  Like VNI,
							// a value of a type parameter uses the upper bound of the parameter's type and not the type itself.
							// The outer type remains the definition being parsed so the property's outer type is the definition and
							// not the type declaring the parameter.  Names in the bound are resolved from the type declaring the
							// parameter, which isn't always a scope of the definition (i.e. the result type of a function used as a type).
							UhtVerseExpression type = result.Expression!.Value;
							UhtVerseType boundContextType = result.DeclaringType ?? _contextType;
							UhtVersePropertyFactory boundParser = new(this, _verseSymbolTable, _resolvingAliases, _outerType, boundContextType, type.Text, type.LineNumber);
							return boundParser.ParseTypeParameterBound();
						}

					case UhtVerseData verseData:
						return CreateAliasProperty(verseData, result.Expression!.Value, tokenList.Tokens[^1]);

					case null:
						break;

					default:
						throw new UhtIceException("Unexpected alias result type");
				}
			}
		}

		return FindType(tokenList) switch
		{
			null => null,
			UhtVerseEnum enumObj => new UhtVerseEnumProperty(_outerType, enumObj),
			UhtVerseClass classObj when classObj.TypeKind == UhtVerseTypeKind.Struct => new UhtVerseStructProperty(_outerType, classObj),
			UhtVerseClass classObj when classObj.TypeKind == UhtVerseTypeKind.Interface => new UhtVerseObjectProperty(_outerType, UhtObjectCppForm.TInterfaceInstance, classObj, false),
			UhtVerseClass classObj => new UhtVerseObjectProperty(_outerType, UhtObjectCppForm.NativeObject, classObj, true),
			UhtVerseTypeAlias typeAlias => CreateAliasProperty(typeAlias, typeAlias.Value, tokenList.Tokens[^1]),
			UhtVerseData dataTypeAlias => CreateAliasProperty(dataTypeAlias, dataTypeAlias.Value!.Value, tokenList.Tokens[^1]),
			UhtVerseFunction function => CreateFunctionTypeProperty(function, tokenList.Tokens[^1]),
			_ => throw Error(tokenList.Tokens[^1], $"the Verse type \"{tokenList.Tokens[^1].Value}\" is not a class, interface, struct, or enum"),
		};
	}

	/// <summary>
	/// Create the property for a function used as a type, i.e. X:TestNativeFunctionAsType for
	/// TestNativeFunctionAsType(X:int)&lt;closed&gt;&lt;computes&gt;:string.  Like the compiler (MaybeFunctionTypes), the
	/// type's values are those of the function's result.
	/// </summary>
	/// <param name="function">Function used as a type</param>
	/// <param name="token">Token referencing the function, used for messages</param>
	/// <returns>The property or null if the type isn't supported</returns>
	/// <exception cref="UhtException">Thrown if the function can't be used as a type</exception>
	private UhtVerseProperty? CreateFunctionTypeProperty(UhtVerseFunction function, UhtVerseToken token)
	{
		// The compiler (MaybeFunctionTypes) only supports <closed> functions limited to <computes>, <reads>, and <dictates>
		const UhtVerseEffectSet AllowedEffects = UhtVerseEffectSet.Diverges | UhtVerseEffectSet.Reads | UhtVerseEffectSet.Dictates;
		UhtVerseEffectSet? effects = function.Effects.ToEffectSet(UhtVerseEffectSet.FunctionDefault);
		if (effects == null || (effects.Value & ~AllowedEffects) != UhtVerseEffectSet.None)
		{
			throw Error(token, $"the function \"{function.Name}\" can only be used as a type if its effects are limited to <computes>, <reads>, and <dictates>");
		}
		if (function.ReturnType == null || function.ReturnType.Value.Text.Equals("void", StringComparison.Ordinal))
		{
			throw Error(token, $"the function \"{function.Name}\" can only be used as a type if it has a result");
		}

		// The type accepts values of the parameters, but its values are of the result type, so the result type is what VNI
		// stores, i.e. UE_VERSE_FIELD((TVal<verse::string>), __VerseOnly_X, ({})).  Names in the result resolve from the function.
		return CreateAliasProperty(function, function.ReturnType.Value, token);
	}

	/// <summary>
	/// Create the property for the type referenced by a type alias.  Errors in the alias's type are logged against
	/// the alias.
	/// </summary>
	/// <param name="typeAlias">Type alias being referenced</param>
	/// <param name="expression">Expression of the alias</param>
	/// <param name="token">Token referencing the alias, used for messages</param>
	/// <returns>The property or null if the type isn't supported</returns>
	/// <exception cref="UhtException">Thrown if the alias refers to itself</exception>
	private UhtVerseProperty? CreateAliasProperty(UhtVerseType typeAlias, UhtVerseExpression expression, UhtVerseToken token)
	{
		_resolvingAliases ??= [];
		if (!_resolvingAliases.Add(typeAlias))
		{
			throw Error(token, $"the type alias \"{typeAlias.Name}\" refers to itself");
		}
		try
		{
			return CreatePropertyInternal(this, _verseSymbolTable, _resolvingAliases, _outerType, typeAlias, expression.Text, expression.LineNumber);
		}
		finally
		{
			_resolvingAliases.Remove(typeAlias);
		}
	}

	private UhtVerseType? FindType(UhtVerseTokenList tokenList)
	{
		return _verseSymbolTable.FindType(_contextType, UhtVerseFindOptions.TypesMask, tokenList, this, MessageLineNumber);
	}

	private UhtException Error(UhtVerseToken token, string message)
	{
		return new UhtException(this, token.InputLine, $"Verse type \"{_text}\": {message}");
	}

	#region IUhtMessageSite implementation
	/// <inheritdoc/>
	public string? MessageFilePath => _messageSite.MessageFilePath;

	/// <inheritdoc/>
	public int MessageLineNumber => _messageSite.MessageLineNumber;

	/// <inheritdoc/>
	public void AddMessage(UhtMessage message)
	{
		switch (message.MessageType)
		{
			case UhtMessageType.Error:
			case UhtMessageType.Ice:
				_hasErrors = true;
				break;

			case UhtMessageType.Warning:
				if (_contextType.Session.WarningsAsErrors)
				{
					_hasErrors = true;
				}
				break;

			case UhtMessageType.Info:
			case UhtMessageType.Trace:
			case UhtMessageType.Deprecation:
				break;
		}

		_messageSite.AddMessage(message);
	}
	#endregion
}
