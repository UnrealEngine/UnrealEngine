// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Tokenizer;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Verse.Parsers;

/// <summary>
/// Kind of block being parsed
/// </summary>
public enum UhtVerseBlockKind
{

	/// <summary>
	/// Top level of the file.  All lines are part of the block.
	/// </summary>
	TopLevel,

	/// <summary>
	/// Indented block following ':' and an end of line.  Lines must be more indented than the line that started the block.
	/// </summary>
	Indented,

	/// <summary>
	/// Block contained in braces.
	/// </summary>
	Braces,

	/// <summary>
	/// List contained in parenthesis or brackets.
	/// </summary>
	Brackets,

	/// <summary>
	/// Single definition following ". "
	/// </summary>
	Single,
}

/// <summary>
/// Stopping conditions for skipping expressions in addition to the standard separators
/// </summary>
[Flags]
[EpicFlags]
public enum UhtVerseExpressionStops
{

	/// <summary>
	/// Only stop at the end of the element, ',', ';', or a closing bracket
	/// </summary>
	None = 0,

	/// <summary>
	/// Also stop at '=' and ':='.  Used when skipping type expressions.
	/// </summary>
	Define = 1 << 0,
}

/// <summary>
/// Describes a block of definitions or expressions.  Verse blocks are equivalent to the grammar's "push" and "pop" of
/// the BlockInd context.
/// </summary>
/// <remarks>
/// Construct a new block
/// </remarks>
/// <param name="kind">Kind of block</param>
/// <param name="indent">Indentation of the line that started the block</param>
public readonly struct UhtVerseBlock(UhtVerseBlockKind kind, UhtVerseIndent indent)
{

	/// <summary>
	/// Block for the top level of a file
	/// </summary>
	public static UhtVerseBlock TopLevel { get; } = new(UhtVerseBlockKind.TopLevel, UhtVerseIndent.TopLevel);

	/// <summary>
	/// Block for the contents of parenthesis or brackets
	/// </summary>
	public static UhtVerseBlock Brackets { get; } = new(UhtVerseBlockKind.Brackets, UhtVerseIndent.TopLevel);

	/// <summary>
	/// Kind of block
	/// </summary>
	public UhtVerseBlockKind Kind { get; } = kind;

	/// <summary>
	/// For indented blocks, the indentation of the line that started the block
	/// </summary>
	public UhtVerseIndent Indent { get; } = indent;
}

/// <summary>
/// Helper methods that apply the Verse block and line continuation rules to the token stream
/// </summary>
public static class UhtVerseParserHelpers
{

	/// <summary>
	/// Test to see if the token is inside the given block.  The token should be the first token on its line.
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="token">Token being tested</param>
	/// <param name="block">Block in question</param>
	/// <returns>True if the token is in the block</returns>
	/// <exception cref="UhtException">Thrown if the indentation is inconsistent</exception>
	public static bool IsInBlock(this IUhtVerseTokenReader tokenReader, ref UhtVerseToken token, UhtVerseBlock block)
	{
		return block.Kind != UhtVerseBlockKind.Indented || tokenReader.IsInIndentedBlock(ref token, block.Indent);
	}

	/// <summary>
	/// Test to see if the token is more indented than the given block indentation
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="token">Token being tested</param>
	/// <param name="blockIndent">Indentation of the line that started the block</param>
	/// <returns>True if the token is in the block</returns>
	/// <exception cref="UhtException">Thrown if the indentation is inconsistent</exception>
	public static bool IsInIndentedBlock(this IUhtVerseTokenReader tokenReader, ref UhtVerseToken token, UhtVerseIndent blockIndent)
	{
		switch (tokenReader.CompareIndent(ref token, blockIndent))
		{
			case UhtVerseIndentCompare.Greater:
				return true;
			case UhtVerseIndentCompare.Mismatch:
				throw new UhtException(tokenReader, token.InputLine, "Indentation mismatch: expected leading white space to match the enclosing block [S89]");
			default:
				return false;
		}
	}

	/// <summary>
	/// Test to see if the token ends an element of a list
	/// </summary>
	/// <param name="token">Token in question</param>
	/// <returns>True if the token ends the element</returns>
	public static bool IsElementEnd(ref UhtVerseToken token)
	{
		return token.IsEndOfFile() || token.IsFirstOnLine || token.IsSymbol(',') || token.IsSymbol(';') || IsCloser(ref token);
	}

