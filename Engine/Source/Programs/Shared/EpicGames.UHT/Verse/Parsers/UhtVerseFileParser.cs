// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Tables;
using EpicGames.UHT.Verse.Tokenizer;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Verse.Parsers;

/// <summary>
/// Delegate used to parse a single element of a list
/// </summary>
/// <param name="scope">Current parsing scope</param>
public delegate void UhtVerseElementDelegate(UhtVerseParsingScope scope);

/// <summary>
/// Parser for Verse source files.
///
/// Like UHT's header parser, this parser only parses the declarations that make up the types of the file:
/// using declarations, modules, classes, structs, interfaces, enumerations, type aliases, functions, and data along with
/// their specifiers, attributes and comments.  Function bodies, values, and type expressions are captured as text by
/// skipping them using the block, line continuation, and bracket rules of the Verse grammar
/// (Runtime/VerseCompiler/Public/uLang/Parser/VerseGrammar.h).
///
/// Definitions are dispatched to keyword handlers (class, enum, module, ...) found on the right side of the definition
/// and specifiers are applied using specifier tables.  Both tables are extended using attributes.
/// </summary>
/// <remarks>
/// Construct a new parser
/// </remarks>
/// <param name="tokenReader">Token reader</param>
/// <param name="tables">Keyword and specifier tables</param>
/// <param name="rootModule">Root module of the file being parsed</param>
public sealed class UhtVerseFileParser(IUhtVerseTokenReader tokenReader, UhtVerseTables tables, UhtVerseModulePart rootModule)
{

	/// <summary>
	/// Reserved words of the Verse grammar that can't start a definition unless followed by ":="
	/// </summary>
	private static readonly HashSet<StringView> s_reservedWords = new(StringViewComparer.Ordinal)
	{
		"alias", "break", "catch", "const", "continue", "do", "else", "if", "in", "is", "live", "mutable", "not", "ref",
		"return", "set", "then", "until", "var", "where", "with", "yield",
	};

	/// <summary>
	/// Token reader
	/// </summary>
	public IUhtVerseTokenReader TokenReader { get; } = tokenReader;

	/// <summary>
	/// Keyword and specifier tables
	/// </summary>
	public UhtVerseTables Tables { get; } = tables;

	/// <summary>
	/// Root module being parsed
	/// </summary>
	public UhtVerseModulePart RootModule { get; } = rootModule;

	private readonly List<string> _conditionalMacros = [];
	private string[]? _conditionalMacrosSnapshot = null;

	/// <summary>
	/// Parse the given Verse source.  Errors are added to the message session of the message site.
	/// </summary>
	/// <param name="sourceFile">Source file being parsed</param>
	/// <param name="tables">Keyword and specifier tables.  If null, the default tables are used.</param>
	public static void Parse(UhtVerseSourceFile sourceFile, UhtVerseTables? tables = null)
	{
		if (sourceFile.PackageModulePart == null)
		{
			throw new UhtIceException("Attempt to parse a Verse source file but the package module isn't set");
		}
		UhtVerseModulePart modulePart = sourceFile.PackageModulePart;
		UhtVerseTokenBufferReader tokenReader = new(sourceFile, sourceFile.Data.Memory, 1);
		UhtVerseFileParser parser = new(tokenReader, tables ?? UhtVerseTables.Default, modulePart);
		try
		{
			parser.ParseList(modulePart, UhtVerseTableNames.Module, UhtVerseBlock.TopLevel);
		}
		catch (UhtException e)
		{
			sourceFile.AddMessage(e.UhtMessage);
		}
	}

	/// <summary>
	/// Add a child to a type, recording any conditional macros currently being parsed
	/// </summary>
	/// <param name="outer">Type receiving the child</param>
	/// <param name="child">Child being added</param>
	public void AddChild(UhtVerseType outer, UhtVerseType child)
	{
		if (_conditionalMacros.Count > 0)
		{
			_conditionalMacrosSnapshot ??= [.. _conditionalMacros];
			child.ConditionalMacros = _conditionalMacrosSnapshot;
		}
		outer.AddChild(child);
	}

	/// <summary>
	/// Push a conditional compilation macro.  Definitions added until the matching PopConditionalMacro will
	/// record the macro.
	/// </summary>
	/// <param name="name">Name of the macro</param>
	public void PushConditionalMacro(string name)
	{
		_conditionalMacros.Add(name);
		_conditionalMacrosSnapshot = null;
	}

