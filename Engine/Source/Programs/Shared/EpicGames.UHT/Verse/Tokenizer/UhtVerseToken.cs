// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.Core;

namespace EpicGames.UHT.Verse.Tokenizer;

/// <summary>
/// Type of a Verse token
/// </summary>
public enum UhtVerseTokenType
{

	/// <summary>
	/// End of the input stream
	/// </summary>
	EndOfFile,

	/// <summary>
	/// Identifier, including reserved words and quoted identifiers such as operator'+'
	/// </summary>
	Identifier,

	/// <summary>
	/// Operator or punctuation symbol
	/// </summary>
	Symbol,

	/// <summary>
	/// Decimal integer or floating point number, optionally followed by units
	/// </summary>
	Number,

	/// <summary>
	/// Hexadecimal number (0x...)
	/// </summary>
	HexNumber,

	/// <summary>
	/// Character literal ('a')
	/// </summary>
	CharConst,

	/// <summary>
	/// UTF-8 code unit literal (0o..)
	/// </summary>
	Char8Const,

	/// <summary>
	/// Unicode code point literal (0u..)
	/// </summary>
	Char32Const,

	/// <summary>
	/// String literal, including the quotes and any interpolations
	/// </summary>
	StringConst,

	/// <summary>
	/// Path literal (/Verse.org/Simulation)
	/// </summary>
	Path,
}

/// <summary>
/// Result of comparing the indentation of two lines
/// </summary>
public enum UhtVerseIndentCompare
{

	/// <summary>
	/// The line is less indented than the block
	/// </summary>
	Less,

	/// <summary>
	/// The line has the same indentation as the block
	/// </summary>
	Equal,

	/// <summary>
	/// The line is more indented than the block
	/// </summary>
	Greater,

	/// <summary>
	/// The leading white space of the line doesn't match the block (i.e. tabs vs spaces)
	/// </summary>
	Mismatch,
}

/// <summary>
/// Describes the leading white space of a line.  Verse blocks compare the leading white space
/// character by character, not just by count.
/// </summary>
/// <remarks>
/// Construct a new indent
/// </remarks>
/// <param name="lineStartPos">Input position of the start of the line</param>
/// <param name="length">Number of leading white space characters</param>
public readonly struct UhtVerseIndent(int lineStartPos, int length)
{

	/// <summary>
	/// Indentation used by the top level of the file
	/// </summary>
	public static UhtVerseIndent TopLevel { get; } = new UhtVerseIndent(0, 0);

	/// <summary>
	/// Input position of the start of the line
	/// </summary>
	public int LineStartPos { get; } = lineStartPos;

	/// <summary>
	/// Number of leading white space characters
	/// </summary>
	public int Length { get; } = length;

	/// <inheritdoc/>
	public override string ToString()
	{
		return $"{Length}@{LineStartPos}";
	}
}

/// <summary>
/// Token parsed from a Verse source file
/// </summary>
public struct UhtVerseToken
{

	/// <summary>
	/// Type of the token
	/// </summary>
	public UhtVerseTokenType TokenType { get; set; }

	/// <summary>
	/// Starting character offset of the token
	/// </summary>
	public int InputStartPos { get; set; }

	/// <summary>
	/// Ending character offset of the token (exclusive)
	/// </summary>
	public readonly int InputEndPos => InputStartPos + Value.Length;

	/// <summary>
	/// One based line number of the start of the token
	/// </summary>
	public int InputLine { get; set; }

	/// <summary>
	/// One based column of the start of the token
	/// </summary>
	public int InputColumn { get; set; }

	/// <summary>
	/// Leading white space of the line containing the start of the token
	/// </summary>
	public UhtVerseIndent LineIndent { get; set; }

	/// <summary>
	/// True if this is the first token on the line
	/// </summary>
	public bool IsFirstOnLine { get; set; }

	/// <summary>
	/// True if white space or a comment precedes the token
	/// </summary>
	public bool HasLeadingSpace { get; set; }

	/// <summary>
	/// True if the character following the token is a space or tab
	/// </summary>
	public bool HasTrailingSpace { get; set; }

	/// <summary>
	/// True if the token is followed by the end of the line (ignoring white space and comments)
	/// </summary>
	public bool IsLastOnLine { get; set; }

	/// <summary>
	/// Text of the token
	/// </summary>
	public StringView Value { get; set; }

	/// <summary>
	/// Test to see if the token is valid (not end of file)
	/// </summary>
	/// <param name="token">Token in question</param>
	public static implicit operator bool(UhtVerseToken token)
	{
		return !token.IsEndOfFile();
	}

