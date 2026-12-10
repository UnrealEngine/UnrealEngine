// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Text;
using System.Text.Json.Serialization;
using EpicGames.Core;
using EpicGames.UHT.Utils;

namespace EpicGames.UHT.Types
{

	/// <summary>
	/// Represents an element that makes up a namespace.  This includes a previously looked up namespace
	/// </summary>
	/// <param name="Name">Name of the namespace</param>
	/// <param name="Namespace">If already looked up, the namespace object</param>
	public record struct UhtNamespaceElement(StringView Name, UhtNamespace? Namespace)
	{
	}

	/// <summary>
	/// Represents a C++ namespace
	/// </summary>
	/// <remarks>
	/// Construct a namespace instance
	/// </remarks>
	/// <param name="parent">Parent namespace</param>
	/// <param name="sourceName">Name (will be empty if global)</param>
	/// <param name="fullSourceName">Full name of the namespace</param>
	/// <param name="isGlobal">True if this is the global namespace</param>
	public class UhtNamespace(UhtNamespace? parent, string sourceName, string fullSourceName, bool isGlobal)
	{
		private readonly ConcurrentDictionary<string, UhtNamespace> _children = [];

		/// <summary>
		/// Parent namespace.  If null, then this is the global namespace
		/// </summary>
		public UhtNamespace? Parent { get; init; } = parent;

		/// <summary>
		/// Name of this namespace
		/// </summary>
		public string SourceName { get; init; } = sourceName;

		/// <summary>
		/// The full name of the namespace
		/// </summary>
		public string FullSourceName { get; init; } = fullSourceName;

		/// <summary>
		/// Return the full name of the namespace without and trailing "::"
		/// </summary>
		[JsonIgnore]
		public ReadOnlySpan<char> FullSourceNameWithoutTrailingColons
		{
			get
			{
				ReadOnlySpan<char> namespaceName = FullSourceName.AsSpan();
				if (namespaceName.EndsWith("::", StringComparison.Ordinal))
				{
					namespaceName = namespaceName[..^2];
				}
				return namespaceName;
			}
		}

		/// <summary>
		/// True if this is the global namespace
		/// </summary>
		public bool IsGlobal { get; init; } = isGlobal;

		/// <summary>
		/// Append the body inside the namespace on a single line
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <param name="body">Body of the namespace</param>
		/// <returns>Destination builder</returns>
		public StringBuilder AppendSingleLine(StringBuilder builder, Action<StringBuilder> body)
		{
			ReadOnlySpan<char> namespaceName = FullSourceNameWithoutTrailingColons;
			if (namespaceName.Length > 0)
			{
				builder.Append($"namespace {namespaceName} {{ ");
			}
			body(builder);
			if (namespaceName.Length > 0)
			{
				builder.Append(" }");
			}
			builder.Append("\r\n");
			return builder;
		}

		/// <summary>
		/// Append the body inside the namespace on multiple lines
		/// </summary>
		/// <param name="builder">Destination builder</param>
		/// <param name="body">Body of the namespace</param>
		/// <returns>Destination builder</returns>
		public StringBuilder AppendMultipleLines(StringBuilder builder, Action<StringBuilder> body)
		{
			ReadOnlySpan<char> namespaceName = FullSourceNameWithoutTrailingColons;
			if (namespaceName.Length > 0)
			{
				builder.Append($"namespace {namespaceName}\r\n{{\r\n");
			}
			body(builder);
			if (namespaceName.Length > 0)
			{
				builder.Append($"}} // {namespaceName}\r\n");
			}
			return builder;
		}

		/// <summary>
		/// Add or get the given child namespace
		/// </summary>
		/// <param name="name">Name of the namespace</param>
		/// <returns>Existing or added namespace</returns>
		/// <exception cref="UhtIceException"></exception>
		public UhtNamespace AddChild(string name)
		{
			if (String.IsNullOrEmpty(name))
			{
				throw new UhtIceException("Can not add an empty namespace name");
			}
			return _children.GetOrAdd(name, (name) =>
			{
				string childFullSourceName = $"{FullSourceName}{name}";
				return new(this, name, $"{FullSourceName}{name}::", false);
			});
		}

		/// <summary>
		/// Find an existing namespace
		/// </summary>
		/// <param name="name"></param>
		/// <returns></returns>
		public UhtNamespace? FindChild(string name)
		{
			if (_children.TryGetValue(name, out UhtNamespace? value))
			{
				return value;
			}
			return null;
		}
	}
}