	/// <summary>
	/// Pop a conditional compilation macro
	/// </summary>
	public void PopConditionalMacro()
	{
		_conditionalMacros.RemoveAt(_conditionalMacros.Count - 1);
		_conditionalMacrosSnapshot = null;
	}

	#region Blocks and lists
	/// <summary>
	/// Parse the elements of a block
	/// </summary>
	/// <param name="scopeType">Type receiving the definitions</param>
	/// <param name="keywordTableName">Name of the keyword table for the block</param>
	/// <param name="block">Block being parsed</param>
	/// <param name="elementDelegate">Optional element parser.  If null, definitions are parsed.</param>
	/// <exception cref="UhtException">Thrown on a syntax error</exception>
	public void ParseList(UhtVerseType scopeType, string keywordTableName, UhtVerseBlock block, UhtVerseElementDelegate? elementDelegate = null)
	{
		// List := push; set LinePrefix=""; Scan [Commas {Separator Commas} [Separator]]; pop
		UhtVerseParsingScope scope = new(this, scopeType, block, keywordTableName);
		for (; ; )
		{
			ref UhtVerseToken token = ref TokenReader.PeekToken();
			if (token.IsEndOfFile())
			{
				if (block.Kind == UhtVerseBlockKind.Braces)
				{
					throw new UhtException(TokenReader, token.InputLine, "Expected expression or \"}\", got end of file in braced block [S84]");
				}
				return;
			}
			if (block.Kind == UhtVerseBlockKind.Indented && token.IsFirstOnLine && !TokenReader.IsInBlock(token, block))
			{
				return;
			}
			if (block.Kind == UhtVerseBlockKind.Braces && token.IsSymbol('}'))
			{
				TokenReader.ConsumeToken();
				return;
			}
			if (token.IsCloser())
			{
				if (block.Kind == UhtVerseBlockKind.TopLevel || block.Kind == UhtVerseBlockKind.Braces)
				{
					throw new UhtException(TokenReader, token.InputLine, $"Expected expression, got {token.Describe()} {(block.Kind == UhtVerseBlockKind.TopLevel ? "at top level of program [S70]" : "in braced block [S84]")}");
				}
				return;
			}
			if (token.IsSymbol(',') || token.IsSymbol(';'))
			{
				TokenReader.ConsumeToken();
				continue;
			}

			if (elementDelegate != null)
			{
				elementDelegate(scope);
			}
			else
			{
				ParseElement(scope);
			}

			ref UhtVerseToken next = ref TokenReader.PeekToken();
			if (!next.IsElementEnd())
			{
				throw new UhtException(TokenReader, next.InputLine, $"Unexpected {next.Describe()} following expression [S77]");
			}
			if (block.Kind == UhtVerseBlockKind.Single)
			{
				return;
			}
		}
	}

	/// <summary>
	/// Parse the block following a type macro such as class or module
	/// </summary>
	/// <param name="type">Type receiving the definitions</param>
	/// <param name="keywordTableName">Name of the keyword table for the block</param>
	/// <param name="outerBlock">Block containing the definition</param>
	/// <param name="what">Text describing the macro for error messages</param>
	/// <param name="elementDelegate">Optional element parser.  If null, definitions are parsed.</param>
	/// <exception cref="UhtException">Thrown if a block doesn't follow</exception>
	public void ParseBody(UhtVerseType type, string keywordTableName, UhtVerseBlock outerBlock, string what, UhtVerseElementDelegate? elementDelegate = null)
	{
		// Block := Brace | DotSpace Space Def Space | (DotSpace | ':') Space Ind List Ded
		ref UhtVerseToken token = ref TokenReader.PeekToken();
		if (token.IsSymbol('{') && (!token.IsFirstOnLine || TokenReader.IsInBlock(token, outerBlock)))
		{
			TokenReader.ConsumeToken();
			ParseList(type, keywordTableName, new UhtVerseBlock(UhtVerseBlockKind.Braces, outerBlock.Indent), elementDelegate);
		}
		else if (token.IsSymbol(':') && token.IsLastOnLine && !token.IsFirstOnLine)
		{
			UhtVerseIndent indent = token.LineIndent;
			TokenReader.ConsumeToken();
			ParseList(type, keywordTableName, new UhtVerseBlock(UhtVerseBlockKind.Indented, indent), elementDelegate);
		}
		else if (token.IsSymbol('.') && token.HasTrailingSpace && !token.IsFirstOnLine)
		{
			TokenReader.ConsumeToken();
			ParseList(type, keywordTableName, new UhtVerseBlock(UhtVerseBlockKind.Single, outerBlock.Indent), elementDelegate);
		}
		else
		{
			throw new UhtException(TokenReader, token.InputLine, $"Expected block, got {token.Describe()} following \"{what}\" [S76]");
		}
	}

