// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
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
static class UhtVersePropertyFactory
{
	extension(UhtVerseData data)
	{
		/// <summary>
		/// Create the property for the type of a Verse data definition
		/// </summary>
		/// <param name="verseSymbolTable">Verse symbol table</param>
		/// <returns>The property, or null if the type isn't supported.  Errors are logged against the data definition.</returns>
		public UhtVerseProperty? CreateProperty(IUhtReadOnlyVerseSymbolTable verseSymbolTable)
		{
			if (data.Type == null)
			{
				data.LogError($"Verse data definition \"{data.Name}\" does not have a type");
				return null;
			}
			return CreateProperty(data.Type.Value, verseSymbolTable, data, data);
		}
	}

	/// <summary>
	/// Create a property from a Verse type expression
	/// </summary>
	/// <param name="type">Verse type expression</param>
	/// <param name="verseSymbolTable">Verse symbol table</param>
	/// <param name="outerType">Verse definition containing the type.</param>
	/// <param name="contextType">Verse definition containing the type.  Used for messages and to resolve type names.</param>
	/// <returns>The property, or null if the type isn't supported.  Errors are logged against the outerType.</returns>
	public static UhtVerseProperty? CreateProperty(UhtVerseExpression type, IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseType outerType, UhtVerseType contextType)
	{
		try
		{
			TypeParser parser = new(type, verseSymbolTable, outerType, contextType);
			return parser.ParseTopLevel();
		}
		catch (UhtException e)
		{
			outerType.SourceFile.AddMessage(e.UhtMessage);
			return null;
		}
	}

	private sealed class TypeParser(UhtVerseExpression type, IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseType outerType, UhtVerseType contextType)
	{
		private readonly UhtVerseTokenBufferReader _tokenReader = new(outerType, type.Text.Memory);

		public UhtVerseProperty? ParseTopLevel()
		{
			UhtVerseProperty? property = ParseType();
			ref UhtVerseToken token = ref _tokenReader.PeekToken();
			if (!token.IsEndOfFile())
			{
				throw Error(token, token.IsSymbol("->") ? "function types are not supported" : $"unexpected {token.Describe()}");
			}
			return property;
		}

