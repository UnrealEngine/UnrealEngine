// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using EpicGames.Core;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Verse.Tokenizer;

/// <summary>
/// Common token reader interface for Verse source.  When creating extension methods, use the interface.
/// </summary>
public interface IUhtVerseTokenReader : IUhtMessageSite
{

	/// <summary>
	/// True if the reader is at the end of the stream
	/// </summary>
	public bool IsEOF();

	/// <summary>
	/// Current input position in the stream by characters
	/// </summary>
	public int InputPos { get; }

	/// <summary>
	/// Current input line in the stream
	/// </summary>
	public int InputLine { get; }

	/// <summary>
	/// If the reader doesn't have a current token, then read the next token and return a reference to it.
	/// Otherwise return a reference to the current token.
	/// </summary>
	/// <returns>The current token.  Will be invalidated by other calls to the reader</returns>
	public ref UhtVerseToken PeekToken();

	/// <summary>
	/// Mark the current token as being consumed.  Any call to PeekToken or GetToken will read another token.
	/// </summary>
	public void ConsumeToken();

	/// <summary>
	/// Consume only the leading characters of the current symbol token.  This is required where the
	/// Verse grammar matches characters instead of tokens, i.e. "X&lt;public&gt;=1" where "&gt;=" must be
	/// treated as "&gt;" followed by "=".
	/// </summary>
	/// <param name="count">Number of characters to consume</param>
	public void ConsumeTokenPrefix(int count);

	/// <summary>
	/// Get the next token in the data.  If there is a current token, then that token is returned and marked as consumed.
	/// </summary>
	/// <returns>The token</returns>
	public UhtVerseToken GetToken();

	/// <summary>
	/// The token most recently consumed
	/// </summary>
	public ref UhtVerseToken PreviousToken { get; }

	/// <summary>
	/// Get a view of the buffer being read
	/// </summary>
	/// <param name="startPos">Starting character offset in the buffer.</param>
	/// <param name="count">Length of the span</param>
	/// <returns>The string view into the buffer</returns>
	public StringView GetStringView(int startPos, int count);

	/// <summary>
	/// Compare the indentation of the line containing the given token with the given block indentation
	/// </summary>
	/// <param name="token">Token in question</param>
	/// <param name="blockIndent">Indentation of the line that started the block</param>
	/// <returns>Result of the comparison</returns>
	public UhtVerseIndentCompare CompareIndent(UhtVerseToken token, UhtVerseIndent blockIndent);

	/// <summary>
	/// Comments that started on their own line preceding the most recently read token
	/// </summary>
	public ReadOnlySpan<StringView> Comments { get; }

	/// <summary>
	/// Save the current parsing state.  Invoke either RestoreState or AbandonState after calling SaveState.
	/// </summary>
	public void SaveState();

	/// <summary>
	/// Restore a previously saved state.
	/// </summary>
	public void RestoreState();

	/// <summary>
	/// Abandon a previously saved state
	/// </summary>
	public void AbandonState();
}

/// <summary>
/// Helper struct to save token reader state.  Should be used in a using block.
/// </summary>
public struct UhtVerseTokenSaveState : IDisposable
{
	private readonly IUhtVerseTokenReader _tokenReader;
	private bool _handled;

	/// <summary>
	/// Construct instance
	/// </summary>
	/// <param name="tokenReader">Token reader</param>
	public UhtVerseTokenSaveState(IUhtVerseTokenReader tokenReader)
	{
		_tokenReader = tokenReader;
		_handled = false;
		_tokenReader.SaveState();
	}

	/// <summary>
	/// Restore the token reader state if it hasn't been restored or abandoned
	/// </summary>
	public void Dispose()
	{
		if (!_handled)
		{
			RestoreState();
		}
	}

	/// <summary>
	/// Restore the token reader state
	/// </summary>
	public void RestoreState()
	{
		if (_handled)
		{
			throw new UhtIceException("Can not call RestoreState/AbandonState more than once");
		}
		_tokenReader.RestoreState();
		_handled = true;
	}

	/// <summary>
	/// Abandon the saved state
	/// </summary>
	public void AbandonState()
	{
		if (_handled)
		{
			throw new UhtIceException("Can not call RestoreState/AbandonState more than once");
		}
		_tokenReader.AbandonState();
		_handled = true;
	}
}