	/// <summary>
	/// Parse a single element of a block.  If the element isn't a definition, it is skipped.
	/// </summary>
	/// <param name="scope">Current parsing scope</param>
	public void ParseElement(UhtVerseParsingScope scope)
	{
		TokenReader.SaveState();
		ref UhtVerseToken token = ref TokenReader.PeekToken();
		UhtVerseDefinitionHeader header = new(token.InputLine);
		foreach (StringView comment in TokenReader.Comments)
		{
			header.Comments.Add(comment.ToString());
		}

		if (ParseAttributes(header.Attributes) && (TryParseElementKeyword(scope, header) || TryParseDefinition(scope, header)))
		{
			TokenReader.AbandonState();
		}
		else
		{
			TokenReader.RestoreState();
			SkipElement(scope);
		}
	}

	/// <summary>
	/// Skip an element that isn't a definition
	/// </summary>
	/// <param name="scope">Current parsing scope</param>
	/// <exception cref="UhtException">Thrown if the element can't be skipped</exception>
	public void SkipElement(UhtVerseParsingScope scope)
	{
		ref UhtVerseToken token = ref TokenReader.PeekToken();
		int line = token.InputLine;
		string description = token.Describe();
		UhtVerseExpression? expression = TokenReader.SkipExpression(scope.Block, UhtVerseExpressionStops.None, true);
		if (expression == null)
		{
			throw new UhtException(TokenReader, line, $"Unexpected {description} following expression [S77]");
		}
		//TODO???
		//File.SkippedElements.Add(expression.Value);
	}
	#endregion

	#region Definitions
	/// <summary>
	/// Try to parse an element that starts with a keyword from the element keyword table (i.e. bp_vm_only:)
	/// </summary>
	/// <param name="scope">Current parsing scope</param>
	/// <param name="header">Parsed attributes and comments</param>
	/// <returns>True if the element was parsed</returns>
	public bool TryParseElementKeyword(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header)
	{
		ref UhtVerseToken token = ref TokenReader.PeekToken();
		if (token.IsIdentifier() && Tables.KeywordTables.Get(UhtVerseTableNames.Element).TryGetValue(token.Value, out UhtVerseKeywordDelegate? keywordDelegate))
		{
			TokenReader.SaveState();
			if (keywordDelegate(scope, header, ref token) != null)
			{
				TokenReader.AbandonState();
				return true;
			}
			TokenReader.RestoreState();
		}
		return false;
	}

