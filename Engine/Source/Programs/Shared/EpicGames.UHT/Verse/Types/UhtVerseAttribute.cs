// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.UHT.Verse.Tokenizer;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Collection of commonly used attribute names
/// </summary>
public static class UhtVerseAttributeNames
{
	/// <summary>
	/// Name of the attribute containing the C++ name of a verse definition
	/// </summary>
	public const string CppName = "cpp_name";

	/// <summary>
	/// Name of the attribute containing the UE asset name or C++ name of a verse definition
	/// </summary>
	public const string ImportAs = "import_as";

	/// <summary>
	/// Name of the attribute marking a definition as deprecated
	/// </summary>
	public const string Deprecated = "deprecated";

	/// <summary>
	/// Name of the attribute marking a definition as experimental
	/// </summary>
	public const string Experimental = "experimental";

	/// <summary>
	/// Name of the attribute marking a data definition as replicated
	/// </summary>
	public const string Replicated = "replicated";

	/// <summary>
	/// Name of the attribute marking a class as replicatable
	/// </summary>
	public const string Replicatable = "replicatable";

	/// <summary>
	/// Name of the attribute marking a function as always running in the open (outside of the AutoRTFM transaction)
	/// </summary>
	public const string RtfmAlwaysOpen = "rtfm_always_open";

	/// <summary>
	/// Name of the attribute marking a function as not requiring an effect token
	/// </summary>
	public const string VmNoEffectToken = "vm_no_effect_token";
}

/// <summary>
/// A prefix attribute such as @editable or @doc("text")
/// </summary>
/// <remarks>
/// Construct a new attribute
/// </remarks>
/// <param name="name">Name of the attribute</param>
/// <param name="argument">Optional argument</param>
/// <param name="text">Full text of the attribute</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseAttribute(string name, string? argument, string text, int lineNumber)
{

	/// <summary>
	/// Name of the attribute
	/// </summary>
	public string Name { get; } = name;

	/// <summary>
	/// Optional argument text contained in the parenthesis or braces following the name
	/// </summary>
	public string? Argument { get; } = argument;

	/// <summary>
	/// The full text of the attribute expression
	/// </summary>
	public string Text { get; } = text;

	/// <summary>
	/// Line number of the attribute
	/// </summary>
	public int LineNumber { get; } = lineNumber;

	/// <summary>
	/// The argument with any surrounding white space removed.  If the argument is a string literal, the
	/// unescaped contents of the string.  Null if the attribute has no argument.
	/// </summary>
	public string? StringArgument
	{
		get
		{
			if (Argument == null)
			{
				return null;
			}
			string argument = Argument.Trim();
			if (argument.Length >= 2 && argument[0] == '"' && argument[^1] == '"')
			{
				UhtVerseToken token = new() { TokenType = UhtVerseTokenType.StringConst, Value = argument };
				return token.GetUnescapedString();
			}
			return argument;
		}
	}

	/// <inheritdoc/>
	public override string ToString()
	{
		return $"@{String.Join(' ', Text.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries))}";
	}
}
