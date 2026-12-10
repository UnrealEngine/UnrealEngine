// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Parsers;
using EpicGames.UHT.Verse.Types;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Tokenizer;

/// <summary>
/// Collection of general Verse token reader extensions
/// </summary>
static class UhtVerseTokenReaderExtensions
{
	extension(IUhtVerseTokenReader tokenReader)
	{

		/// <summary>
		/// Try to parse the given text
		/// </summary>
		/// <param name="text">Text to match</param>
		/// <returns>True if the text matched</returns>
		public bool TryOptional(string text)
		{
			if (tokenReader.PeekToken().IsValue(text))
			{
				tokenReader.ConsumeToken();
				return true;
			}
			return false;
		}

		/// <summary>
		/// Try to parse the given symbol
		/// </summary>
		/// <param name="symbol">Symbol to match</param>
		/// <returns>True if the symbol matched</returns>
		public bool TryOptional(char symbol)
		{
			if (tokenReader.PeekToken().IsSymbol(symbol))
			{
				tokenReader.ConsumeToken();
				return true;
			}
			return false;
		}

		/// <summary>
		/// Test to see if the next token matches the given text without consuming it
		/// </summary>
		/// <param name="text">Text to match</param>
		/// <returns>True if the text matched</returns>
		public bool TryPeekOptional(string text)
		{
			return tokenReader.PeekToken().IsValue(text);
		}

		/// <summary>
		/// Test to see if the next token matches the given symbol without consuming it
		/// </summary>
		/// <param name="symbol">Symbol to match</param>
		/// <returns>True if the symbol matched</returns>
		public bool TryPeekOptional(char symbol)
		{
			return tokenReader.PeekToken().IsSymbol(symbol);
		}

		/// <summary>
		/// Require the given text
		/// </summary>
		/// <param name="text">Required text</param>
		/// <param name="exceptionContext">Extra context for error messages</param>
		/// <returns>Token reader</returns>
		/// <exception cref="UhtException">Thrown if the text isn't found</exception>
		public IUhtVerseTokenReader Require(string text, object? exceptionContext = null)
		{
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			if (!token.IsValue(text))
			{
				throw new UhtException(tokenReader, token.InputLine, $"Expected \"{text}\", got {token.Describe()}", exceptionContext);
			}
			tokenReader.ConsumeToken();
			return tokenReader;
		}

		/// <summary>
		/// Require the given symbol
		/// </summary>
		/// <param name="symbol">Required symbol</param>
		/// <param name="exceptionContext">Extra context for error messages</param>
		/// <returns>Token reader</returns>
		/// <exception cref="UhtException">Thrown if the symbol isn't found</exception>
		public IUhtVerseTokenReader Require(char symbol, object? exceptionContext = null)
		{
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			if (!token.IsSymbol(symbol))
			{
				throw new UhtException(tokenReader, token.InputLine, $"Expected \"{symbol}\", got {token.Describe()}", exceptionContext);
			}
			tokenReader.ConsumeToken();
			return tokenReader;
		}

		/// <summary>
		/// Get the next token as an identifier
		/// </summary>
		/// <param name="exceptionContext">Extra context for error messages</param>
		/// <returns>The identifier token</returns>
		/// <exception cref="UhtException">Thrown if the next token isn't an identifier</exception>
		public UhtVerseToken GetIdentifier(object? exceptionContext = null)
		{
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			if (!token.IsIdentifier())
			{
				throw new UhtException(tokenReader, token.InputLine, $"Expected identifier, got {token.Describe()}", exceptionContext);
			}
			return tokenReader.GetToken();
		}

