// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.UHT.Verse.Tokenizer;

namespace EpicGames.UHT.Verse.Parsers;

/// <summary>
/// Kind of block being parsed
/// </summary>
public enum UhtVerseBlockKind
{

	/// <summary>
	/// Top level of the file.  All lines are part of the block.
	/// </summary>
	TopLevel,

	/// <summary>
	/// Indented block following ':' and an end of line.  Lines must be more indented than the line that started the block.
	/// </summary>
	Indented,

	/// <summary>
	/// Block contained in braces.
	/// </summary>
	Braces,

	/// <summary>
	/// List contained in parenthesis or brackets.
	/// </summary>
	Brackets,

	/// <summary>
	/// Single definition following ". "
	/// </summary>
	Single,
}

/// <summary>
/// Stopping conditions for skipping expressions in addition to the standard separators
/// </summary>
[Flags]
[EpicFlags]
public enum UhtVerseExpressionStops
{

	/// <summary>
	/// Only stop at the end of the element, ',', ';', or a closing bracket
	/// </summary>
	None = 0,

	/// <summary>
	/// Also stop at '=' and ':='.  Used when skipping type expressions.
	/// </summary>
	Define = 1 << 0,
}

/// <summary>
/// Describes a block of definitions or expressions.  Verse blocks are equivalent to the grammar's "push" and "pop" of
/// the BlockInd context.
/// </summary>
/// <remarks>
/// Construct a new block
/// </remarks>
/// <param name="kind">Kind of block</param>
/// <param name="indent">Indentation of the line that started the block</param>
public readonly struct UhtVerseBlock(UhtVerseBlockKind kind, UhtVerseIndent indent)
{

	/// <summary>
	/// Block for the top level of a file
	/// </summary>
	public static UhtVerseBlock TopLevel { get; } = new(UhtVerseBlockKind.TopLevel, UhtVerseIndent.TopLevel);

	/// <summary>
	/// Block for the contents of parenthesis or brackets
	/// </summary>
	public static UhtVerseBlock Brackets { get; } = new(UhtVerseBlockKind.Brackets, UhtVerseIndent.TopLevel);

	/// <summary>
	/// Kind of block
	/// </summary>
	public UhtVerseBlockKind Kind { get; } = kind;

	/// <summary>
	/// For indented blocks, the indentation of the line that started the block
	/// </summary>
	public UhtVerseIndent Indent { get; } = indent;
}
