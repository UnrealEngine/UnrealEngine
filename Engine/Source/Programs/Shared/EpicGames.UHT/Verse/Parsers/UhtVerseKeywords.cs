// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Tables;
using EpicGames.UHT.Verse.Tokenizer;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Verse.Parsers;

/// <summary>
/// Keyword handlers for the type macros found on the right side of definitions
/// </summary>
[UnrealHeaderTool]
public static class UhtVerseKeywords
{
	#region Keywords
	[UhtVerseKeyword(Extends = UhtVerseTableNames.Default, Keyword = "class")]
	[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
	[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
	[SuppressMessage("Performance", "CA1859:Use concrete types when possible for improved performance", Justification = "The return type is fixed by UhtVerseKeywordDelegate")]
	private static UhtVerseType? ClassKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token)
	{
		return ParseClass(scope, header, UhtVerseClassKind.Class);
	}

	[UhtVerseKeyword(Extends = UhtVerseTableNames.Default, Keyword = "struct")]
	[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
	[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
	[SuppressMessage("Performance", "CA1859:Use concrete types when possible for improved performance", Justification = "The return type is fixed by UhtVerseKeywordDelegate")]
	private static UhtVerseType? StructKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token)
	{
		return ParseClass(scope, header, UhtVerseClassKind.Struct);
	}

	[UhtVerseKeyword(Extends = UhtVerseTableNames.Default, Keyword = "interface")]
	[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
	[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
	[SuppressMessage("Performance", "CA1859:Use concrete types when possible for improved performance", Justification = "The return type is fixed by UhtVerseKeywordDelegate")]
	private static UhtVerseType? InterfaceKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token)
	{
		return ParseClass(scope, header, UhtVerseClassKind.Interface);
	}

	[UhtVerseKeyword(Extends = UhtVerseTableNames.Default, Keyword = "union")]
	[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
	[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
	[SuppressMessage("Performance", "CA1859:Use concrete types when possible for improved performance", Justification = "The return type is fixed by UhtVerseKeywordDelegate")]
	private static UhtVerseType? UnionKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token)
	{
		return ParseClass(scope, header, UhtVerseClassKind.Union);
	}

	[UhtVerseKeyword(Extends = UhtVerseTableNames.Default, Keyword = "enum")]
	[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
	[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
	[SuppressMessage("Performance", "CA1859:Use concrete types when possible for improved performance", Justification = "The return type is fixed by UhtVerseKeywordDelegate")]
	private static UhtVerseType? EnumKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token)
	{
		IUhtVerseTokenReader tokenReader = scope.TokenReader;
		string what = tokenReader.GetToken().Value.ToString();

		UhtVerseEnum enumType = new(scope.ScopeType, header.Name, header.NameLineNumber);
		if (!scope.FileParser.TokenReader.ParseSpecifiers(enumType.MacroSpecifiers))
		{
			return null;
		}
		scope.AddType(enumType, header);
		scope.FileParser.Tables.ApplySpecifiers(enumType, UhtVerseTableNames.EnumMacro, enumType.MacroSpecifiers);
		scope.FileParser.ParseBody(enumType, UhtVerseTableNames.Class, scope.Block, what, ParseEnumerator);
		return enumType;
	}

	[UhtVerseKeyword(Extends = UhtVerseTableNames.Module, Keyword = "module")]
	[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
	[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
	[SuppressMessage("Performance", "CA1859:Use concrete types when possible for improved performance", Justification = "The return type is fixed by UhtVerseKeywordDelegate")]
	private static UhtVerseType? ModuleKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token)
	{
		IUhtVerseTokenReader tokenReader = scope.TokenReader;
		string what = tokenReader.GetToken().Value.ToString();

		UhtVerseModulePart module = new(UhtVerseModuleKind.Module, scope.ScopeType, header.Name, header.NameLineNumber);
		if (!scope.FileParser.TokenReader.ParseSpecifiers(module.MacroSpecifiers))
		{
			return null;
		}
		scope.AddType(module, header);
		scope.FileParser.Tables.ApplySpecifiers(module, UhtVerseTableNames.ModuleMacro, module.MacroSpecifiers);
		scope.FileParser.ParseBody(module, UhtVerseTableNames.Module, scope.Block, what);
		return module;
	}

	// Conditional compilation macros whose contents are hoisted into the enclosing scope.
	// See HackVerseVMFilterInternal in Runtime/VerseCompiler/Private/uLang/Toolchain/Toolchain.cpp
	[UhtVerseKeyword(Extends = UhtVerseTableNames.Element, Keyword = "bp_vm_only")]
	[UhtVerseKeyword(Extends = UhtVerseTableNames.Element, Keyword = "verse_vm_only")]
	[UhtVerseKeyword(Extends = UhtVerseTableNames.Element, Keyword = "verse_vm_todo")]
	[UhtVerseKeyword(Extends = UhtVerseTableNames.Element, Keyword = "strict_only")]
	[UhtVerseKeyword(Extends = UhtVerseTableNames.Element, Keyword = "lenient_only")]
	[UhtVerseKeyword(Extends = UhtVerseTableNames.Element, Keyword = "auto_qualify_todo")]
	[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
	[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
	private static UhtVerseType? ConditionalMacroKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token)
	{
		IUhtVerseTokenReader tokenReader = scope.TokenReader;
		string name = tokenReader.GetToken().Value.ToString();
		ref UhtVerseToken next = ref tokenReader.PeekToken();
		bool isBlock = next.IsSymbol('{')
			? !next.IsFirstOnLine || tokenReader.IsInBlock(next, scope.Block)
			: !next.IsFirstOnLine && ((next.IsSymbol(':') && next.IsLastOnLine) || (next.IsSymbol('.') && next.HasTrailingSpace));
		if (!isBlock || header.Attributes.Count > 0)
		{
			return null;
		}

		scope.FileParser.PushConditionalMacro(name);
		try
		{
			scope.FileParser.ParseBody(scope.ScopeType, scope.KeywordTableName, scope.Block, name);
		}
		finally
		{
			scope.FileParser.PopConditionalMacro();
		}
		return scope.ScopeType;
	}

	[UhtVerseKeyword(Extends = UhtVerseTableNames.Default, Keyword = "type")]
	[SuppressMessage("Style", "IDE0051:Remove unused private members", Justification = "Attribute accessed method")]
	[SuppressMessage("Style", "IDE0060:Remove unused parameter", Justification = "Attribute accessed method")]
	[SuppressMessage("Performance", "CA1859:Use concrete types when possible for improved performance", Justification = "The return type is fixed by UhtVerseKeywordDelegate")]
	private static UhtVerseType? TypeKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, ref UhtVerseToken token)
	{
		// Only "type{...}" defines a type alias.  Otherwise "type" is a value.
		IUhtVerseTokenReader tokenReader = scope.TokenReader;
		bool isTypeMacro;
		using (UhtVerseTokenSaveState saveState = new(tokenReader))
		{
			tokenReader.ConsumeToken();
			isTypeMacro = tokenReader.PeekToken().IsSymbol('{');
		}
		if (!isTypeMacro)
		{
			return null;
		}

		UhtVerseExpression? value = tokenReader.SkipExpression(scope.Block);
		if (value == null)
		{
			return null;
		}
		UhtVerseTypeAlias typeAlias = new(scope.ScopeType, header.Name, header.NameLineNumber) { Value = value.Value };
		scope.AddType(typeAlias, header);
		return typeAlias;
	}
	#endregion

	/// <summary>
	/// Parse a class, struct, or interface.  The current token must be the macro keyword.
	/// </summary>
	/// <param name="scope">Current parsing scope</param>
	/// <param name="header">Parsed left side of the definition</param>
	/// <param name="classKind">Kind of class</param>
	/// <returns>The parsed class or null if the text isn't a class definition</returns>
	public static UhtVerseClass? ParseClass(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, UhtVerseClassKind classKind)
	{
		// Invoke := [Specs] (Paren [Specs] (Block | Do) | Block [[Specs] Do])
		IUhtVerseTokenReader tokenReader = scope.TokenReader;
		string what = tokenReader.GetToken().Value.ToString();

		UhtVerseClass classType = new(scope.ScopeType, header.Name, header.NameLineNumber, classKind)
		{
			TypeParameters = header.Parameters,
		};
		if (!scope.FileParser.TokenReader.ParseSpecifiers(classType.MacroSpecifiers))
		{
			return null;
		}
		if (tokenReader.PeekToken().IsSymbol('('))
		{
			if (!ParseBases(tokenReader, classType.Bases) || !scope.FileParser.TokenReader.ParseSpecifiers(classType.MacroSpecifiers))
			{
				return null;
			}
		}

		scope.AddType(classType, header);
		scope.FileParser.Tables.ApplySpecifiers(classType, UhtVerseTableNames.ClassMacro, classType.MacroSpecifiers);
		scope.FileParser.ParseBody(classType, UhtVerseTableNames.Class, scope.Block, what);
		return classType;
	}

	private static bool ParseBases(IUhtVerseTokenReader tokenReader, List<UhtVerseExpression> bases)
	{
		tokenReader.Require('(');
		for (; ; )
		{
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			if (token.IsSymbol(')'))
			{
				tokenReader.ConsumeToken();
				return true;
			}
			if (token.IsSymbol(','))
			{
				tokenReader.ConsumeToken();
				continue;
			}
			UhtVerseExpression? baseExpression = tokenReader.SkipExpression(UhtVerseBlock.Brackets);
			if (baseExpression == null)
			{
				return false;
			}
			bases.Add(baseExpression.Value);
		}
	}

	private static void ParseEnumerator(UhtVerseParsingScope scope)
	{
		IUhtVerseTokenReader tokenReader = scope.TokenReader;
		List<string> comments = [];
		foreach (StringView comment in tokenReader.Comments)
		{
			comments.Add(comment.ToString());
		}

		List<UhtVerseAttribute> attributes = [];
		if (!scope.FileParser.ParseAttributes(attributes))
		{
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			throw new UhtException(tokenReader, token.InputLine, $"Unexpected {token.Describe()} in attribute");
		}

		UhtVerseToken nameToken = tokenReader.GetIdentifier("enumerator");
		UhtVerseEnumValue value = new((UhtVerseEnum)scope.ScopeType, nameToken.Value.ToString(), nameToken.InputLine);
		value.Comments.AddRange(comments);
		value.Attributes.AddRange(attributes);
		scope.FileParser.AddChild(scope.ScopeType, value);
	}
}