		/// <summary>
		/// Parse any specifiers (&lt;public&gt;&lt;scoped{/Verse.org}&gt;)
		/// </summary>
		/// <param name="specifiers">Destination list</param>
		/// <returns>True if parsed.  False if a '&lt;' wasn't terminated by a '&gt;' on the same line.</returns>
		public bool ParseSpecifiers(List<UhtVerseSpecifier> specifiers)
		{
			// Specs := [ScanKey "with" Key] '<' Scan Choose Space '>' Space (Specs | !Specs)
			while (tokenReader.PeekToken().IsSymbol('<'))
			{
				UhtVerseToken openToken = tokenReader.GetToken();
				int startPos = tokenReader.PeekToken().InputStartPos;
				int endPos;
				for (int depth = 0; ;)
				{
					ref UhtVerseToken token = ref tokenReader.PeekToken();
					if (token.IsEndOfFile() || (depth == 0 && token.IsFirstOnLine))
					{
						return false;
					}
					if (depth == 0 && token.TokenType == UhtVerseTokenType.Symbol && token.Value.Span[0] == '>')
					{
						endPos = token.InputStartPos;
						tokenReader.ConsumeTokenPrefix(1);
						break;
					}
					if (token.IsOpener(out _))
					{
						++depth;
					}
					else if (token.IsCloser())
					{
						if (depth == 0)
						{
							return false;
						}
						--depth;
					}
					tokenReader.ConsumeToken();
				}

				string text = tokenReader.GetStringView(startPos, endPos - startPos).ToString().Trim();
				if (text.Length == 0)
				{
					return false;
				}
				specifiers.Add(MakeSpecifier(text, openToken.InputLine));
			}
			return true;
		}

		/// <summary>
		/// Parse a parameter list.  The current token must be '('.
		/// </summary>
		/// <returns>The parameters or null if the text isn't a parameter list</returns>
		public List<UhtVerseParameter>? ParseParameters()
		{
			tokenReader.Require('(');
			List<UhtVerseParameter> parameters = [];
			for (; ; )
			{
				ref UhtVerseToken token = ref tokenReader.PeekToken();
				if (token.IsSymbol(')'))
				{
					tokenReader.ConsumeToken();
					return parameters;
				}
				if (token.IsEndOfFile() || token.IsCloser())
				{
					return null;
				}
				if (token.IsSymbol(',') || token.IsSymbol(';'))
				{
					tokenReader.ConsumeToken();
					continue;
				}

				UhtVerseParameter? parameter = tokenReader.ParseParameter();
				if (parameter == null)
				{
					return null;
				}
				parameters.Add(parameter);

				token = ref tokenReader.PeekToken();
				if (token.IsSymbol(',') || token.IsSymbol(';'))
				{
					tokenReader.ConsumeToken();
				}
				else if (!token.IsSymbol(')') && !token.IsFirstOnLine)
				{
					return null;
				}
			}
		}

		private UhtVerseParameter? ParseParameter()
		{
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			int startPos = token.InputStartPos;
			int line = token.InputLine;

			UhtVerseParameter parameter = new() { LineNumber = line };
			tokenReader.SaveState();
			if (tokenReader.TryParseSimpleParameter(parameter))
			{
				tokenReader.AbandonState();
			}
			else
			{
				// Tuple patterns are parsed into their elements.  Anything else is retained as text.
				tokenReader.RestoreState();
				parameter = new() { LineNumber = line };
				if (!tokenReader.TryParsePatternParameter(parameter) && tokenReader.SkipExpression(UhtVerseBlock.Brackets) == null)
				{
					return null;
				}
			}
			ref UhtVerseToken last = ref tokenReader.PreviousToken;
			parameter.Text = new UhtVerseExpression(tokenReader.GetStringView(startPos, last.InputEndPos - startPos), line, startPos);
			return parameter;
		}

		/// <summary>
		/// Parse a tuple pattern parameter, i.e. (?X:int=1, ?Y:int=1) in SumThree(U:int, (?X:int=1, ?Y:int=1)).  The
		/// elements of the pattern are parameters, so the pattern is parsed as a parameter list.
		/// </summary>
		/// <param name="parameter">Parameter receiving the elements</param>
		/// <returns>True if the parameter is a tuple pattern</returns>
		private bool TryParsePatternParameter(UhtVerseParameter parameter)
		{
			if (!tokenReader.PeekToken().IsSymbol('('))
			{
				return false;
			}

			tokenReader.SaveState();
			List<UhtVerseParameter>? elements = tokenReader.ParseParameters();
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			if (elements != null && elements.Count > 0 && (token.IsSymbol(',') || token.IsSymbol(';') || token.IsSymbol(')') || token.IsFirstOnLine))
			{
				tokenReader.AbandonState();
				parameter.Elements = elements;
				return true;
			}
			tokenReader.RestoreState();
			return false;
		}

