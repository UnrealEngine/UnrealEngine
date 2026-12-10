// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Runtime.InteropServices;
using EpicGames.UHT.Types;
using EpicGames.UHT.Verse.Types;

namespace EpicGames.UHT.Utils;

/// <summary>
/// Collection of C++ types that are then resolved against Verse types.  Contains enough information
/// to for generating errors regarding missing Verse and missing C++ declarations.
/// </summary>
/// <typeparam name="TCppType"></typeparam>
/// <typeparam name="TVerseType"></typeparam>
public class UhtResolvableTypes<TCppType, TVerseType> where TCppType : UhtType where TVerseType : UhtVerseType
{
	private readonly Dictionary<string, UhtValueFastList<TCppType>> _cppTypeLookup = [];
	private readonly Dictionary<TCppType, TVerseType> _resolvedTypes = [];
	private readonly List<TVerseType> _unresolvedVerseTypes = [];

	/// <summary>
	/// Return the collect of all matching types
	/// </summary>
	public IReadOnlyDictionary<TCppType, TVerseType> ResolvedTypes => _resolvedTypes;

	/// <summary>
	/// Add a cpp type.  Multiple cpp types can have the same name
	/// </summary>
	/// <param name="name">The name of the type</param>
	/// <param name="type">The type in question</param>
	public void AddCppType(string name, TCppType type)
	{
		ref UhtValueFastList<TCppType> list = ref CollectionsMarshal.GetValueRefOrAddDefault(_cppTypeLookup, name, out bool _);
		list.Add(type);
	}

	/// <summary>
	/// Return the list of types associated with the name
	/// </summary>
	/// <param name="name">Name of the type to find</param>
	/// <returns>List of types</returns>
	public UhtValueFastList<TCppType> FindCppType(string name)
	{
		return _cppTypeLookup.TryGetValue(name, out UhtValueFastList<TCppType> list) ? list : new();
	}

	/// <summary>
	/// Add a match between a cpp and verse type
	/// </summary>
	/// <param name="cppType"></param>
	/// <param name="verseType"></param>
	public void AddResolution(TCppType? cppType, TVerseType verseType)
	{
		if (cppType == null)
		{
			_unresolvedVerseTypes.Add(verseType);
		}
		else
		{
			if (_resolvedTypes.TryGetValue(cppType, out TVerseType? existing))
			{
				cppType.LogError($"'{cppType.SourceName} has already been associated with Verse type '{existing.Name}'.  Resolution code will need to be strengthened.");
				return;
			}
			_resolvedTypes.Add(cppType, verseType);
		}
	}

	/// <summary>
	/// Return an enumeration of all C++ types that failed to resolve
	/// </summary>
	/// <returns></returns>
	public IEnumerable<TCppType> GetUnresolvedCppTypes()
	{
		foreach (UhtValueFastList<TCppType> types in _cppTypeLookup.Values)
		{
			foreach (TCppType type in types)
			{
				if (!_resolvedTypes.ContainsKey(type))
				{
					yield return type;
				}
			}
		}
	}

	/// <summary>
	/// Return an enumeration of all Verse types that failed to resolve
	/// </summary>
	/// <returns></returns>
	public IEnumerable<TVerseType> GetUnresolvedVerseTypes() => _unresolvedVerseTypes;
}

/// <summary>
/// Resolution results where a match and collection of mismatches are returned
/// </summary>
/// <typeparam name="TCppType"></typeparam>
public struct UhtResolvedType<TCppType> where TCppType : UhtType
{
	private UhtValueFastList<TCppType> _matches;
	private UhtValueFastList<(TCppType, string)> _mismatches;

	/// <summary>
	/// Collection of matches
	/// </summary>
	public readonly UhtValueFastList<TCppType> Matches => _matches;

	/// <summary>
	/// Collection of mismatches and the reason they don't match
	/// </summary>
	public readonly UhtValueFastList<(TCppType, string)> Mismatches => _mismatches;

	/// <summary>
	/// Add to the collection of matches
	/// </summary>
	/// <param name="type">Matching type</param>
	public void AddMatch(TCppType type)
	{
		_matches.Add(type);
	}

	/// <summary>
	/// Add a mismatch to the mismatch collection
	/// </summary>
	/// <param name="type">Type of the mismatch</param>
	/// <param name="reason">Reason for the mismatch</param>
	public void AddMismatch(TCppType type, string reason)
	{
		_mismatches.Add((type, reason));
	}
}

