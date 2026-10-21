// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Tokenizer;

/// <summary>
/// Represents a list of verse tokens.
/// </summary>
public struct UhtVerseTokenList
{
	// TODO!!!!
	//
	// Verse identifiers appear in multiple forms.
	//
	// /Part1/Part2/Name - Absolute with slashes
	// Part1/Part2/Name - Relative with slashes
	// (/Part1/Part2:)Name - Absolute qualified
	// (Part1/Part2:)Name - Relative qualified (is this really a thing???)
	// Part1.Name - Dot prefixed relative

	private UhtValueFastList<UhtVerseToken> _tokens;

	/// <summary>
	/// If true the token list begins with an implied '::' or in general a separator 
	/// </summary>
	public bool IsAbsolute { get; set; }

	/// <summary>
	/// The collection of tokens
	/// </summary>
	public readonly IReadOnlyList<UhtVerseToken> Tokens => _tokens;

	/// <summary>
	/// Return a token list from a verse identifier formatted as "/n1/n2/..." or "n1/n2/..."
	/// </summary>
	/// <param name="messageSite">Message site used for any exceptions</param>
	/// <param name="qualifiedName">Verse identifier</param>
	/// <returns></returns>
	/// <exception cref="UhtException"></exception>
	public static UhtVerseTokenList FromVerseName(IUhtMessageSite? messageSite, string qualifiedName)
	{
		UhtVerseTokenList tokens = new();
		int start = 0;
		if (qualifiedName.StartsWith('/'))
		{
			tokens.IsAbsolute = true;
			start = 1;
		}

		while (true)
		{
			int end = qualifiedName.IndexOf('/', start);
			int length = (end == -1 ? qualifiedName.Length : end) - start;
			if (length == 0 && messageSite != null)
			{
				throw new UhtException(messageSite, $"\"{qualifiedName}\" is not a valid value identifier");
			}

			UhtVerseToken token = new() { TokenType = UhtVerseTokenType.Identifier, Value = new(qualifiedName, start, length) };
			tokens.AddToken(token);

			if (end == -1)
			{
				return tokens;
			}
			start = end + 1;
		}
	}

	/// <summary>
	/// Add a token to the token collection
	/// </summary>
	/// <param name="token"></param>
	public void AddToken(UhtVerseToken token)
	{
		_tokens.Add(token);
	}

	/// <summary>
	/// Set the token at the given index
	/// </summary>
	/// <param name="index"></param>
	/// <param name="token"></param>
	public void SetToken(int index, UhtVerseToken token)
	{
		_tokens[index] = token;
	}

	/// <inheritdoc/>
	public override readonly string ToString()
	{
		if (_tokens.Count == 0)
		{
			return String.Empty;
		}
		if (_tokens.Count == 1 && !IsAbsolute)
		{
			return _tokens[0].Value.ToString();
		}

		StringBuilder builder = new();
		bool needSlash = IsAbsolute;
		foreach (UhtVerseToken token in _tokens)
		{
			if (needSlash)
			{
				builder.Append('/');
			}
			builder.Append(token.Value);
			needSlash = true;
		}
		return builder.ToString();
	}
}
