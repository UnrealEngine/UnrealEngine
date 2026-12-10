// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Runtime.CompilerServices;
using System.Security.Cryptography;
using System.Text;

namespace EpicGames.UHT.Verse.Utils;

static class UhtVerseStringExtensions
{
	/// <summary>
	/// Maximum length of an FName including the terminator (NAME_SIZE)
	/// </summary>
	private const int NameSize = 1024;

	/// <summary>
	/// Length of the prefix added to obliterated types (Verse::Names::GetVerseDeadPrefix)
	/// </summary>
	private const int VerseDeadPrefixLen = 11; // "VERSE_DEAD_"

	/// <summary>
	/// Length of the prefix the asset registry adds to the name
	/// </summary>
	private const int VerseAssetRegistryPrefixLen = 50; // "/57d33309-4498-b9ec-3e12-be82f7f6f93f/_Verse/_Root"

	/// <summary>
	/// Spare characters reserved in case more is added to the name
	/// </summary>
	private const int Padding = 16;

	/// <summary>
	/// Number of hex characters needed to represent a SHA-256 hash
	/// </summary>
	private const int HashHexLen = SHA256.HashSizeInBytes * 2;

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

		/// <summary>
		/// Extract the name from a qualified name
		/// </summary>
		/// <returns>The name</returns>
		public ReadOnlySpan<char> ExtractNameFromQualifiedCppName()
		{
			int namespaceSeparator = text.LastIndexOf("::");
			namespaceSeparator = namespaceSeparator < 0 ? 0 : namespaceSeparator + 2;
			return text[namespaceSeparator..];
		}

		/// <summary>
		/// Extract the namespace from a qualified name
		/// </summary>
		/// <returns>The namespace</returns>
		public ReadOnlySpan<char> ExtractNamespaceFromQualifiedCppName()
		{
			int namespaceSeparator = text.LastIndexOf("::");
			namespaceSeparator = namespaceSeparator < 0 ? 0 : namespaceSeparator;
			return text[..namespaceSeparator];
		}

		/// <summary>
		/// Given a qualified cpp name, insert a prefix to the type name.
		/// For example, adding a 'U' prefix to ::this::is::a::type will yield ::this::is::a::Utype
		/// </summary>
		/// <param name="prefix">Prefix to be added</param>
		/// <returns>Resulting cpp name</returns>
		public string PrefixQualifiedCppName(char prefix)
		{
			return $"{text.ExtractNamespaceFromQualifiedCppName()}::{prefix}{text.ExtractNameFromQualifiedCppName()}";
		}

		/// <summary>
		/// Given a qualified cpp name, replace a prefix in the type name.
		/// For example, replace a 'U' prefix with 'I' for ::this::is::a::Utype will yield ::this::is::a::Itype
		/// </summary>
		/// <param name="prefix">New prefix</param>
		/// <returns>Resulting cpp name</returns>
		public string ReplacePrefixedQualifiedCppName(char prefix)
		{
			return $"{text.ExtractNamespaceFromQualifiedCppName()}::{prefix}{text.ExtractNameFromQualifiedCppName()[1..]}";
		}

		/// <summary>
		/// Given a qualified cpp name, remove a prefix in the type name.
		/// For example, remove a 'U' prefix for ::this::is::a::Utype will yield ::this::is::a::type
		/// </summary>
		/// <returns>Resulting cpp name</returns>
		public string RemovePrefixedQualifiedCppName()
		{
			return $"{text.ExtractNamespaceFromQualifiedCppName()}::{text.ExtractNameFromQualifiedCppName()[1..]}";
		}
	}

	extension (string text)
	{
		/// <summary>
		/// Truncate the name so it can be used as an FName (MakeValidFNameString).  When the name is too long,
		/// the end of the name is replaced with the SHA-256 hash of the removed characters.
		/// </summary>
		/// <returns>Name that fits in an FName</returns>
		public string MakeValidFNameString()
		{
			// Mangled names are ASCII so the character count is the same as the UTF-8 byte count
			int excessLen = text.Length + VerseDeadPrefixLen + VerseAssetRegistryPrefixLen + Padding - NameSize;
			if (excessLen <= 0)
			{
				return text;
			}

			int numCharsToTruncate = excessLen + HashHexLen + 1;
			int keepLen = Math.Max(text.Length - numCharsToTruncate, 0);
			byte[] hash = SHA256.HashData(Encoding.UTF8.GetBytes(text, keepLen, text.Length - keepLen));
			return String.Concat(text.AsSpan(0, keepLen), Convert.ToHexStringLower(hash));
		}
	}
}
