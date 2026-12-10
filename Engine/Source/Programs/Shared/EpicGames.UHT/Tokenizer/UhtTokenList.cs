// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text;
using EpicGames.Core;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Tokenizer
{
	/// <summary>
	/// Represents a list of tokens.
	/// </summary>
	public struct UhtTokenList
	{
		private UhtValueFastList<UhtToken> _tokens;

		/// <summary>
		/// If true the token list begins with an implied '::' or in general a separator 
		/// </summary>
		public bool IsAbsolute { get; set; } = false;

		/// <summary>
		/// If true, the token list contains a template
		/// </summary>
		public bool IsTemplate { get; set; } = false;

		/// <summary>
		/// The collection of tokens
		/// </summary>
		public readonly IReadOnlyList<UhtToken> Tokens => _tokens;

		/// <summary>
		/// Create a token list with the single identifier
		/// </summary>
		/// <param name="identifier">Identifier</param>
		/// <returns>Token list</returns>
		public static UhtTokenList FromName(string identifier)
		{
			UhtTokenList tokens = new();
			if (!String.IsNullOrWhiteSpace(identifier))
			{
				UhtToken token = new(UhtTokenType.Identifier);
				token.Value = identifier;
				tokens.AddToken(token);
			}
			return tokens;
		}

		/// <summary>
		/// Create a token list from a qualified C++ identifier such as "Name", "Outer::Name", or "::Outer::Name".
		/// A leading "::" marks the token list as absolute.
		/// </summary>
		/// <param name="messageSite">Message site used for any exceptions</param>
		/// <param name="qualifiedName">Qualified C++ identifier</param>
		/// <returns>Token list containing an identifier token for each part of the name</returns>
		/// <exception cref="UhtException">Thrown if the name is empty or contains an empty identifier</exception>
		public static UhtTokenList FromQualifiedName(IUhtMessageSite messageSite, string qualifiedName)
		{
			UhtTokenList tokens = new();
			int start = 0;
			if (qualifiedName.StartsWith("::", StringComparison.Ordinal))
			{
				tokens.IsAbsolute = true;
				start = 2;
			}

			while (true)
			{
				int end = qualifiedName.IndexOf("::", start, StringComparison.Ordinal);
				int length = (end == -1 ? qualifiedName.Length : end) - start;
				if (length == 0)
				{
					throw new UhtException(messageSite, $"\"{qualifiedName}\" is not a valid qualified C++ identifier");
				}

				UhtToken token = new(UhtTokenType.Identifier);
				token.Value = new StringView(qualifiedName, start, length);
				tokens.AddToken(token);

				if (end == -1)
				{
					return tokens;
				}
				start = end + 2;
			}
		}

		/// <summary>
		/// Construct a type from the cache
		/// </summary>
		/// <param name="reader">Reader</param>
		public UhtTokenList(UhtInputCacheReader reader)
		{
			IsAbsolute = reader.ReadBoolean();
			IsTemplate = reader.ReadBoolean();
			int count = reader.ReadInt32();
			while (count-- > 0)
			{
				_tokens.Add(new UhtToken(reader));
			}
		}

		/// <summary>
		/// Write the output type
		/// </summary>
		/// <param name="writer"></param>
		public readonly void Write(UhtInputCacheWriter writer)
		{
			writer.WriteBoolean(IsAbsolute);
			writer.WriteBoolean(IsTemplate);
			writer.WriteInt32(_tokens.Count);
			foreach (UhtToken token in _tokens)
			{
				token.Write(writer);
			}
		}

		/// <summary>
		/// Add a token to the token collection
		/// </summary>
		/// <param name="token"></param>
		public void AddToken(UhtToken token)
		{
			_tokens.Add(token);
		}

		/// <summary>
		/// Set the token at the given index
		/// </summary>
		/// <param name="index"></param>
		/// <param name="token"></param>
		public void SetToken(int index, UhtToken token)
		{
			_tokens[index] = token;
		}

		/// <summary>
		/// Remap the last identifier
		/// </summary>
		/// <param name="config">Configuration containing remapping information</param>
		public void RedirectTypeIdentifier(IUhtConfig config)
		{
			if (Tokens.Count > 0)
			{
				UhtToken scratch = _tokens[^1];
				config.RedirectTypeIdentifier(ref scratch);
				_tokens[^1] = scratch;
			}
		}

		/// <inheritdoc/>
		public override readonly string ToString()
		{
			if (_tokens.Count == 0)
			{
				return String.Empty;
			}
			if (_tokens.Count == 1 && !IsAbsolute)
			{
				return _tokens[0].Value.ToString();
			}

			StringBuilder builder = new();
			bool needColons = IsAbsolute;
			foreach (UhtToken token in _tokens)
			{
				if (token.IsSymbol())
				{
					builder.Append(token.Value);
					needColons = token.IsSymbol('>');
				}
				else
				{
					if (needColons)
					{
						builder.Append("::");
					}
					builder.Append(token.Value);
					needColons = true;
				}
			}
			return builder.ToString();
		}
	}
}
