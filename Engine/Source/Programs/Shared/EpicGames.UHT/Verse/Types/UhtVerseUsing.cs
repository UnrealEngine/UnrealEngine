// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Utils;

namespace EpicGames.UHT.Verse.Types;

/// <summary>
/// Verse using declaration (using { /Verse.org/Simulation })
/// </summary>
/// <remarks>
/// Construct a new using declaration
/// </remarks>
/// <param name="outer">Containing type</param>
/// <param name="path">Path or module expression being used</param>
/// <param name="lineNumber">Line number</param>
public sealed class UhtVerseUsing(UhtVerseType outer, string path, int lineNumber) : UhtVerseType(outer, path, lineNumber)
{

	/// <inheritdoc/>
	public override UhtVerseTypeKind TypeKind => UhtVerseTypeKind.Using;

	/// <summary>
	/// Indices of the name 
	/// </summary>
	public UhtVerseNameIndices NameIndices { get; set; }

	/// <inheritdoc/>
	public override void PopulateSymbolTable(IUhtVerseSymbolTable verseSymbolTable)
	{
		if (!UhtVerseNameIndices.TryFromAddedVerseName(verseSymbolTable, Name, out UhtVerseNameIndices nameIndices))
		{
			this.LogError($"The using's referenced module '{Name}' is invalid");
		}
		NameIndices = nameIndices;
	}
}