	/// <summary>
	/// True if the token is the end of file token
	/// </summary>
	/// <returns>True if end of file</returns>
	public readonly bool IsEndOfFile()
	{
		return TokenType == UhtVerseTokenType.EndOfFile;
	}

	/// <summary>
	/// True if the token is an identifier
	/// </summary>
	/// <returns>True if identifier</returns>
	public readonly bool IsIdentifier()
	{
		return TokenType == UhtVerseTokenType.Identifier;
	}

	/// <summary>
	/// True if the token is the given identifier
	/// </summary>
	/// <param name="identifier">Identifier to match</param>
	/// <returns>True if the identifier matches</returns>
	public readonly bool IsIdentifier(string identifier)
	{
		return TokenType == UhtVerseTokenType.Identifier && Value.Span.Equals(identifier, StringComparison.Ordinal);
	}

	/// <summary>
	/// True if the token is a symbol
	/// </summary>
	/// <returns>True if symbol</returns>
	public readonly bool IsSymbol()
	{
		return TokenType == UhtVerseTokenType.Symbol;
	}

	/// <summary>
	/// True if the token is the given single character symbol
	/// </summary>
	/// <param name="symbol">Symbol to match</param>
	/// <returns>True if the symbol matches</returns>
	public readonly bool IsSymbol(char symbol)
	{
		return TokenType == UhtVerseTokenType.Symbol && Value.Span.Length == 1 && Value.Span[0] == symbol;
	}

	/// <summary>
	/// True if the token is the given symbol
	/// </summary>
	/// <param name="symbol">Symbol to match</param>
	/// <returns>True if the symbol matches</returns>
	public readonly bool IsSymbol(string symbol)
	{
		return TokenType == UhtVerseTokenType.Symbol && Value.Span.Equals(symbol, StringComparison.Ordinal);
	}

	/// <summary>
	/// True if the token is an identifier or symbol with the given value
	/// </summary>
	/// <param name="value">Value to match</param>
	/// <returns>True if the value matches</returns>
	public readonly bool IsValue(string value)
	{
		return (TokenType == UhtVerseTokenType.Identifier || TokenType == UhtVerseTokenType.Symbol) && Value.Span.Equals(value, StringComparison.Ordinal);
	}

	/// <summary>
	/// True if the token is a literal constant
	/// </summary>
	/// <returns>True if a constant</returns>
	public readonly bool IsConstant()
	{
		switch (TokenType)
		{
			case UhtVerseTokenType.Number:
			case UhtVerseTokenType.HexNumber:
			case UhtVerseTokenType.CharConst:
			case UhtVerseTokenType.Char8Const:
			case UhtVerseTokenType.Char32Const:
			case UhtVerseTokenType.StringConst:
			case UhtVerseTokenType.Path:
				return true;
			default:
				return false;
		}
	}

	/// <summary>
	/// For identifiers with a quoted suffix (i.e. operator'+'), return the portion before the quote
	/// </summary>
	/// <returns>Unquoted portion of the identifier</returns>
	public readonly StringView GetIdentifierBase()
	{
		int index = Value.Span.IndexOf('\'');
		return index < 0 ? Value : new StringView(Value.Memory[..index]);
	}

	/// <summary>
	/// Return the contents of a string constant with the quotes removed and simple escapes processed.
	/// Interpolations are returned verbatim.
	/// </summary>
	/// <returns>Unescaped string</returns>
	public readonly string GetUnescapedString()
	{
		ReadOnlySpan<char> span = Value.Span;
		if (TokenType != UhtVerseTokenType.StringConst || span.Length < 2)
		{
			return Value.ToString();
		}
		span = span[1..^1];
		if (span.IndexOf('\\') < 0)
		{
			return span.ToString();
		}
		StringBuilder builder = new(span.Length);
		for (int index = 0; index < span.Length; ++index)
		{
			char c = span[index];
			if (c == '\\' && index + 1 < span.Length)
			{
				c = span[++index];
				switch (c)
				{
					case 'n': builder.Append('\n'); break;
					case 'r': builder.Append('\r'); break;
					case 't': builder.Append('\t'); break;
					default: builder.Append(c); break;
				}
			}
			else
			{
				builder.Append(c);
			}
		}
		return builder.ToString();
	}

	/// <inheritdoc/>
	public override readonly string ToString()
	{
		return TokenType == UhtVerseTokenType.EndOfFile ? "end of file" : Value.ToString();
	}
}