	/// <summary>
	/// Test to see if the token is a closing bracket
	/// </summary>
	/// <param name="token">Token in question</param>
	/// <returns>True if the token is a closing bracket</returns>
	public static bool IsCloser(ref UhtVerseToken token)
	{
		return token.IsSymbol(')') || token.IsSymbol(']') || token.IsSymbol('}') || token.IsSymbol(":)");
	}

	/// <summary>
	/// Test to see if the token is an opening bracket, returning the expected closing character
	/// </summary>
	/// <param name="token">Token in question</param>
	/// <param name="closer">Expected closing character</param>
	/// <returns>True if the token is an opening bracket</returns>
	public static bool IsOpener(ref UhtVerseToken token, out char closer)
	{
		closer = token.IsSymbol('(') ? ')' : token.IsSymbol('[') ? ']' : token.IsSymbol('{') ? '}' : '\0';
		return closer != '\0';
	}

	/// <summary>
	/// Test to see if the token at the end of a line starts an indented block (i.e. "if (A):", "F():void =")
	/// </summary>
	/// <param name="token">Token in question</param>
	/// <returns>True if an indented block follows the token</returns>
	public static bool IsIndentedBlockOpener(ref UhtVerseToken token)
	{
		if (!token.IsLastOnLine || token.TokenType != UhtVerseTokenType.Symbol)
		{
			return false;
		}
		switch (token.Value.Span)
		{
			case ":":
			case "=":
			case ":=":
			case "=>":
			case "+=":
			case "-=":
			case "*=":
			case "/=":
				return true;
			default:
				return false;
		}
	}

	/// <summary>
	/// Test to see if a token at the end of a line requires the expression to continue on the following line.
	/// The Verse grammar scans across lines following binary operators.
	/// </summary>
	/// <param name="token">Token in question</param>
	/// <returns>True if the expression continues</returns>
	public static bool IsContinuedAfter(ref UhtVerseToken token)
	{
		if (token.TokenType == UhtVerseTokenType.Symbol)
		{
			switch (token.Value.Span)
			{
				case "+":
				case "-":
				case "*":
				case "/":
				case "&":
				case "|":
				case "<":
				case "<=":
				case ">":
				case ">=":
				case "<>":
				case "..":
				case "->":
					return true;
				default:
					return false;
			}
		}
		return token.IsIdentifier("and") || token.IsIdentifier("or") || token.IsIdentifier("to");
	}

	/// <summary>
	/// Test to see if a token at the start of a line continues the expression on the previous line.
	/// The Verse grammar scans across lines for these keywords and postfix operators.
	/// </summary>
	/// <param name="token">Token in question</param>
	/// <returns>True if the token continues the expression</returns>
	public static bool IsContinuation(ref UhtVerseToken token)
	{
		if (token.TokenType == UhtVerseTokenType.Symbol)
		{
			return token.IsSymbol('{') || token.IsSymbol('.');
		}
		if (token.TokenType == UhtVerseTokenType.Identifier)
		{
			switch (token.Value.Span)
			{
				case "is":
				case "with":
				case "catch":
				case "do":
				case "else":
				case "then":
				case "until":
					return true;
				default:
					return false;
			}
		}
		return false;
	}

