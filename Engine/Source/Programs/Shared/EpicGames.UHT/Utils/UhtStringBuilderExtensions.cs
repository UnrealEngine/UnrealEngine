// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text;
using System.Threading;
using EpicGames.Core;

namespace EpicGames.UHT.Utils;
static class UhtStringBuilderExtensions
{
	/// <summary>
	/// String of tabs used to generate code with proper indentation
	/// </summary>
	public static StringView TabsString = new(new string('\t', 128));

	/// <summary>
	/// String of spaces used to generate code with proper indentation
	/// </summary>
	public static StringView SpacesString = new(new string(' ', 128));

	extension (int tabs)
	{
		public ReadOnlySpan<char> Tabs
		{
			get
			{
				if (tabs < 0 || tabs > TabsString.Length)
				{
					throw new ArgumentOutOfRangeException($"Number of tabs specified must be between 0 and {TabsString.Length - 1} inclusive");
				}
				return TabsString.Span[..tabs];
			}
		}
	}

	extension (StringBuilder builder)
	{
		/// <summary>
		/// Append spaces to the builder
		/// </summary>
		/// <param name="spaces">Number of spaces to insert</param>
		/// <returns>Destination builder</returns>
		/// <exception cref="ArgumentOutOfRangeException">Thrown if the number of spaces is out of range</exception>
		public StringBuilder AppendSpaces(int spaces)
		{
			if (spaces < 0 || spaces > SpacesString.Length)
			{
				throw new ArgumentOutOfRangeException($"Number of spaces specified must be between 0 and {SpacesString.Length - 1} inclusive");
			}
			else if (spaces > 0)
			{
				builder.Append(SpacesString.Span[..spaces]);
			}
			return builder;
		}

		/// <summary>
		/// Append a list of items, transforming each into a StringBuilder append operation
		/// </summary>
		/// <typeparam name="T">Type of element</typeparam>
		/// <param name="items">List of items</param>
		/// <param name="transform">Action to transform each item into some kind of Append call on the StringBuilder</param>
		/// <returns></returns>
		public StringBuilder AppendEach<T>(IReadOnlyCollection<T> items, Action<StringBuilder, T> transform)
		{
			foreach (T item in items)
			{
				transform(builder, item);
			}
			return builder;
		}

		/// <summary>
		/// Optionally append a list of items with a prefix and suffix. If the list is empty, the prefix and suffix are also omitted
		/// </summary>
		/// <typeparam name="T"></typeparam>
		/// <param name="items"></param>
		/// <param name="prefix"></param>
		/// <param name="transform"></param>
		/// <param name="suffix"></param>
		/// <returns></returns>
		public StringBuilder AppendEach<T>(IReadOnlyCollection<T> items, Action<StringBuilder> prefix, Action<StringBuilder, T> transform, Action<StringBuilder> suffix)
		{
			if (items.Count == 0)
			{
				return builder;
			}
			prefix(builder);
			foreach (T item in items)
			{
				transform(builder, item);
			}
			suffix(builder);
			return builder;
		}

		/// <summary>
		/// Append an array view construction expression for the given variable
		/// </summary>
		/// <param name="identifier">The name of the array</param>
		/// <param name="tabs">Number of tabs to start the line</param>
		/// <param name="endl">Text to end the line</param>
		/// <returns>Destination builder</returns>
		public StringBuilder AppendArrayView(UhtCppIdentifier identifier, int tabs, string? endl)
		{
			return builder.Append($"{tabs.Tabs}MakeArrayView({identifier}){endl}");
		}

		/// <summary>
		/// Given a verse name, encode it so it can be represented as an FName
		/// </summary>
		/// <param name="name">Name to encode</param>
		/// <returns>Builder</returns>
		public StringBuilder AppendEncodedVerseName(ReadOnlySpan<char> name)
		{
			bool isFirstChar = true;
			while (!name.IsEmpty)
			{
				char c = name[0];
				name = name[1..];

				if ((c >= 'a' && c <= 'z')
					|| (c >= 'A' && c <= 'Z')
					|| (c >= '0' && c <= '9' && !isFirstChar))
				{
					builder.Append(c);
				}
				else if (c == '[' && !name.IsEmpty && name[0] == ']')
				{
					name = name[1..];
					builder.Append("_K");
				}
				else if (c == '-' && !name.IsEmpty && name[0] == '>')
				{
					name = name[1..];
					builder.Append("_T");
				}
				else if (c == '_')
				{
					builder.Append("__");
				}
				else if (c == '(')
				{
					builder.Append("_L");
				}
				else if (c == ',')
				{
					builder.Append("_M");
				}
				else if (c == ':')
				{
					builder.Append("_N");
				}
				else if (c == '^')
				{
					builder.Append("_P");
				}
				else if (c == '?')
				{
					builder.Append("_Q");
				}
				else if (c == ')')
				{
					builder.Append("_R");
				}
				else if (c == '\'')
				{
					builder.Append("_U");
				}
				else if (c >= 0x80)
				{
					throw new UhtIceException("UHT does not currently support non-ASCII characters in Verse names");
				}
				else
				{
					builder.Append('_').AppendFormat(CultureInfo.InvariantCulture, "{0:x2}", (uint)c);
				}

				isFirstChar = false;
			}
			return builder;
		}

