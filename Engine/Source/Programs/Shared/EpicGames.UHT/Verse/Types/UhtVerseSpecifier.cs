// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// A specifier such as &lt;public&gt; or &lt;scoped{/Verse.org}&gt;
/// </summary>
/// <remarks>
/// Construct a new specifier
/// </remarks>
/// <param name="name">Name of the specifier</param>
/// <param name="argument">Optional argument</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseSpecifier(string name, string? argument, int lineNumber)
{

	/// <summary>
	/// Name of the specifier
	/// </summary>
	public string Name { get; } = name;

	/// <summary>
	/// Optional argument contained in braces or parenthesis following the name
	/// </summary>
	public string? Argument { get; } = argument;

	/// <summary>
	/// Line number of the specifier
	/// </summary>
	public int LineNumber { get; } = lineNumber;

	/// <summary>
	/// True if the specifier was recognized by the specifier table
	/// </summary>
	public bool IsKnown { get; set; }

	/// <inheritdoc/>
	public override string ToString()
	{
		return Argument != null ? $"<{Name}{{{Argument}}}>" : $"<{Name}>";
	}
}