	/// <summary>
	/// Skip an expression that isn't being parsed into types, such as a function body, value, or type expression.
	/// Indented blocks, line continuations, and brackets are tracked so the end of the expression matches the
	/// Verse grammar.
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="block">Block containing the expression</param>
	/// <param name="stops">Additional stopping conditions</param>
	/// <param name="atElementStart">If true, the expression is the start of a list element</param>
	/// <returns>The skipped expression or null if no tokens were skipped</returns>
	/// <exception cref="UhtException">Thrown if brackets are mismatched</exception>
	public static UhtVerseExpression? SkipExpression(this IUhtVerseTokenReader tokenReader, UhtVerseBlock block, UhtVerseExpressionStops stops = UhtVerseExpressionStops.None, bool atElementStart = false)
	{
		List<UhtVerseToken>? openers = null;
		List<UhtVerseIndent>? nestedBlocks = null;
		int startPos = -1;
		int startLine = 0;
		int endPos = 0;

		// Defs := Def {Space ',' Scan Def}
		// The comma separated definitions following "where" are part of the where clause
		bool inWhereClause = false;

		// An indented block can start before the expression (i.e. "F():void =" followed by an indented body)
		if (!atElementStart && IsIndentedBlockOpener(ref tokenReader.PreviousToken))
		{
			nestedBlocks = [tokenReader.PreviousToken.LineIndent];
		}

		for (bool first = true; ; first = false)
		{
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			if (token.IsEndOfFile())
			{
				if (openers != null && openers.Count > 0)
				{
					UhtVerseToken opener = openers[^1];
					throw new UhtException(tokenReader, opener.InputLine, $"Block starting in \"{opener.Value}\" never ends [S80]");
				}
				break;
			}

			bool atDepthZero = openers == null || openers.Count == 0;
			if (atDepthZero)
			{
				if (token.IsFirstOnLine && !(first && atElementStart))
				{
					while (nestedBlocks != null && nestedBlocks.Count > 0 && !tokenReader.IsInIndentedBlock(ref token, nestedBlocks[^1]))
					{
						nestedBlocks.RemoveAt(nestedBlocks.Count - 1);
					}
					if (nestedBlocks == null || nestedBlocks.Count == 0)
					{
						if (!tokenReader.IsInBlock(ref token, block))
						{
							break;
						}
						if (!IsContinuedAfter(ref tokenReader.PreviousToken) && !IsContinuation(ref token))
						{
							break;
						}
					}
				}

				if (IsCloser(ref token))
				{
					break;
				}

				if (nestedBlocks == null || nestedBlocks.Count == 0)
				{
					if ((token.IsSymbol(',') && !inWhereClause) || token.IsSymbol(';'))
					{
						break;
					}
					if ((stops & UhtVerseExpressionStops.Define) != 0 && (token.IsSymbol('=') || token.IsSymbol(":=")))
					{
						break;
					}
					if (token.IsIdentifier("where"))
					{
						inWhereClause = true;
					}
				}
			}

			bool opensBlock = atDepthZero && IsIndentedBlockOpener(ref token);
			UhtVerseIndent lineIndent = token.LineIndent;
			if (IsOpener(ref token, out _))
			{
				openers ??= [];
				openers.Add(token);
			}
			else if (!atDepthZero && IsCloser(ref token))
			{
				UhtVerseToken opener = openers![^1];
				IsOpener(ref opener, out char expected);
				char actual = token.Value.Span[^1];
				if (actual != expected)
				{
					throw new UhtException(tokenReader, token.InputLine, $"Expected \"{expected}\" to close \"{opener.Value}\" on line {opener.InputLine}, got \"{token.Value}\"");
				}
				openers.RemoveAt(openers.Count - 1);
			}

			if (startPos < 0)
			{
				startPos = token.InputStartPos;
				startLine = token.InputLine;
			}
			endPos = token.InputEndPos;
			tokenReader.ConsumeToken();

			if (opensBlock)
			{
				nestedBlocks ??= [];
				nestedBlocks.Add(lineIndent);
			}
		}

		if (startPos < 0)
		{
			return null;
		}
		return new UhtVerseExpression(tokenReader.GetStringView(startPos, endPos - startPos), startLine, startPos);
	}

	/// <summary>
	/// Skip a balanced set of brackets starting at the current token, returning the text between the brackets.
	/// For parenthesis, ":)" is accepted as the closing token.
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="inner">Text between the brackets</param>
	/// <returns>The closing token</returns>
	/// <exception cref="UhtException">Thrown if the end of file is reached</exception>
	public static UhtVerseToken SkipBalanced(this IUhtVerseTokenReader tokenReader, out UhtVerseExpression inner)
	{
		UhtVerseToken opener = tokenReader.GetToken();
		int depth = 1;
		ref UhtVerseToken token = ref tokenReader.PeekToken();
		int innerStart = token.InputStartPos;
		int innerLine = token.InputLine;
		for (; ; token = ref tokenReader.PeekToken())
		{
			if (token.IsEndOfFile())
			{
				throw new UhtException(tokenReader, opener.InputLine, $"Block starting in \"{opener.Value}\" never ends [S80]");
			}
			
			// TODO: This code doesn't properly pair opener and closer leading to the possibility is mismatched tokens reducing the depth.
			if (IsOpener(ref token, out _))
			{
				++depth;
			}
			else if (IsCloser(ref token) && --depth == 0)
			{
				inner = new UhtVerseExpression(tokenReader.GetStringView(innerStart, token.InputStartPos - innerStart), innerLine, innerStart);
				return tokenReader.GetToken();
			}
			tokenReader.ConsumeToken();
		}
	}
}
