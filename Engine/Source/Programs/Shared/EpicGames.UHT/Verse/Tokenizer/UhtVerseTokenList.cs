// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.Core;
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
	/// The number of leading tokens which are part of a qualified name
	/// </summary>
	public int QualifiedPathCount { get; set; }

	/// <summary>
	/// The number of tokens while are part of a '.' name.  (bob.frank => 2)
	/// </summary>
	public int DotCount { get; set; }

	/// <summary>
	/// If true the token list begins with an implied '/'
	/// </summary>
	public bool IsAbsolute { get; set; }

	/// <summary>
	/// The collection of tokens
	/// </summary>
	public readonly IReadOnlyList<UhtVerseToken> Tokens => _tokens;

	/// <summary>
	/// Return a token list from a verse identifier formatted as "/n1/n2/.../name", "n1/n2/.../name",
	/// "(path:).../name", "(/path:).../name", "name" or "module.name".  If the name has a trailing
	/// parametric arg list (i.e. name(args)), then the arg list is removed.
	/// </summary>
	/// <param name="qualifiedName">Verse identifier</param>
	/// <param name="tokenList">Destination token list</param>
	/// <returns>True if the name was parsed without issue</returns>
	public static bool TryFromVerseName(string qualifiedName, out UhtVerseTokenList tokenList)
	{
		UhtVerseTokenList tokens = new();

		// If we start with strings such as "@available{...}", then strip that
		if (qualifiedName.StartsWith('@'))
		{
			int end = qualifiedName.IndexOf('}', StringComparison.Ordinal);
			if (end < 0)
			{
				tokenList = new();
				return false;
			}
			qualifiedName = qualifiedName[(end + 1)..].TrimStart();
		}

		// If we are in the form of "(...:)..."
		if (qualifiedName.StartsWith('('))
		{
			int qualifierEnd = qualifiedName.IndexOf(":)", StringComparison.Ordinal);
			if (qualifierEnd < 0)
			{
				tokenList = new();
				return false;
			}
			tokens.AddTokens(new(qualifiedName, 1, qualifierEnd - 1), true, false);
			tokens.QualifiedPathCount = tokens.Tokens.Count;
			tokens.AddTokens(new(qualifiedName, qualifierEnd + 2), false, false);
		}
		else
		{
			tokens.AddTokens(qualifiedName, true, true);
		}
		tokenList = tokens;
		return true;
	}

	private void AddTokens(StringView name, bool isStart, bool allowTrailingDot)
	{
		// Remove any trailing parametric argument list
		{
			int length = name.Span.IndexOf('(');
			if (length > 0)
			{
				name = new(name, 0, length);
			}
		}

		// Check for an absolute path
		int start = 0;
		ReadOnlySpan<char> nameSpan = name.Span;
		if (isStart && nameSpan.StartsWith('/'))
		{
			IsAbsolute = true;
			start = 1;
			allowTrailingDot = false;
		}

		// Process the remaining names using a '/' separator
		start = AddTokens(name, start, '/', !allowTrailingDot);
		if (start < name.Length && allowTrailingDot)
		{
			int count = Tokens.Count;
			AddTokens(name, start, '.', true);
			if (Tokens.Count > count + 1)
			{
				DotCount = Tokens.Count - count;
			}
		}
	}

	private int AddTokens(StringView name, int start, char separator, bool consumeEndName)
	{
		ReadOnlySpan<char> nameSpan = name.Span;

		// Process the remaining names using a separator
		while (start < nameSpan.Length)
		{
			int length = nameSpan[start..].IndexOf(separator);
			if (length < 0 && !consumeEndName)
			{
				break;
			}
			if (length < 0)
			{
				length = nameSpan.Length - start;
			}
			if (length > 0)
			{
				UhtVerseToken token = new() { TokenType = UhtVerseTokenType.Identifier, Value = new(name, start, length) };
				AddToken(token);
			}
			start += length + 1;
		}
		return start;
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
		int tokenIndex = 0;
		bool needSlash = IsAbsolute;
		if (QualifiedPathCount != 0)
		{
			builder.Append('(');
			for (; tokenIndex < QualifiedPathCount; tokenIndex++)
			{
				if (needSlash)
				{
					builder.Append('/');
				}
				builder.Append(Tokens[tokenIndex].Value);
				needSlash = true;
			}
			builder.Append(":)");
			needSlash = false;
		}
		int dotAdjustment = DotCount > 0 ? DotCount - 1 : 0;
		for (; tokenIndex < Tokens.Count - dotAdjustment; tokenIndex++)
		{
			if (needSlash)
			{
				builder.Append('/');
			}
			builder.Append(Tokens[tokenIndex].Value);
			needSlash = true;
		}

		for (; tokenIndex < Tokens.Count; tokenIndex++)
		{
			builder.Append('.');
			builder.Append(Tokens[tokenIndex].Value);
		}
		return builder.ToString();
	}
}
