// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Buffers;
using System.Globalization;
using System.Text;

namespace UnrealBuildTool;

/// <summary>
/// Escapes text written into generated MSBuild XML files.
/// </summary>
internal static class MSBuildEscaping
{
	/// <summary>
	/// Characters that MSBuild can read as syntax in a literal
	/// </summary>
	static readonly SearchValues<char> s_literalChars = SearchValues.Create("%$@';?*");

	/// <summary>
	/// Characters that are XML-escaped in element text
	/// </summary>
	static readonly SearchValues<char> s_textChars = SearchValues.Create("&<>");

	/// <summary>
	/// Characters that are XML-escaped in attribute values
	/// </summary>
	static readonly SearchValues<char> s_attributeChars = SearchValues.Create("&<>\"'");

	/// <summary>
	/// Checks whether a literal contains characters that MSBuild reads as syntax
	/// </summary>
	/// <param name="value">The literal</param>
	/// <returns>True if <see cref="EscapeLiteral"/> changes the value</returns>
	public static bool LiteralNeedsEscaping(ReadOnlySpan<char> value) => IndexOfSyntaxChar(value, 0) >= 0;

	/// <summary>
	/// MSBuild-escapes a literal, such as a path or a define.
	/// </summary>
	/// <param name="value">The literal, such as a path or a define</param>
	/// <returns>The escaped literal, or the same instance if nothing needs escaping</returns>
	public static string EscapeLiteral(string value)
	{
		int index = IndexOfSyntaxChar(value, 0);
		if (index < 0)
		{
			return value;
		}

		StringBuilder builder = new(value.Length + 8);
		int start = 0;
		while (index >= 0)
		{
			builder.Append(value, start, index - start);
			builder.Append('%').Append(((int)value[index]).ToString("X2", CultureInfo.InvariantCulture));
			start = index + 1;
			index = IndexOfSyntaxChar(value, start);
		}
		builder.Append(value, start, value.Length - start);
		return builder.ToString();
	}

	/// <summary>
	/// Finds the next character that MSBuild reads as syntax
	/// </summary>
	/// <param name="value">The literal</param>
	/// <param name="start">The index to start searching at</param>
	/// <returns>The index of the character, or -1 if there is none</returns>
	static int IndexOfSyntaxChar(ReadOnlySpan<char> value, int start)
	{
		for (int index = start; index < value.Length; index++)
		{
			int offset = value.Slice(index).IndexOfAny(s_literalChars);
			if (offset < 0)
			{
				return -1;
			}
			index += offset;
			char character = value[index];
			if ((character != '$' && character != '@') || (index + 1 < value.Length && value[index + 1] == '('))
			{
				return index;
			}
		}
		return -1;
	}

	/// <summary>
	/// Reverses <see cref="EscapeLiteral"/> by decoding every %XX sequence, as MSBuild does
	/// </summary>
	/// <param name="value">The escaped literal</param>
	/// <returns>The literal, or the same instance if it contains no '%'</returns>
	public static string UnescapeLiteral(string value)
	{
		int index = value.IndexOf('%', StringComparison.Ordinal);
		if (index < 0)
		{
			return value;
		}

		StringBuilder builder = new(value.Length);
		builder.Append(value, 0, index);
		while (index < value.Length)
		{
			if (value[index] == '%' && index + 2 < value.Length && Byte.TryParse(value.AsSpan(index + 1, 2), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out byte decoded))
			{
				builder.Append((char)decoded);
				index += 3;
			}
			else
			{
				builder.Append(value[index]);
				index++;
			}
		}
		return builder.ToString();
	}

	/// <summary>
	/// XML-escapes element text, leaving quotes as written.
	/// </summary>
	/// <param name="value">The element text</param>
	/// <returns>The escaped text, or the same instance if nothing needs escaping</returns>
	public static string EscapeText(string value) => EscapeXml(value, s_textChars);

	/// <summary>
	/// XML-escapes an attribute value, including quotes.
	/// </summary>
	/// <param name="value">The attribute value</param>
	/// <returns>The escaped value, or the same instance if nothing needs escaping</returns>
	public static string EscapeAttribute(string value) => EscapeXml(value, s_attributeChars);

	/// <summary>
	/// MSBuild-escapes a literal and XML-escapes it for element text
	/// </summary>
	/// <param name="value">The literal</param>
	/// <returns>The escaped element text</returns>
	public static string EscapeLiteralText(string value) => EscapeText(EscapeLiteral(value));

	/// <summary>
	/// MSBuild-escapes a literal and XML-escapes it for an attribute, such as an Include= path
	/// </summary>
	/// <param name="value">The literal</param>
	/// <returns>The escaped attribute value</returns>
	public static string EscapeLiteralAttribute(string value) => EscapeAttribute(EscapeLiteral(value));

	/// <summary>
	/// XML-escapes the given characters of a value
	/// </summary>
	/// <param name="value">The text to escape</param>
	/// <param name="escapedChars">The characters to escape</param>
	/// <returns>The escaped text, or the same instance if nothing needs escaping</returns>
	static string EscapeXml(string value, SearchValues<char> escapedChars)
	{
		int index = value.AsSpan().IndexOfAny(escapedChars);
		if (index < 0)
		{
			return value;
		}

		StringBuilder builder = new(value.Length + 16);
		builder.Append(value, 0, index);
		for (; index < value.Length; index++)
		{
			char character = value[index];
			if (!escapedChars.Contains(character))
			{
				builder.Append(character);
				continue;
			}
			switch (character)
			{
				case '&':
					builder.Append("&amp;");
					break;
				case '<':
					builder.Append("&lt;");
					break;
				case '>':
					builder.Append("&gt;");
					break;
				case '"':
					builder.Append("&quot;");
					break;
				default:
					builder.Append("&apos;");
					break;
			}
		}
		return builder.ToString();
	}
}
