// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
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
			return CreateProperty(verseSymbolTable, data.Type.Value, data, data);
		}
	}

	extension(UhtVerseFunction function)
	{
		/// <summary>
		/// Create the property for the function's parameter.
		/// </summary>
		/// <param name="verseSymbolTable">Verse symbol table</param>
		/// <param name="parameter">The parameter being considered</param>
		/// <returns>The property, or null if the type isn't supported.  Errors are logged against the data definition.</returns>
		public UhtVerseProperty? CreateProperty(IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseParameter parameter)
		{
			if (parameter.Type == null)
			{
				function.LogError($"Verse parameter \"{parameter.Name}\" does not have a type");
				return null;
			}

			// A where clause (i.e. Values:[]t where t:type) declares type variables and isn't part of the type.  Strip off the where clause
			(StringView typeText, StringView? _) = UhtVerseTypeParts.SplitWhereClause(parameter.Type.Value.Text);
			UhtVerseExpression type = new(typeText, parameter.Type.Value.LineNumber, parameter.Type.Value.InputStartPos);

			UhtVerseProperty? property = CreateProperty(verseSymbolTable, type, function, function);
			if (property != null && parameter.IsNamed)
			{
				property = new UhtVerseOptionalProperty(function, property);
			}
			return property;
		}

		/// <summary>
		/// Create a property for the given expression
		/// </summary>
		/// <param name="verseSymbolTable">Verse symbol table</param>
		/// <param name="expression">Source expression for the property.</param>
		/// <returns>The property or null if the type isn't supported</returns>
		public UhtVerseProperty? CreateProperty(IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseExpression expression)
		{
			return CreateProperty(verseSymbolTable, expression, function, function);
		}
	}

	/// <summary>
	/// Create a property from a Verse type expression
	/// </summary>
	/// <param name="verseSymbolTable">Verse symbol table</param>
	/// <param name="type">Verse type expression</param>
	/// <param name="outerType">Verse definition containing the type.</param>
	/// <param name="contextType">Verse definition containing the type.  Used for messages and to resolve type names.</param>
	/// <returns>The property, or null if the type isn't supported.  Errors are logged against the outerType.</returns>
	public static UhtVerseProperty? CreateProperty(IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseExpression type, UhtVerseType outerType, UhtVerseType contextType)
	{
		return CreateProperty(verseSymbolTable, type, outerType, contextType, []);
	}

	/// <summary>
	/// Create a property from a Verse type expression
	/// </summary>
	/// <param name="verseSymbolTable">Verse symbol table</param>
	/// <param name="type">Verse type expression</param>
	/// <param name="outerType">Verse definition containing the type.</param>
	/// <param name="contextType">Verse definition containing the type.  Used for messages and to resolve type names.</param>
	/// <param name="resolvingAliases">Type aliases currently being resolved, used to detect aliases that refer to themselves</param>
	/// <returns>The property, or null if the type isn't supported.  Errors are logged against the outerType.</returns>
	private static UhtVerseProperty? CreateProperty(IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseExpression type, UhtVerseType outerType, UhtVerseType contextType, HashSet<UhtVerseTypeAlias> resolvingAliases)
	{
		try
		{
			TypeParser parser = new(type, verseSymbolTable, outerType, contextType, resolvingAliases);
			return parser.ParseTopLevel();
		}
		catch (UhtException e)
		{
			outerType.SourceFile.AddMessage(e.UhtMessage);
			return null;
		}
	}

	private sealed class TypeParser(UhtVerseExpression type, IUhtReadOnlyVerseSymbolTable verseSymbolTable, UhtVerseType outerType, UhtVerseType contextType, HashSet<UhtVerseTypeAlias> resolvingAliases)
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

				case "castable_type":
					return new UhtVerseVerseClassProperty(outerType, UhtObjectCppForm.VerseCastableType, null);

				case "concrete_type":
					return new UhtVerseVerseClassProperty(outerType, UhtObjectCppForm.VerseConcreteType, null);

				case "castable_concrete_type":
					return new UhtVerseVerseClassProperty(outerType, UhtObjectCppForm.VerseCastableConcreteType, null);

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
					return new UhtVerseBuiltInEnumProperty(outerType, false);

				case "true":
					return new UhtVerseBuiltInEnumProperty(outerType, true);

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
				TypeParser parameterParser = new(new(parameterType.Text, type.LineNumber + parameterType.LineNumber - 1, parameterType.InputStartPos), verseSymbolTable, outerType, contextType, resolvingAliases);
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
		private UhtVerseProperty? ParseSubtype(UhtObjectCppForm cppForm)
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
				return new UhtVerseVerseClassProperty(outerType, GetNonSubtypeForm(cppForm), null);
			}
			bool isTypeParameter = tokenList.Tokens.Count == 1 && TryFindParameter(name, verseSymbolTable.FindName(name), out _);
			if (!isTypeParameter)
			{
				UhtVerseClass? classObj = FindType(tokenList) switch
				{
					UhtVerseClass foundClass => foundClass,

					// Type aliases are transparent (CAliasType::GetNormalType), so an alias of a class is the class
					UhtVerseTypeAlias typeAlias => CreateAliasProperty(typeAlias, tokenList.Tokens[^1]) is UhtVerseObjectProperty objectProperty ? objectProperty.Class : null,
					_ => null,
				};
				if (classObj != null && classObj.ClassKind == UhtVerseClassKind.Class)
				{
					return new UhtVerseVerseClassProperty(outerType, cppForm, classObj);
				}
			}
			return new UhtVerseVerseClassProperty(outerType, GetNonSubtypeForm(cppForm), null);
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
				string name = tokenList.Tokens[^1].Value.ToString();
				int nameIndex = verseSymbolTable.FindName(name);
				if (nameIndex >= 0)
				{
					if (TryFindParameter(name, nameIndex, out UhtVerseExpression? foundParameter))
					{
						// The name is a type parameter (i.e. success_type in success_result(success_type:type)).  Like VNI,
						// a value of a type parameter uses the upper bound of the parameter's type and not the type itself.
						// The context remains the definition being parsed so the property's outer type is the definition and
						// not the type declaring the parameter.  The definition is contained by the type declaring the parameter,
						// so names in the bound still resolve.
						TypeParser boundParser = new(foundParameter.Value, verseSymbolTable, outerType, outerType, resolvingAliases);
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
				UhtVerseTypeAlias typeAlias => CreateAliasProperty(typeAlias, tokenList.Tokens[^1]),
				_ => throw Error(tokenList.Tokens[^1], $"the Verse type \"{tokenList.Tokens[^1].Value}\" is not a class, interface, struct, or enum"),
			};
		}

		/// <summary>
		/// Create the property for the type referenced by a type alias.  Errors in the alias's type are logged against
		/// the alias.
		/// </summary>
		/// <param name="typeAlias">Type alias being referenced</param>
		/// <param name="token">Token referencing the alias, used for messages</param>
		/// <returns>The property or null if the type isn't supported</returns>
		/// <exception cref="UhtException">Thrown if the alias refers to itself</exception>
		private UhtVerseProperty? CreateAliasProperty(UhtVerseTypeAlias typeAlias, UhtVerseToken token)
		{
			if (!resolvingAliases.Add(typeAlias))
			{
				throw Error(token, $"the type alias \"{typeAlias.Name}\" refers to itself");
			}
			try
			{
				return CreateProperty(verseSymbolTable, typeAlias.Value, outerType, typeAlias, resolvingAliases);
			}
			finally
			{
				resolvingAliases.Remove(typeAlias);
			}
		}

		private UhtVerseType? FindType(UhtVerseTokenList tokenList)
		{
			return verseSymbolTable.FindType(contextType, UhtVerseFindOptions.TypesMask, tokenList, contextType, contextType.LineNumber);
		}

		private UhtException Error(UhtVerseToken token, string message)
		{
			return new UhtException(contextType, type.LineNumber + token.InputLine - 1, $"Verse type \"{type.Text}\": {message}");
		}

		/// <summary>
		/// Find the type parameter with the given name in the types containing the type being parsed.  Type parameters
		/// are declared by parametric classes (success_result(success_type:type)), by functions as explicit type
		/// parameters (FromJson(:string, t:type):t), and by where clauses in function parameters
		/// (FromJson(:string, :[]subtype(t) where t:type):[]?t).
		/// </summary>
		/// <param name="name">Name of the type parameter</param>
		/// <param name="nameIndex">Index of the name in the symbol table</param>
		/// <param name="foundParameter">The type parameter.  The type is the bound of the type parameter.</param>
		/// <returns>True if found</returns>
		private bool TryFindParameter(string name, int nameIndex, [NotNullWhen(true)] out UhtVerseExpression? foundParameter)
		{
			for (UhtVerseType? outer = contextType; outer != null; outer = outer.Outer)
			{
				if (outer is UhtVerseFunction verseFunction && TryFindFunctionTypeParameter(verseFunction, name, out foundParameter))
				{
					return true;
				}
				if (outer is UhtVerseClass verseClass)
				{
					if (verseClass.TypeParameters != null)
					{
						foreach (UhtVerseParameter parameter in verseClass.TypeParameters)
						{
							if (parameter.NameIndex == nameIndex && parameter.Type != null)
							{
								foundParameter = parameter.Type.Value;
								return true;
							}
						}
					}
				}
			}
			foundParameter = null;
			return false;
		}

		/// <summary>
		/// Find a type parameter declared by a function, either as an explicit type parameter (t:type) or in a where
		/// clause of a parameter (Values:[]t where t:type, u:subtype(t)).
		/// </summary>
		/// <param name="function">Function being searched</param>
		/// <param name="name">Name of the type parameter</param>
		/// <param name="foundParameter">The type parameter.  The type is the bound of the type parameter.</param>
		/// <returns>True if found</returns>
		private static bool TryFindFunctionTypeParameter(UhtVerseFunction function, string name, [NotNullWhen(true)] out UhtVerseExpression? foundParameter)
		{
			// The receiver of an extension method can also declare type variables, i.e. (InInstance:t where t:castable_subtype(any)).F()
			IEnumerable<UhtVerseParameter> parameters = function.Receiver != null ? function.Parameters.Prepend(function.Receiver) : function.Parameters;
			foreach (UhtVerseParameter parameter in parameters)
			{
				if (parameter.Type == null)
				{
					continue;
				}
				UhtVerseExpression type = parameter.Type.Value;
				UhtVerseTypeParts typeParts = new(type.Text);

				// Explicit type parameter
				if (name.Equals(parameter.Name, StringComparison.Ordinal) && typeParts.Type.Span.IsVerseTypeType())
				{
					foundParameter = new UhtVerseExpression(new StringView(typeParts.Type), type.LineNumber, type.InputStartPos);
					return true;
				}

				// Type variables declared by a where clause, each of the form name:bound
				if (typeParts.TypeVariables != null)
				{
					foreach (UhtVerseWhereTypeVariable whereParameter in typeParts.TypeVariables)
					{
						if (whereParameter.Name.Equals(name, StringComparison.Ordinal))
						{
							foundParameter = new(whereParameter.Type, type.LineNumber, type.InputEndPos);
							return true;
						}
					}
				}
			}
			foundParameter = null;
			return false;
		}
	}
}
