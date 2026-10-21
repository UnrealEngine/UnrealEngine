// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.UHT.Tokenizer;
using EpicGames.UHT.Utils;
using EpicGames.UHT.Verse.Tokenizer;

namespace EpicGames.UHT.Verse.Utils;

/// <summary>
/// Collection of name indices from the verse symbol table 
/// </summary>
/// <param name="Indices">The name indices</param>
/// <param name="IsAbsolute">If true, this is an absolute path</param>
/// <param name="IsComplete">If true, all indices were found when invoking FromExistingTokenList</param>
public readonly record struct UhtVerseNameIndices(UhtValueFastList<int> Indices, bool IsAbsolute, bool IsComplete)
{

	/// <summary>
	/// Create the name indices from a name.  Each name will be added to the name table
	/// </summary>
	/// <param name="verseNameTable">Verse's name table</param>
	/// <param name="messageSite">Message site for possible errors</param>
	/// <param name="name">Name of fetch indices for</param>
	/// <returns>List of indices</returns>
	public static UhtVerseNameIndices FromAddedVerseName(IUhtNameTable verseNameTable, IUhtMessageSite? messageSite, string name)
	{
		UhtVerseTokenList tokenList = UhtVerseTokenList.FromVerseName(messageSite, name);
		return FromAddedTokenList(verseNameTable, tokenList);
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
		return new(indices, tokenList.IsAbsolute, true);
	}

	/// <summary>
	/// Create the name indices from a token list.  Each element must already exist in the name table
	/// </summary>
	/// <param name="verseNameTable">Verse's name table</param>
	/// <param name="tokenList">Token list of the name</param>
	/// <returns>List of indices</returns>
	public static UhtVerseNameIndices FromExistingTokenList(IUhtReadOnlyNameTable verseNameTable, UhtVerseTokenList tokenList)
	{
		bool isComplete = true;
		UhtValueFastList<int> indices = new();
		foreach (UhtVerseToken token in tokenList.Tokens)
		{
			int index = verseNameTable.FindName(token.Value.ToString());
			indices.Add(index);
			if (index <= 0)
			{
				isComplete = false;
			}
		}
		return new(indices, tokenList.IsAbsolute, isComplete);
	}
}
