// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using EpicGames.Core;

namespace EpicGames.UHT.Verse.Utils;

/// <summary>
/// Combination of the verse name and type text in a where clause
/// </summary>
/// <param name="Name"></param>
/// <param name="Type"></param>
public record UhtVerseWhereTypeVariable(StringView Name, StringView Type);

/// <summary>
/// Split the type of a parameter into the type and the names of the type variables declared by a where clause,
/// i.e. "t where t:type, u:subtype(t)" results in "t" and [t, u]
/// </summary>
public record UhtVerseTypeParts
{
	private readonly List<UhtVerseWhereTypeVariable>? _typeVariables = null;

	/// <summary>
	/// The type text appearing before the where clause
	/// </summary>
	public StringView Type { get; }

	/// <summary>
	/// Collection of the type variables contained in the where clause
	/// </summary>
	public IReadOnlyList<UhtVerseWhereTypeVariable>? TypeVariables => _typeVariables;

	/// <summary>
	/// Construct the type info from the type text
	/// </summary>
	/// <param name="typeText"></param>
	public UhtVerseTypeParts(StringView typeText)
	{

		// If we have no where clause, then just return the type text
		(Type, StringView? whereText) = SplitWhereClause(typeText);
		if (whereText == null)
		{
			return;
		}

		// Each constraint is "name:type"
		_typeVariables = [];
		ReadOnlyMemory<char> constraints = whereText.Value.Memory;
		ReadOnlySpan<char> constraintsSpan = constraints.Span;
		int depth = 0;
		int start = 0;
		for (int index = 0; index < constraints.Length; index++)
		{
			char ch = constraintsSpan[index];
			if (ch == '(' || ch == '[' || ch == '{')
			{
				++depth;
			}
			else if (ch == ')' || ch == ']' || ch == '}')
			{
				--depth;
			}
			else if (ch == ',' && depth == 0)
			{
				AddConstraint(constraints[start..index]);
				start = index + 1;
			}
		}
		AddConstraint(constraints[start..]);
	}

	/// <summary>
	/// Given the type text, return the type text split into the type and the where clause
	/// </summary>
	/// <param name="typeText"></param>
	/// <returns></returns>
	public static (StringView typePart, StringView? wherePart) SplitWhereClause(StringView typeText)
	{
		int whereIndex = typeText.Span.FindVerseTopLevelKeyword("where");
		if (whereIndex < 0)
		{
			return (new(typeText.Memory.Trim()), null);
		}
		else
		{
			return (new(typeText.Memory[..whereIndex].Trim()), new(typeText.Memory[(whereIndex + "where".Length)..].Trim()));
		}
	}

	private void AddConstraint(ReadOnlyMemory<char> constraint)
	{
		int colonIndex = constraint.Span.IndexOf(':');
		ReadOnlyMemory<char> name = (colonIndex >= 0 ? constraint[..colonIndex] : constraint).Trim();
		ReadOnlyMemory<char> type = colonIndex >= 0 ? constraint[(colonIndex + 1)..].Trim() : new();
		if (name.Length > 0)
		{
			_typeVariables!.Add(new(new(name), new(type)));
		}
	}
}

