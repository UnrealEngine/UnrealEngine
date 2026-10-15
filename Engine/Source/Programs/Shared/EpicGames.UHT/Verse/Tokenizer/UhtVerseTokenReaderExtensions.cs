// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Tokenizer;

/// <summary>
/// Collection of general Verse token reader extensions
/// </summary>
public static class UhtVerseTokenReaderExtensions
{

	/// <summary>
	/// Try to parse the given text
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="text">Text to match</param>
	/// <returns>True if the text matched</returns>
	public static bool TryOptional(this IUhtVerseTokenReader tokenReader, string text)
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
	/// <param name="tokenReader">Token reader</param>
	/// <param name="symbol">Symbol to match</param>
	/// <returns>True if the symbol matched</returns>
	public static bool TryOptional(this IUhtVerseTokenReader tokenReader, char symbol)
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
	/// <param name="tokenReader">Token reader</param>
	/// <param name="text">Text to match</param>
	/// <returns>True if the text matched</returns>
	public static bool TryPeekOptional(this IUhtVerseTokenReader tokenReader, string text)
	{
		return tokenReader.PeekToken().IsValue(text);
	}

	/// <summary>
	/// Test to see if the next token matches the given symbol without consuming it
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="symbol">Symbol to match</param>
	/// <returns>True if the symbol matched</returns>
	public static bool TryPeekOptional(this IUhtVerseTokenReader tokenReader, char symbol)
	{
		return tokenReader.PeekToken().IsSymbol(symbol);
	}

	/// <summary>
	/// Require the given text
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="text">Required text</param>
	/// <param name="exceptionContext">Extra context for error messages</param>
	/// <returns>Token reader</returns>
	/// <exception cref="UhtException">Thrown if the text isn't found</exception>
	public static IUhtVerseTokenReader Require(this IUhtVerseTokenReader tokenReader, string text, object? exceptionContext = null)
	{
		ref UhtVerseToken token = ref tokenReader.PeekToken();
		if (!token.IsValue(text))
		{
			throw new UhtException(tokenReader, token.InputLine, $"Expected \"{text}\", got {Describe(ref token)}", exceptionContext);
		}
		tokenReader.ConsumeToken();
		return tokenReader;
	}

	/// <summary>
	/// Require the given symbol
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="symbol">Required symbol</param>
	/// <param name="exceptionContext">Extra context for error messages</param>
	/// <returns>Token reader</returns>
	/// <exception cref="UhtException">Thrown if the symbol isn't found</exception>
	public static IUhtVerseTokenReader Require(this IUhtVerseTokenReader tokenReader, char symbol, object? exceptionContext = null)
	{
		ref UhtVerseToken token = ref tokenReader.PeekToken();
		if (!token.IsSymbol(symbol))
		{
			throw new UhtException(tokenReader, token.InputLine, $"Expected \"{symbol}\", got {Describe(ref token)}", exceptionContext);
		}
		tokenReader.ConsumeToken();
		return tokenReader;
	}

	/// <summary>
	/// Get the next token as an identifier
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	/// <param name="exceptionContext">Extra context for error messages</param>
	/// <returns>The identifier token</returns>
	/// <exception cref="UhtException">Thrown if the next token isn't an identifier</exception>
	public static UhtVerseToken GetIdentifier(this IUhtVerseTokenReader tokenReader, object? exceptionContext = null)
	{
		ref UhtVerseToken token = ref tokenReader.PeekToken();
		if (!token.IsIdentifier())
		{
			throw new UhtException(tokenReader, token.InputLine, $"Expected identifier, got {Describe(ref token)}", exceptionContext);
		}
		return tokenReader.GetToken();
	}

	/// <summary>
	/// Describe a token for an error message the same way the Verse parser does
	/// </summary>
	/// <param name="token">Token in question</param>
	/// <returns>Description of the token</returns>
	public static string Describe(ref UhtVerseToken token)
	{
		return token.TokenType switch
		{
			UhtVerseTokenType.EndOfFile => "end of file",
			UhtVerseTokenType.StringConst => "string literal",
			_ => $"\"{token.Value}\"",
		};
	}
}
