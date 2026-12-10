// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections;

namespace UnrealBuildTool;

/// <summary>
/// Comparison and display of rules values read through reflection, where the static type is not known. Collections are handled recursively.
/// </summary>
static class RulesValue
{
	/// <summary>
	/// Checks whether two values are equivalent
	/// </summary>
	public static bool Matches(object? value, object? otherValue)
	{
		if (value == null || otherValue == null)
		{
			return value == otherValue;
		}

		// Compared by key, so insertion order is not significant
		if (value is IDictionary dictionary && otherValue is IDictionary otherDictionary)
		{
			return dictionary.Count == otherDictionary.Count
				&& GetEntries(dictionary).All(x => otherDictionary.Contains(x.Key) && Matches(x.Value, otherDictionary[x.Key]));
		}

		if (value is IEnumerable sequence and not string && otherValue is IEnumerable otherSequence)
		{
			object?[] items = [.. sequence.Cast<object?>()];
			object?[] otherItems = [.. otherSequence.Cast<object?>()];
			return items.Length == otherItems.Length && items.Zip(otherItems).All(x => Matches(x.First, x.Second));
		}

		return value.Equals(otherValue);
	}

	/// <summary>
	/// Formats a value for display
	/// </summary>
	public static string Format(object? value)
	{
		switch (value)
		{
			case null:
				return "null";
			case string stringValue:
				return $"\"{stringValue}\"";
			case IDictionary dictionary:
				return Enclose("{", GetEntries(dictionary).Select(x => $"{Format(x.Key)}: {Format(x.Value)}"), "}");
			case IEnumerable enumerable:
				return Enclose("[", enumerable.Cast<object?>().Select(Format), "]");
			default:
				return value.ToString() ?? String.Empty;
		}
	}

	/// <summary>
	/// Converts a value into a form that can be written as json, using the name for enums and the contents for collections
	/// </summary>
	public static object? ToJson(object? value)
	{
		switch (value)
		{
			case null:
			case string:
			case bool:
				return value;
			case Enum:
				return value.ToString();
			case IDictionary dictionary:
				SortedDictionary<string, object?> entries = new(StringComparer.Ordinal);
				foreach ((object key, object? entryValue) in GetEntries(dictionary))
				{
					entries[key.ToString() ?? String.Empty] = ToJson(entryValue);
				}
				return entries;
			case IEnumerable enumerable:
				return enumerable.Cast<object?>().Select(ToJson).ToArray();
			case IConvertible:
				return value;
			default:
				return value.ToString();
		}
	}

	/// <summary>
	/// Enumerates a non-generic dictionary. Enumerating as IEnumerable is not equivalent - Dictionary yields KeyValuePair, not DictionaryEntry.
	/// </summary>
	static IEnumerable<(object Key, object? Value)> GetEntries(IDictionary dictionary)
	{
		IDictionaryEnumerator enumerator = dictionary.GetEnumerator();
		while (enumerator.MoveNext())
		{
			yield return (enumerator.Key, enumerator.Value);
		}
	}

	static string Enclose(string open, IEnumerable<string> items, string close)
	{
		string contents = String.Join(", ", items);
		return contents.Length == 0 ? $"{open}{close}" : $"{open} {contents} {close}";
	}
}