		private UhtVerseProperty? ParseType()
		{
			UhtVerseToken token = _tokenReader.GetToken();

			// ?t
			if (token.IsSymbol('?'))
			{
				UhtVerseProperty? valueProperty = ParseType();
				return valueProperty != null ? new UhtVerseOptionalProperty(outerType, valueProperty) : null;
			}

			// []t or [k]v
			if (token.IsSymbol('['))
			{
				if (_tokenReader.TryOptional(']'))
				{
					UhtVerseProperty? valueProperty = ParseType();
					return valueProperty != null ? new UhtVerseArrayProperty(outerType, valueProperty) : null;
				}
				else
				{
					UhtVerseProperty? keyProperty = ParseType();
					_tokenReader.Require(']');
					UhtVerseProperty? valueProperty = ParseType();
					return keyProperty != null && valueProperty != null ? new UhtVerseMapProperty(outerType, keyProperty, valueProperty) : null;
				}
			}

			// (/Path:)name
			if (token.IsSymbol('('))
			{
				UhtVerseTokenList tokenList = ParseQualifier(token);
				tokenList = ParseMemberName(tokenList);
				return CreateNamedProperty(tokenList);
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
					return new UhtVerseBoolProperty(outerType);

				case "int":
					return new UhtVerseInt64Property(outerType);

				case "float":
					return new UhtVerseDoubleProperty(outerType);

				case "char":
					return new UhtVerseByteProperty(outerType, UhtByteCppForm.Utf8Char);

				case "char32":
					return new UhtVerseIntProperty(outerType, UhtIntProperty.UhtIntCppForm.Utf32Char);

				case "string":
					return new UhtVerseVerseStringProperty(outerType);

				case "any":
				case "comparable":
					return new UhtVerseVerseValueProperty(outerType);

				case "type":
					return _tokenReader.TryOptional('{') ? ParseTypeMacro(token) : new UhtVerseVerseClassProperty(outerType, UhtObjectCppForm.VerseType, null);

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
						UhtVerseProperty? valueProperty = ParseType();
						_tokenReader.Require(')');
						return valueProperty != null ? new UhtVerseArrayProperty(outerType, valueProperty) : null;
					}

				case "weak_map":
					{
						_tokenReader.Require('(');
						UhtVerseProperty? keyProperty = ParseType();
						_tokenReader.Require(',');
						UhtVerseProperty? valueProperty = ParseType();
						_tokenReader.Require(')');
						return keyProperty != null && valueProperty != null ? new UhtVerseMapProperty(outerType, keyProperty, valueProperty) : null;
					}

				case "rational":
					return new UhtVerseRationalProperty(outerType);

				case "tuple":
					{
						UhtVerseTupleProperty tupleProperty = new(outerType);
						_tokenReader.Require('(');
						if (!_tokenReader.TryOptional(')'))
						{
							while (true)
							{
								UhtVerseProperty? childType = ParseType();
								if (childType == null)
								{
									return null;
								}
								tupleProperty.Types.Add(childType);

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

				case "void":
				case "true":
				case "false":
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
				SkipToClosingBrace(typeToken);
				return property;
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
				returnProperty = ParseType();
				if (returnProperty == null)
				{
					return null;
				}
			}

			UhtVerseVerseFunctionProperty functionProperty = new(outerType, effects, returnProperty);
			foreach (UhtVerseParameter parameter in parameters)
			{
				if (parameter.Type == null)
				{
					throw Error(typeToken, $"the parameter \"{parameter.Text}\" in the type macro must have a type");
				}

				// Parse the parameter type with its line number relative to the source file
				UhtVerseExpression parameterType = parameter.Type.Value;
				TypeParser parameterParser = new(new(parameterType.Text, type.LineNumber + parameterType.LineNumber - 1, parameterType.InputStartPos), verseSymbolTable, outerType, contextType);
				UhtVerseProperty? parameterProperty = parameterParser.ParseTopLevel();
				if (parameterProperty == null)
				{
					return null;
				}

				// Named parameters are optional (?X:t = default)
				functionProperty.AddParameter(parameter.IsNamed ? new UhtVerseOptionalProperty(outerType, parameterProperty) : parameterProperty);
			}
			return functionProperty;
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
		private UhtVerseTokenList ParseQualifier(UhtVerseToken openToken)
		{
			UhtVerseToken pathToken = _tokenReader.GetToken();
			if (pathToken.TokenType != UhtVerseTokenType.Path)
			{
				throw Error(openToken, "expected a qualifier of the form \"(/Path:)\"");
			}
			_tokenReader.Require(':');
			_tokenReader.Require(')');
			if (!UhtVerseTokenList.TryFromVerseName(pathToken.Value.ToString(), out UhtVerseTokenList tokens))
			{
				throw Error(openToken, "expected a qualifier of the form \"(/Path:)\"");
			}
			return tokens;
		}

		/// <summary>
		/// Parse a dotted name (module.name) and any arguments of a parametric type.  Only the final name
		/// is used, and since VNI erases the arguments of parametric types, the arguments are skipped.
		/// </summary>
		private UhtVerseTokenList ParseMemberName(UhtVerseTokenList tokenList)
		{
			while (_tokenReader.TryOptional('.'))
			{
				tokenList.AddToken(_tokenReader.GetIdentifier());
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
		private UhtVerseVerseClassProperty ParseSubtype(UhtObjectCppForm cppForm)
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

			if (FindType(tokenList) is not UhtVerseClass classObj)
			{
				throw Error(tokenList.Tokens[^1], $"the argument of a subtype must be a class, \"{tokenList.Tokens[^1].Value}\" is not a class");
			}
			return new UhtVerseVerseClassProperty(outerType, cppForm, classObj);
		}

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
		public UhtVerseProperty? ParseTypeParameterBound()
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
					property = new UhtVerseVerseValueProperty(outerType);
					break;

				case "subtype":
				case "castable_subtype":
				case "concrete_subtype":
				case "castable_concrete_subtype":
					_tokenReader.Require('(');
					property = ParseType();
					_tokenReader.Require(')');
					break;

				default:
					throw Error(token, $"the type of a type parameter must be a type or subtype but found \"{token.Value}\"");
			}

			ref UhtVerseToken trailingToken = ref _tokenReader.PeekToken();
			if (!trailingToken.IsEndOfFile())
			{
				throw Error(trailingToken, $"unexpected {trailingToken.Describe()}");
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
				int nameIndex = verseSymbolTable.FindName(tokenList.Tokens[^1].Value.ToString());
				if (nameIndex >= 0)
				{
					if (TryFindParameter(nameIndex, out UhtVerseParameter? foundParameter) && foundParameter.Type != null)
					{
						// The name is a type parameter (i.e. success_type in success_result(success_type:type)).  Like VNI,
						// a value of a type parameter uses the upper bound of the parameter's type and not the type itself.
						// The context remains the definition being parsed so the property's outer type is the definition and
						// not the type declaring the parameter.  The definition is contained by the type declaring the parameter,
						// so names in the bound still resolve.
						TypeParser boundParser = new(foundParameter.Type.Value, verseSymbolTable, outerType, outerType);
						return boundParser.ParseTypeParameterBound();
					}
				}
			}

			return FindType(tokenList) switch
			{
				null => null,
				UhtVerseEnum enumObj => new UhtVerseEnumProperty(outerType, enumObj),
				UhtVerseClass classObj when classObj.TypeKind == UhtVerseTypeKind.Struct => new UhtVerseStructProperty(outerType, UhtStructCppForm.Struct, classObj),
				UhtVerseClass classObj when classObj.TypeKind == UhtVerseTypeKind.Interface => new UhtVerseObjectProperty(outerType, UhtObjectCppForm.TInterfaceInstance, classObj, false),
				UhtVerseClass classObj => new UhtVerseObjectProperty(outerType, UhtObjectCppForm.NativeObject, classObj, true),
				UhtVerseTypeAlias typeAlias => CreateProperty(typeAlias.Value, verseSymbolTable, outerType, typeAlias),
				_ => throw Error(tokenList.Tokens[^1], $"the Verse type \"{tokenList.Tokens[^1].Value}\" is not a class, interface, struct, or enum"),
			};
		}

		private UhtVerseType? FindType(UhtVerseTokenList tokenList)
		{
			return verseSymbolTable.FindType(contextType, UhtVerseFindOptions.TypesMask, tokenList, contextType, contextType.LineNumber);
		}

		private UhtException Error(UhtVerseToken token, string message)
		{
			return new UhtException(contextType, type.LineNumber + token.InputLine - 1, $"Verse type \"{type.Text}\": {message}");
		}

		private bool TryFindParameter(int nameIndex, [NotNullWhen(true)] out UhtVerseParameter? foundParameter)
		{
			for (UhtVerseType? outer = contextType; outer != null; outer = outer.Outer)
			{
				if (outer is UhtVerseClass verseClass)
				{
					if (verseClass.TypeParameters != null)
					{
						foreach (UhtVerseParameter parameter in verseClass.TypeParameters)
						{
							if (parameter.NameIndex == nameIndex)
							{
								foundParameter = parameter;
								return true;
							}
						}
					}
				}
			}
			foundParameter = null;
			return false;
		}
	}
}