		private bool TryParseSimpleParameter(UhtVerseParameter parameter)
		{
			// ['?'] [QualIdent [Specs]] [':' Type | '(' Params ')' [Effects] ':' ReturnType] ['=' Default]
			if (tokenReader.TryOptional('?'))
			{
				parameter.IsNamed = true;
			}

			// QualIdent := ['(' List ':)' Space] Ident, i.e. (local:)Name.  Other parenthesis are patterns such as tuples.
			ref UhtVerseToken token = ref tokenReader.PeekToken();
			if (token.IsSymbol('('))
			{
				tokenReader.SaveState();
				UhtVerseToken closer = tokenReader.SkipBalanced(out UhtVerseExpression qualifier);
				if (closer.IsSymbol(":)") && tokenReader.PeekToken().IsIdentifier())
				{
					tokenReader.AbandonState();
					parameter.Qualifier = qualifier.Text.ToString().Trim();
				}
				else
				{
					tokenReader.RestoreState();
				}
				token = ref tokenReader.PeekToken();
			}

			if (token.IsIdentifier())
			{
				parameter.Name = token.Value.ToString();
				tokenReader.ConsumeToken();
				if (!tokenReader.ParseSpecifiers(parameter.Specifiers))
				{
					return false;
				}
			}

			token = ref tokenReader.PeekToken();
			if (parameter.Name != null && token.IsSymbol('('))
			{
				// A function parameter such as Callback(:t)<transacts>:void.  This is shorthand for a parameter with a
				// function type, Callback:type{_(:t)<transacts>:void}, so the type is recorded in that form.
				int signatureStart = token.InputStartPos;
				int signatureLine = token.InputLine;
				tokenReader.SkipBalanced(out _);
				List<UhtVerseSpecifier> effectSpecifiers = [];
				if (!tokenReader.ParseSpecifiers(effectSpecifiers) || !tokenReader.TryOptional(':'))
				{
					return false;
				}
				UhtVerseExpression? returnType = tokenReader.SkipExpression(UhtVerseBlock.Brackets, UhtVerseExpressionStops.Define);
				if (returnType == null)
				{
					return false;
				}

				// A trailing where clause declares type variables of the enclosing function, not the callback, so it
				// must remain outside the type macro, i.e. type{_(:gen(t, u)):t} where t:type, u:type
				(StringView returnText, StringView? whereText) = UhtVerseTypeParts.SplitWhereClause(returnType.Value.Text);
				string signature = tokenReader.GetStringView(signatureStart, returnType.Value.InputStartPos - signatureStart).ToString();
				string typeText = whereText == null ? $"type{{_{signature}{returnText}}}" : $"type{{_{signature}{returnText}}} where {whereText}";
				parameter.Type = new UhtVerseExpression(new StringView(typeText), signatureLine, signatureStart);
			}
			else if (token.IsSymbol(':'))
			{
				tokenReader.ConsumeToken();
				parameter.Type = tokenReader.SkipExpression(UhtVerseBlock.Brackets, UhtVerseExpressionStops.Define);
				if (parameter.Type == null)
				{
					return false;
				}
			}
			else if (parameter.Name == null)
			{
				return false;
			}

			token = ref tokenReader.PeekToken();
			if (token.IsSymbol('=') || token.IsSymbol(":="))
			{
				tokenReader.ConsumeToken();
				parameter.DefaultValue = tokenReader.SkipExpression(UhtVerseBlock.Brackets);
				if (parameter.DefaultValue == null)
				{
					return false;
				}
			}

			token = ref tokenReader.PeekToken();
			return token.IsSymbol(',') || token.IsSymbol(';') || token.IsSymbol(')') || token.IsFirstOnLine;
		}

		/// <summary>
		/// Test to see if the token is inside the given block.  The token should be the first token on its line.
		/// </summary>
		/// <param name="token">Token being tested</param>
		/// <param name="block">Block in question</param>
		/// <returns>True if the token is in the block</returns>
		/// <exception cref="UhtException">Thrown if the indentation is inconsistent</exception>
		public bool IsInBlock(UhtVerseToken token, UhtVerseBlock block)
		{
			return block.Kind != UhtVerseBlockKind.Indented || tokenReader.IsInIndentedBlock(token, block.Indent);
		}

