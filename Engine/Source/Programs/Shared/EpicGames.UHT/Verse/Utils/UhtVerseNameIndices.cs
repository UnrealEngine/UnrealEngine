// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Tokenizer;

namespace EpicGames.UHT.Verse.Utils;

/// <summary>
/// Collection of name indices from the verse symbol table 
/// </summary>
/// <param name="Indices">The name indices</param>
/// <param name="IsAbsolute">If true, this is an absolute path</param>
public readonly record struct UhtVerseNameIndices(UhtValueFastList<int> Indices, bool IsAbsolute)
{

	/// <summary>
	/// Create the name indices from a name.  Each name will be added to the name table
	/// </summary>
	/// <param name="verseNameTable">Verse's name table</param>
	/// <param name="name">Name of fetch indices for</param>
	/// <param name="indices">Collection of indices</param>
	/// <returns>True if the name was parsed</returns>
	public static bool TryFromAddedVerseName(IUhtNameTable verseNameTable, string name, out UhtVerseNameIndices indices)
	{
		if (!UhtVerseTokenList.TryFromVerseName(name, out UhtVerseTokenList tokenList))
		{
			indices = new();
			return false;
		}
		indices = FromAddedTokenList(verseNameTable, tokenList);
		return true;
	}

	/// <summary>
	/// Create the name indices from a token list.  Each name will be added to the name table
	/// </summary>
	/// <param name="verseNameTable">Verse's name table</param>
	/// <param name="tokenList">Token list of the name</param>
	/// <returns>List of indices</returns>
	public static UhtVerseNameIndices FromAddedTokenList(IUhtNameTable verseNameTable, UhtVerseTokenList tokenList)
	{
		UhtValueFastList<int> indices = new();
		foreach (UhtVerseToken token in tokenList.Tokens)
		{
			indices.Add(verseNameTable.AddName(token.Value.ToString()));
		}
		return new(indices, tokenList.IsAbsolute);
	}

	/// <summary>
	/// Create the name indices from a token list.  Each element must already exist in the name table
	/// </summary>
	/// <param name="verseNameTable">Verse's name table</param>
	/// <param name="tokenList">Token list of the name</param>
	/// <param name="nameIndices">Collection of indices for each name</param>
	/// <returns>True if all elements in the token list are present in the symbol table</returns>
	public static bool TryFromExistingTokenList(IUhtReadOnlyNameTable verseNameTable, UhtVerseTokenList tokenList, out UhtVerseNameIndices nameIndices)
	{
		UhtValueFastList<int> indices = new();
		foreach (UhtVerseToken token in tokenList.Tokens)
		{
			int index = verseNameTable.FindName(token.Value.ToString());
			if (index <= 0)
			{
				nameIndices = new();
				return false;
			}
			indices.Add(index);
		}
		nameIndices = new(indices, tokenList.IsAbsolute);
		return true;
	}
}
