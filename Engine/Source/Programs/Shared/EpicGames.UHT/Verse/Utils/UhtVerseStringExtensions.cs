// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Runtime.CompilerServices;

namespace EpicGames.UHT.Verse.Utils;

static class UhtVerseStringExtensions
{
	extension(char ch)
	{

		/// <summary>
		/// Test to see if the character is an opening bracket
		/// </summary>
		/// <returns>True if an opening bracket</returns>
		[MethodImpl(MethodImplOptions.AggressiveInlining)]
		public bool IsVerseOpeningBracket() => ch == '(' || ch == '[' || ch == '{';

		/// <summary>
		/// Test to see if the character is an closing bracket
		/// </summary>
		/// <returns>True if an closing bracket</returns>
		[MethodImpl(MethodImplOptions.AggressiveInlining)]
		public bool IsVerseClosingBracket() => ch == ')' || ch == ']' || ch == '}';

		/// <summary>
		/// Return true if the character can be an identifier start character
		/// </summary>
		/// <returns></returns>
		public bool IsVerseIdentifierStart() => Char.IsLetter(ch) || ch == '_';

		/// <summary>
		/// Return true if the character can be an identifier character
		/// </summary>
		/// <returns></returns>
		public bool IsVerseIdentifierChar() => Char.IsLetterOrDigit(ch) || ch == '_';
	}

	extension(ReadOnlySpan<char> text)
	{
		/// <summary>
		/// Test to see if the type of a parameter is a type (type, subtype(t), and the castable and concrete forms), making
		/// the parameter an explicit type parameter
		/// </summary>
		public bool IsVerseTypeType()
		{
			static bool IsTypeWithParameter(ReadOnlySpan<char> typeText, ReadOnlySpan<char> matchText)
			{
				return typeText.StartsWith(matchText, StringComparison.Ordinal) && typeText[matchText.Length..].TrimStart().StartsWith('(');
			}

			text = text.Trim();
			return text switch
			{
				"type" or "castable_type" or "concrete_type" or "castable_concrete_type" => true,
				var t when IsTypeWithParameter(t, "subtype") => true,
				var t when IsTypeWithParameter(t, "castable_subtype") => true,
				var t when IsTypeWithParameter(t, "concrete_subtype") => true,
				var t when IsTypeWithParameter(t, "castable_concrete_subtype") => true,
				_ => false,
			};
		}

		/// <summary>
		/// Find a character that isn't nested in brackets
		/// </summary>
		/// <param name="target">Character to search for</param>
		/// <returns>Index of the character or -1 if not found</returns>
		public int FindVerseTopLevelChar(char target)
		{
			int depth = 0;
			for (int index = 0; index < text.Length; index++)
			{
				char ch = text[index];
				if (ch.IsVerseOpeningBracket())
				{
					++depth;
				}
				else if (ch.IsVerseClosingBracket())
				{
					--depth;
				}
				else if (ch == target && depth == 0)
				{
					return index;
				}
			}
			return -1;
		}

		/// <summary>
		/// Find the given keyword that isn't nested in brackets
		/// </summary>
		/// <param name="keyword">Keyword to search for</param>
		/// <returns>Index of the keyword of -1 if not found</returns>
		public int FindVerseTopLevelKeyword(ReadOnlySpan<char> keyword)
		{
			int depth = 0;
			for (int index = 0; index < text.Length; index++)
			{
				char ch = text[index];
				if (ch == '(' || ch == '[' || ch == '{')
				{
					++depth;
				}
				else if (ch == ')' || ch == ']' || ch == '}')
				{
					--depth;
				}
				else if (depth == 0 && text[index..].StartsWith(keyword) &&
					(index == 0 || !text[index - 1].IsVerseIdentifierChar()) &&
					(index + keyword.Length == text.Length || !text[index + keyword.Length].IsVerseIdentifierChar()))
				{
					return index;
				}
			}
			return -1;
		}
	}
}