		/// <summary>
		/// Test to see if the token is more indented than the given block indentation
		/// </summary>
		/// <param name="token">Token being tested</param>
		/// <param name="blockIndent">Indentation of the line that started the block</param>
		/// <returns>True if the token is in the block</returns>
		/// <exception cref="UhtException">Thrown if the indentation is inconsistent</exception>
		public bool IsInIndentedBlock(UhtVerseToken token, UhtVerseIndent blockIndent)
		{
			switch (tokenReader.CompareIndent(token, blockIndent))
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
		/// Skip an expression that isn't being parsed into types, such as a function body, value, or type expression.
		/// Indented blocks, line continuations, and brackets are tracked so the end of the expression matches the
		/// Verse grammar.
		/// </summary>
		/// <param name="block">Block containing the expression</param>
		/// <param name="stops">Additional stopping conditions</param>
		/// <param name="atElementStart">If true, the expression is the start of a list element</param>
		/// <returns>The skipped expression or null if no tokens were skipped</returns>
		/// <exception cref="UhtException">Thrown if brackets are mismatched</exception>
		public UhtVerseExpression? SkipExpression(UhtVerseBlock block, UhtVerseExpressionStops stops = UhtVerseExpressionStops.None, bool atElementStart = false)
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
			if (!atElementStart && tokenReader.PreviousToken.IsIndentedBlockOpener())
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
						while (nestedBlocks != null && nestedBlocks.Count > 0 && !tokenReader.IsInIndentedBlock(token, nestedBlocks[^1]))
						{
							nestedBlocks.RemoveAt(nestedBlocks.Count - 1);
						}
						if (nestedBlocks == null || nestedBlocks.Count == 0)
						{
							if (!tokenReader.IsInBlock(token, block))
							{
								break;
							}
							if (!tokenReader.PreviousToken.IsContinuedAfter() && !token.IsContinuation())
							{
								break;
							}
						}
					}

					if (token.IsCloser())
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

				bool opensBlock = atDepthZero && token.IsIndentedBlockOpener();
				UhtVerseIndent lineIndent = token.LineIndent;
				if (token.IsOpener(out _))
				{
					openers ??= [];
					openers.Add(token);
				}
				else if (!atDepthZero && token.IsCloser())
				{
					UhtVerseToken opener = openers![^1];
					opener.IsOpener(out char expected);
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
		/// <param name="inner">Text between the brackets</param>
		/// <returns>The closing token</returns>
		/// <exception cref="UhtException">Thrown if the end of file is reached</exception>
		public UhtVerseToken SkipBalanced(out UhtVerseExpression inner)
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
				if (token.IsOpener(out _))
				{
					++depth;
				}
				else if (token.IsCloser() && --depth == 0)
				{
					inner = new UhtVerseExpression(tokenReader.GetStringView(innerStart, token.InputStartPos - innerStart), innerLine, innerStart);
					return tokenReader.GetToken();
				}
				tokenReader.ConsumeToken();
			}
		}
	}

	private static UhtVerseSpecifier MakeSpecifier(string text, int lineNumber)
	{
		int nameLength = 0;
		while (nameLength < text.Length && (Char.IsAsciiLetterOrDigit(text[nameLength]) || text[nameLength] == '_'))
		{
			++nameLength;
		}
		if (nameLength > 0 && nameLength < text.Length && text[nameLength] == '\'')
		{
			int quote = text.IndexOf('\'', nameLength + 1);
			if (quote > 0)
			{
				nameLength = quote + 1;
			}
		}
		if (nameLength > 0)
		{
			string rest = text[nameLength..].Trim();
			if (rest.Length == 0)
			{
				return new UhtVerseSpecifier(text[..nameLength], null, lineNumber);
			}
			if (rest.Length >= 2 && ((rest[0] == '{' && rest[^1] == '}') || (rest[0] == '(' && rest[^1] == ')')))
			{
				return new UhtVerseSpecifier(text[..nameLength], rest[1..^1].Trim(), lineNumber);
			}
		}
		return new UhtVerseSpecifier(text, null, lineNumber);
	}
}
