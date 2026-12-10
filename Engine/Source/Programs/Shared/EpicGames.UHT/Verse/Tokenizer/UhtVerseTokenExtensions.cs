// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.UHT.Verse.Tokenizer;

static class UhtVerseTokenExtensions
{
	extension (UhtVerseToken token)
	{
		/// <summary>
		/// Test to see if the token ends an element of a list
		/// </summary>
		/// <returns>True if the token ends the element</returns>
		public bool IsElementEnd()
		{
			return token.IsEndOfFile() || token.IsFirstOnLine || token.IsSymbol(',') || token.IsSymbol(';') || token.IsCloser();
		}

		/// <summary>
		/// Test to see if the token at the end of a line starts an indented block (i.e. "if (A):", "F():void =")
		/// </summary>
		/// <returns>True if an indented block follows the token</returns>
		public bool IsIndentedBlockOpener()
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
		/// <returns>True if the expression continues</returns>
		public bool IsContinuedAfter()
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
		/// <returns>True if the token continues the expression</returns>
		public bool IsContinuation()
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
		/// Test to see if the token is an opening bracket, returning the expected closing character
		/// </summary>
		/// <param name="closer">Expected closing character</param>
		/// <returns>True if the token is an opening bracket</returns>
		public bool IsOpener(out char closer)
		{
			closer = token.IsSymbol('(') ? ')' : token.IsSymbol('[') ? ']' : token.IsSymbol('{') ? '}' : '\0';
			return closer != '\0';
		}

		/// <summary>
		/// Test to see if the token is a closing bracket
		/// </summary>
		/// <returns>True if the token is a closing bracket</returns>
		public bool IsCloser()
		{
			return token.IsSymbol(')') || token.IsSymbol(']') || token.IsSymbol('}') || token.IsSymbol(":)");
		}

		/// <summary>
		/// Describe a token for an error message the same way the Verse parser does
		/// </summary>
		/// <returns>Description of the token</returns>
		public string Describe()
		{
			return token.TokenType switch
			{
				UhtVerseTokenType.EndOfFile => "end of file",
				UhtVerseTokenType.StringConst => "string literal",
				_ => $"\"{token.Value}\"",
			};
		}
	}
}
