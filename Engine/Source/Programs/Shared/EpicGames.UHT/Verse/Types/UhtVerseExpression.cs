// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Span of source text that wasn't parsed into types, such as type expressions, values and bodies
/// </summary>
/// <remarks>
/// Construct a new expression
/// </remarks>
/// <param name="text">Source text</param>
/// <param name="lineNumber">Starting line number</param>
/// <param name="inputStartPos">Starting character offset</param>
public readonly struct UhtVerseExpression(StringView text, int lineNumber, int inputStartPos)
{

	/// <summary>
	/// Source text
	/// </summary>
	public StringView Text { get; } = text;

	/// <summary>
	/// Line number of the start of the text
	/// </summary>
	public int LineNumber { get; } = lineNumber;

	/// <summary>
	/// Starting character offset in the source
	/// </summary>
	public int InputStartPos { get; } = inputStartPos;

	/// <summary>
	/// Ending character offset in the source (exclusive)
	/// </summary>
	public int InputEndPos => InputStartPos + Text.Length;

	/// <inheritdoc/>
	public override string ToString()
	{
		return Text.ToString();
	}
}
