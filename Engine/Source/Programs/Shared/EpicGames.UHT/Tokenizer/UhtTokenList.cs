// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Text;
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
		public bool IsAbsolute { get; set; }

		/// <summary>
		/// If true, the token list contains a template
		/// </summary>
		public bool IsTemplate { get; set; }

		/// <summary>
		/// The collection of tokens
		/// </summary>
		public readonly IReadOnlyList<UhtToken> Tokens => _tokens;

		/// <summary>
		/// Construct a token list with the initial identifier and absolute setting
		/// </summary>
		/// <param name="identifier">Initial identifier</param>
		/// <param name="isAbsolute">If true, the identifier is absolute</param>
		public UhtTokenList(string identifier, bool isAbsolute = true)
		{
			IsAbsolute = isAbsolute;
			if (!String.IsNullOrWhiteSpace(identifier))
			{
				UhtToken token = new(UhtTokenType.Identifier);
				token.Value = identifier;
				_tokens.Add(token);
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