		/// <summary>
		/// Decode the given encoded verse name
		/// </summary>
		/// <param name="name">Name to decode</param>
		/// <returns>Builder</returns>
		public StringBuilder AppendDecodedVerseName(ReadOnlySpan<char> name)
		{
			while (!name.IsEmpty)
			{
				char c = name[0];

				// Unescaped character
				if (c != '_' || name.Length < 2)
				{
					builder.Append(c);
					name = name[1..];
					continue;
				}

				// Escaped character
				string? unescapedString = name[1] switch
				{
					'_' => "_",
					'K' => "[]",
					'L' => "(",
					'M' => ",",
					'N' => ":",
					'P' => "^",
					'Q' => "?",
					'R' => ")",
					'T' => "->",
					'U' => "\'",
					_ => null,
				};
				if (unescapedString is not null)
				{
					builder.Append(unescapedString);
					name = name[2..];
					continue;
				}

				// Hex value
				if (name.Length < 3)
				{
					builder.Append(name[..2]);
					name = name[2..];
					continue;
				}

				int digit1 = UhtFCString.HexDigitValue(name[1]);
				int digit2 = UhtFCString.HexDigitValue(name[2]);
				if (digit1 == -1 || digit2 == -1)
				{
					builder.Append(name[..3]);
				}
				else
				{
					builder.Append((char)(digit1 * 16 + digit2));
				}
				name = name[3..];
			}
			return builder;
		}
	}

	extension (ReadOnlySpan<char> name)
	{

		/// <summary>
		/// Encode the given verse name
		/// </summary>
		/// <returns>The encoded name</returns>
		public string EncodeVerseName()
		{
			using BorrowStringBuilder borrow = new(StringBuilderCache.Small);
			borrow.StringBuilder.AppendEncodedVerseName(name);
			return borrow.StringBuilder.ToString();
		}

		/// <summary>
		/// Decode the given verse name
		/// </summary>
		/// <returns>The decoded name</returns>
		public string DecodeVerseName()
		{
			using BorrowStringBuilder borrow = new(StringBuilderCache.Small);
			borrow.StringBuilder.AppendDecodedVerseName(name);
			return borrow.StringBuilder.ToString();
		}
	}
}

/// <summary>
/// Provides a cache of StringBuilders
/// </summary>
public class StringBuilderCache
{

	/// <summary>
	/// Cache of StringBuilders with large initial buffer sizes
	/// </summary>
	public static readonly StringBuilderCache Big = new(256, 256 * 1024);

	/// <summary>
	/// Cache of StringBuilders with small initial buffer sizes
	/// </summary>
	public static readonly StringBuilderCache Small = new(256, 1 * 1024);

	/// <summary>
	/// Capacity of the cache
	/// </summary>
	private readonly int _capacity;

	/// <summary>
	/// Initial buffer size for new StringBuilders.  Resetting StringBuilders might result
	/// in the initial chunk size being smaller.
	/// </summary>
	private readonly int _initialBufferSize;

	/// <summary>
	/// Stack of cached StringBuilders
	/// </summary>
	private readonly Stack<StringBuilder> _stack;

	/// <summary>
	/// Guards _stack.  System.Threading.Lock is cheaper than Monitor on this very hot path.
	/// </summary>
	private readonly Lock _lock = new();

	/// <summary>
	/// Create a new StringBuilder cache
	/// </summary>
	/// <param name="capacity">Maximum number of StringBuilders to cache</param>
	/// <param name="initialBufferSize">Initial buffer size for newly created StringBuilders</param>
	public StringBuilderCache(int capacity, int initialBufferSize)
	{
		_capacity = capacity;
		_initialBufferSize = initialBufferSize;
		_stack = new Stack<StringBuilder>(_capacity);
	}

	/// <summary>
	/// Borrow a StringBuilder from the cache.
	/// </summary>
	/// <returns></returns>
	public StringBuilder Borrow()
	{
		lock (_lock)
		{
			if (_stack.Count > 0)
			{
				return _stack.Pop();
			}
		}

		return new StringBuilder(_initialBufferSize);
	}

	/// <summary>
	/// Return a StringBuilder to the cache
	/// </summary>
	/// <param name="builder">The builder being returned</param>
	public void Return(StringBuilder builder)
	{
		// If you look at memory profiles, you will notice that the Clear method is creating
		// some very large buffers.  The thought behind this is that if we needed the capacity 
		// once, we will need it again.  So instead of keeping around just the initial chunk,
		// StringBuilder will recreate the first chunk to be hold a similar amount of space.
		// We end up getting some very large allocations.  
		//
		// If we drop the larger buffers, there is a large impact on performance.  50% longer 
		// code generation time has been observed.
		builder.Clear();
		lock (_lock)
		{
			if (_stack.Count < _capacity)
			{
				_stack.Push(builder);
			}
		}
	}
}

/// <summary>
/// Structure to automate the borrowing and returning of a StringBuilder.
/// Use some form of a "using" pattern.
/// </summary>
public readonly struct BorrowStringBuilder : IDisposable
{

	/// <summary>
	/// Owning cache
	/// </summary>
	private StringBuilderCache Cache { get; }

	/// <summary>
	/// Borrowed string builder
	/// </summary>
	public StringBuilder StringBuilder { get; }

	/// <summary>
	/// Borrow a string builder from the given cache
	/// </summary>
	/// <param name="cache">String builder cache</param>
	public BorrowStringBuilder(StringBuilderCache cache)
	{
		Cache = cache;
		StringBuilder = Cache.Borrow();
	}

	/// <summary>
	/// Return the string builder to the cache
	/// </summary>
	public void Dispose()
	{
		Cache.Return(StringBuilder);
	}
}