	/// <summary>
	/// Try to parse a definition
	/// </summary>
	/// <param name="scope">Current parsing scope</param>
	/// <param name="header">Header receiving the parsed left side of the definition</param>
	/// <returns>True if a definition was parsed.  If false, the caller must restore the token reader state.</returns>
	public bool TryParseDefinition(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header)
	{
		ref UhtVerseToken token = ref TokenReader.PeekToken();
		if (token.IsIdentifier("using"))
		{
			return ParseUsing(scope, header);
		}

		// Var := ("var" [Space '<' Space Choose Space '>'] [Space "live"]) Key Space Choose
		if (token.IsIdentifier("var"))
		{
			TokenReader.ConsumeToken();
			header.IsVar = true;
			if (!TokenReader.ParseSpecifiers(header.VarSpecifiers))
			{
				return false;
			}
			if (TokenReader.TryOptional("live"))
			{
				header.IsLive = true;
			}
		}

		// Qualified names and extension method receivers
		if (TokenReader.PeekToken().IsSymbol('(') && !ParseNamePrefix(header))
		{
			return false;
		}

		token = ref TokenReader.PeekToken();
		if (!token.IsIdentifier())
		{
			return false;
		}
		UhtVerseToken nameToken = TokenReader.GetToken();
		if (s_reservedWords.Contains(nameToken.Value) && !TokenReader.PeekToken().IsSymbol(":="))
		{
			return false;
		}
		header.Name = nameToken.Value.ToString();
		header.NameLineNumber = nameToken.InputLine;
		if (!TokenReader.ParseSpecifiers(header.NameSpecifiers))
		{
			return false;
		}

		if (TokenReader.PeekToken().IsSymbol('('))
		{
			header.Parameters = TokenReader.ParseParameters();
			if (header.Parameters == null || !TokenReader.ParseSpecifiers(header.EffectSpecifiers))
			{
				return false;
			}
		}
		else if (header.Receiver != null)
		{
			return false;
		}

		token = ref TokenReader.PeekToken();
		if (token.IsSymbol(':'))
		{
			// A ':' at the end of the line is a macro invocation such as "block:"
			if (token.IsLastOnLine || token.IsFirstOnLine)
			{
				return false;
			}
			TokenReader.ConsumeToken();
			header.Type = TokenReader.SkipExpression(scope.Block, UhtVerseExpressionStops.Define);
			if (header.Type == null)
			{
				return false;
			}
		}

		token = ref TokenReader.PeekToken();
		if ((token.IsSymbol('=') || token.IsSymbol(":=")) && !token.IsFirstOnLine)
		{
			header.DefineOperator = token.Value.ToString();
			TokenReader.ConsumeToken();

			ref UhtVerseToken keywordToken = ref TokenReader.PeekToken();
			if (keywordToken.IsIdentifier() && scope.KeywordTable.TryGetValue(keywordToken.Value, out UhtVerseKeywordDelegate? keywordDelegate))
			{
				TokenReader.SaveState();
				if (keywordDelegate(scope, header, ref keywordToken) != null)
				{
					TokenReader.AbandonState();
					return true;
				}
				TokenReader.RestoreState();
			}

			AddDefinition(scope, header, TokenReader.SkipExpression(scope.Block));
			return true;
		}

		// Declarations without values require a type
		if (header.Type == null || !TokenReader.PeekToken().IsElementEnd())
		{
			return false;
		}
		AddDefinition(scope, header, null);
		return true;
	}

	/// <summary>
	/// Create a function or data definition from the header
	/// </summary>
	/// <param name="scope">Current parsing scope</param>
	/// <param name="header">Parsed left side of the definition</param>
	/// <param name="value">Value or body of the definition</param>
	/// <returns>The created type</returns>
	public UhtVerseType AddDefinition(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header, UhtVerseExpression? value)
	{
		if (header.Parameters != null)
		{
			UhtVerseFunction function = new(scope.ScopeType, header.Name, header.NameLineNumber)
			{
				Receiver = header.Receiver,
				ReturnType = header.Type,
				Body = value,
				DefineOperator = header.DefineOperator,
			};
			function.Parameters.AddRange(header.Parameters);
			function.EffectSpecifiers.AddRange(header.EffectSpecifiers);
			scope.AddType(function, header);
			Tables.ApplySpecifiers(function, UhtVerseTableNames.Effect, function.EffectSpecifiers);
			return function;
		}
		else
		{
			UhtVerseData data = new(scope.ScopeType, header.Name, header.NameLineNumber)
			{
				IsVar = header.IsVar,
				IsLive = header.IsLive,
				Type = header.Type,
				Value = value,
				DefineOperator = header.DefineOperator,
			};
			data.VarSpecifiers.AddRange(header.VarSpecifiers);
			scope.AddType(data, header);
			Tables.ApplySpecifiers(data, UhtVerseTableNames.Var, data.VarSpecifiers);
			return data;
		}
	}

	/// <summary>
	/// Parse a using declaration.  The current token must be "using".
	/// </summary>
	/// <param name="scope">Current parsing scope</param>
	/// <param name="header">Parsed attributes and comments</param>
	/// <returns>True if the using declaration was parsed</returns>
	public bool ParseUsing(UhtVerseParsingScope scope, UhtVerseDefinitionHeader header)
	{
		UhtVerseToken usingToken = TokenReader.GetToken();
		ref UhtVerseToken token = ref TokenReader.PeekToken();
		string path;
		if (token.IsSymbol('{') && !token.IsFirstOnLine)
		{
			TokenReader.SkipBalanced(out UhtVerseExpression inner);
			path = inner.Text.ToString().Trim();
		}
		else if (token.IsSymbol('.') && token.HasTrailingSpace && !token.IsFirstOnLine)
		{
			TokenReader.ConsumeToken();
			UhtVerseExpression? expression = TokenReader.SkipExpression(scope.Block);
			if (expression == null)
			{
				return false;
			}
			path = expression.Value.Text.ToString();
		}
		else
		{
			return false;
		}

		UhtVerseUsing usingType = new(scope.ScopeType, path, usingToken.InputLine);
		usingType.Comments.AddRange(header.Comments);
		usingType.Attributes.AddRange(header.Attributes);
		AddChild(scope.ScopeType, usingType);
		return true;
	}

	/// <summary>
	/// Parse either a qualifier "(qualifier:)" or extension method receiver "(Name:type)." preceding a name.
	/// The current token must be '('.
	/// </summary>
	/// <param name="header">Header receiving the qualifier or receiver</param>
	/// <returns>True if parsed</returns>
	private bool ParseNamePrefix(UhtVerseDefinitionHeader header)
	{
		// QualIdent := ['(' List ':)' Space] Ident
		TokenReader.SaveState();
		UhtVerseToken closer = TokenReader.SkipBalanced(out UhtVerseExpression inner);
		if (closer.IsSymbol(":)"))
		{
			TokenReader.AbandonState();
			header.Qualifier = inner.Text.ToString().Trim();
			return true;
		}
		TokenReader.RestoreState();

		// Postfix := .. | ScanKey '.' QualIdent
		List<UhtVerseParameter>? receiver = TokenReader.ParseParameters();
		if (receiver == null || receiver.Count != 1)
		{
			return false;
		}
		ref UhtVerseToken dot = ref TokenReader.PeekToken();
		if (!dot.IsSymbol('.') || dot.HasLeadingSpace || dot.HasTrailingSpace)
		{
			return false;
		}
		TokenReader.ConsumeToken();
		header.Receiver = receiver[0];
		return true;
	}
	#endregion

	#region Attributes, specifiers, and parameters
	/// <summary>
	/// Parse any prefix attributes (@editable, @doc("text"))
	/// </summary>
	/// <param name="attributes">Destination list</param>
	/// <returns>True if parsed</returns>
	public bool ParseAttributes(List<UhtVerseAttribute> attributes)
	{
		// Expr := .. | '@' Space Call Scan &('@'|QualIdent) Expr
		while (TokenReader.PeekToken().IsSymbol('@'))
		{
			UhtVerseToken atToken = TokenReader.GetToken();
			ref UhtVerseToken token = ref TokenReader.PeekToken();
			int startPos = token.InputStartPos;
			if (token.IsSymbol('(') && !IsQualifierParenthesis())
			{
				return false;
			}
			if (token.IsSymbol('('))
			{
				TokenReader.SkipBalanced(out _);
			}

			token = ref TokenReader.PeekToken();
			if (!token.IsIdentifier())
			{
				return false;
			}
			string name = token.Value.ToString();
			TokenReader.ConsumeToken();

			string? argument = null;
			for (; ; )
			{
				token = ref TokenReader.PeekToken();
				if (token.IsEndOfFile() || token.IsFirstOnLine)
				{
					break;
				}
				if (token.IsSymbol('.') && !token.HasLeadingSpace && !token.HasTrailingSpace)
				{
					TokenReader.ConsumeToken();
					token = ref TokenReader.PeekToken();
					if (!token.IsIdentifier())
					{
						return false;
					}
					name = $"{name}.{token.Value}";
					TokenReader.ConsumeToken();
					continue;
				}
				if (token.IsOpener(out _))
				{
					// In "@a (b:)c", the parenthesis are the qualifier of the definition
					if (token.IsSymbol('(') && IsQualifierParenthesis())
					{
						break;
					}
					TokenReader.SkipBalanced(out UhtVerseExpression inner);
					argument ??= inner.Text.ToString();
					continue;
				}
				if (token.IsSymbol(':') && token.IsLastOnLine)
				{
					// Attribute with an indented block argument such as "@editable:"
					TokenReader.ConsumeToken();
					UhtVerseExpression? block = TokenReader.SkipExpression(UhtVerseBlock.TopLevel);
					argument ??= block?.Text.ToString() ?? "";
				}
				break;
			}

			ref UhtVerseToken last = ref TokenReader.PreviousToken;
			string text = TokenReader.GetStringView(startPos, last.InputEndPos - startPos).ToString();
			attributes.Add(new UhtVerseAttribute(name, argument, text, atToken.InputLine));
		}
		return true;
	}

	/// <summary>
	/// Test to see if the parenthesis at the current token close with ":)"
	/// </summary>
	private bool IsQualifierParenthesis()
	{
		using UhtVerseTokenSaveState saveState = new(TokenReader);
		return TokenReader.SkipBalanced(out _).IsSymbol(":)");
	}
	#endregion
}
