// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using System.Text.RegularExpressions;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Types of config file hierarchy
	/// </summary>
	public enum ConfigHierarchyType
	{
		/// <summary>
		/// BaseGame.ini, DefaultGame.ini, etc...
		/// </summary>
		Game,

		/// <summary>
		/// BaseEngine.ini, DefaultEngine.ini, etc...
		/// </summary>
		Engine,

		/// <summary>
		/// BaseEditor.ini, DefaultEditor.ini, etc...
		/// </summary>
		Editor,

		/// <summary>
		/// BaseEditorPerProjectUserSettings.ini, DefaultEditorPerProjectUserSettings.ini, etc..
		/// </summary>
		EditorPerProjectUserSettings,

		/// <summary>
		/// BaseEncryption.ini, DefaultEncryption.ini, etc..
		/// </summary>
		Encryption,

		/// <summary>
		/// BaseCrypto.ini, DefaultCrypto.ini, etc..
		/// </summary>
		Crypto,

		/// <summary>
		/// BaseEditorSettings.ini, DefaultEditorSettings.ini, etc...
		/// </summary>
		EditorSettings,

		/// <summary>
		/// BaseInstallBundle.ini, DefaultInstallBundle.ini, etc...
		/// </summary>
		InstallBundle,

		/// <summary>
		/// BasePakFileRules.ini, DefaultPakFileRules.ini, etc, etc....
		/// </summary>
		PakFileRules,
	}

	/// <summary>
	/// Stores a set of merged key/value pairs for a config section
	/// </summary>
	public class ConfigHierarchySection
	{
		/// <summary>
		/// Map of key names to their values
		/// </summary>
		readonly Dictionary<string, List<string>> _keyToValue = new(StringComparer.InvariantCultureIgnoreCase);

		/// <summary>
		/// List of key names in the order they were first added (preserves INI file order)
		/// </summary>
		readonly List<string> _keyOrder = [];

		/// <summary>
		/// List of (key, value) pairs in the exact order they were added from INI file
		/// Preserves interleaved order of array elements with different keys (e.g., +Steps= and +Steps[Variant]=)
		/// </summary>
		readonly List<(string Key, string Value)> _arrayElementOrder = [];

		/// <summary>
		/// Construct a merged config section from the given per-file config sections
		/// </summary>
		/// <param name="fileSections">Config sections from individual files</param>
		public ConfigHierarchySection(IEnumerable<ConfigFileSection> fileSections)
		{
			foreach (ConfigFileSection fileSection in fileSections)
			{
				foreach (ConfigLine line in fileSection.Lines)
				{
					if (line.Action == ConfigLineAction.RemoveKey)
					{
						_keyToValue.Remove(line.Key);
						_keyOrder.RemoveAll(k => k.Equals(line.Key, StringComparison.OrdinalIgnoreCase));
						_arrayElementOrder.RemoveAll(pair => pair.Key.Equals(line.Key, StringComparison.OrdinalIgnoreCase));
						continue;
					}

					// Find or create the values for this key
					List<string>? values;

					if (_keyToValue.TryGetValue(line.Key, out values))
					{
						// Update the existing list
						if (line.Action == ConfigLineAction.Set)
						{
							values.Clear();
							values.Add(line.Value);
							// Track order: when Set clears the array, also remove all previous entries for this key
							_arrayElementOrder.RemoveAll(pair => pair.Key.Equals(line.Key, StringComparison.OrdinalIgnoreCase));
							_arrayElementOrder.Add((line.Key, line.Value));
						}
						else if (line.Action == ConfigLineAction.Add)
						{
							values.Add(line.Value);
							_arrayElementOrder.Add((line.Key, line.Value));
						}
						else if (line.Action == ConfigLineAction.RemoveKeyValue)
						{
							values.RemoveAll(x => x.Equals(line.Value, StringComparison.OrdinalIgnoreCase));
							// Also remove from order tracking
							_arrayElementOrder.RemoveAll(pair => pair.Key.Equals(line.Key, StringComparison.OrdinalIgnoreCase) && pair.Value.Equals(line.Value, StringComparison.OrdinalIgnoreCase));
						}
					}
					else
					{
						// If it's a set or add action, create and add a new list
						if (line.Action == ConfigLineAction.Set || line.Action == ConfigLineAction.Add)
						{
							values = [line.Value];
							_keyToValue.Add(line.Key, values);
							_keyOrder.Add(line.Key);
							_arrayElementOrder.Add((line.Key, line.Value));
						}
					}
				}
			}
		}

		/// <summary>
		/// Returns a list of key names
		/// </summary>
		public IEnumerable<string> KeyNames => _keyOrder;

		/// <summary>
		/// Tries to find the value for a given key
		/// </summary>
		/// <param name="keyName">The key name to search for</param>
		/// <param name="value">On success, receives the corresponding value</param>
		/// <returns>True if the key was found, false otherwise</returns>
		public bool TryGetValue(string keyName, [NotNullWhen(true)] out string? value)
		{
			List<string>? valuesList;
			if (_keyToValue.TryGetValue(keyName, out valuesList) && valuesList.Count > 0)
			{
				value = valuesList[0];
				return true;
			}
			else
			{
				value = null;
				return false;
			}
		}

		/// <summary>
		/// Tries to find the values for a given key
		/// </summary>
		/// <param name="keyName">The key name to search for</param>
		/// <param name="values">On success, receives a list of the corresponding values</param>
		/// <returns>True if the key was found, false otherwise</returns>
		public bool TryGetValues(string keyName, [NotNullWhen(true)] out IReadOnlyList<string>? values)
		{
			List<string>? valuesList;
			if (_keyToValue.TryGetValue(keyName, out valuesList))
			{
				values = valuesList;
				return true;
			}
			else
			{
				values = null;
				return false;
			}
		}

		/// <summary>
		/// Returns array elements in the exact order they were added from INI files.
		/// Preserves interleaving of elements with different keys (e.g., +Steps= and +Steps[Variant]=)
		/// </summary>
		public IReadOnlyList<(string Key, string Value)> GetArrayElementsInOrder()
		{
			return _arrayElementOrder;
		}
	}

	/// <summary>
	/// Encapsulates a hierarchy of config files, merging sections from them together on request 
	/// </summary>
	public sealed class ConfigHierarchy : IDisposable
	{
		/// <summary>
		/// Array of 
		/// </summary>
		readonly ConfigFile[] _files;

		/// <summary>
		/// Set of file references
		/// </summary>
		public IEnumerable<FileReference> FileReferences { get; }

		/// <summary>
		/// Cache of requested config sections
		/// </summary>
		readonly ConcurrentDictionary<string, Lazy<ConfigHierarchySection>> _nameToSection = new(StringComparer.InvariantCultureIgnoreCase);

		/// <summary>
		/// Construct a config hierarchy from the given files
		/// </summary>
		/// <param name="files">Set of files to include (in order)</param>
		/// <param name="fileReferences">Set of file paths, for tracking</param>
		public ConfigHierarchy(IEnumerable<ConfigFile> files, IEnumerable<FileReference>? fileReferences = null)
		{
			_files = [.. files];
			FileReferences = fileReferences ?? [];
		}

		#region IDisposible
		/// <inheritdoc/>
		public void Dispose()
		{
		}
		#endregion

		/// <summary>
		/// Names of all sections in all config files
		/// </summary>
		/// <returns></returns>
		public HashSet<string> SectionNames => [.. _files.SelectMany(x => x.SectionNames)];

		/// <summary>
		/// Finds a config section with the given name
		/// </summary>
		/// <param name="sectionName">Name of the section to look for</param>
		/// <returns>The merged config section</returns>
		public ConfigHierarchySection FindSection(string sectionName)
		{
			return _nameToSection.GetOrAdd(sectionName, new Lazy<ConfigHierarchySection>(() =>
			{
				// Find all the raw sections from the file hierarchy
				List<ConfigFileSection> rawSections = [];
				foreach (ConfigFile file in _files)
				{
					ConfigFileSection? rawSection;
					if (file.TryGetSection(sectionName, out rawSection))
					{
						rawSections.Add(rawSection);
					}
				}

				// Merge them together and add it to the cache
				return new ConfigHierarchySection(rawSections);
			})).Value;
		}

		/// <summary>
		/// Legacy function for ease of transition from ConfigCacheIni to ConfigHierarchy. Gets a bool with the given key name.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetBool(string sectionName, string keyName, out bool value)
		{
			return TryGetValue(sectionName, keyName, out value);
		}

		/// <summary>
		/// Legacy function for ease of transition from ConfigCacheIni to ConfigHierarchy. Gets an array with the given key name, returning null on failure.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="values">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetArray(string sectionName, string keyName, [NotNullWhen(true)] out List<string>? values)
		{
			IReadOnlyList<string>? valuesEnumerable;
			if (TryGetValues(sectionName, keyName, out valuesEnumerable))
			{
				values = [.. valuesEnumerable];
				return true;
			}
			else
			{
				values = null;
				return false;
			}
		}

		/// <summary>
		/// Legacy function for ease of transition from ConfigCacheIni to ConfigHierarchy. Gets a string with the given key name, returning an empty string on failure.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetString(string sectionName, string keyName, out string value)
		{
			string? retrievedValue;
			if (TryGetValue(sectionName, keyName, out retrievedValue))
			{
				value = retrievedValue;
				return true;
			}
			else
			{
				value = "";
				return false;
			}
		}

		/// <summary>
		/// Legacy function for ease of transition from ConfigCacheIni to ConfigHierarchy. Gets an int with the given key name.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetInt32(string sectionName, string keyName, out int value)
		{
			return TryGetValue(sectionName, keyName, out value);
		}

		/// <summary>
		/// Gets a single string value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string sectionName, string keyName, [NotNullWhen(true)] out string? value)
		{
			return FindSection(sectionName).TryGetValue(keyName, out value);
		}

		/// <summary>
		/// Gets a single bool value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string sectionName, string keyName, out bool value)
		{
			string? text;
			if (!TryGetValue(sectionName, keyName, out text))
			{
				value = false;
				return false;
			}
			return TryParse(text, out value);
		}

		/// <summary>
		/// Gets a single Int32 value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string sectionName, string keyName, out int value)
		{
			string? text;
			if (!TryGetValue(sectionName, keyName, out text))
			{
				value = 0;
				return false;
			}
			return TryParse(text, out value);
		}

		/// <summary>
		/// Gets a single GUID value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string sectionName, string keyName, out Guid value)
		{
			string? text;
			if (!TryGetValue(sectionName, keyName, out text))
			{
				value = Guid.Empty;
				return false;
			}
			return TryParse(text, out value);
		}

		/// <summary>
		/// Gets a single-precision floating point value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string sectionName, string keyName, out float value)
		{
			string? text;
			if (!TryGetValue(sectionName, keyName, out text))
			{
				value = 0;
				return false;
			}
			return TryParse(text, out value);
		}

		/// <summary>
		/// Gets a double-precision floating point value associated with the specified key.
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string sectionName, string keyName, out double value)
		{
			string? text;
			if (!TryGetValue(sectionName, keyName, out text))
			{
				value = 0;
				return false;
			}
			return TryParse(text, out value);
		}

		/// <summary>
		/// Gets an enumeration value associated with the specified key.
		/// </summary>
		/// <typeparam name="T"></typeparam>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue<T>(string sectionName, string keyName, out T value) where T : struct
		{
			string? text;
			if (!TryGetValue(sectionName, keyName, out text))
			{
				value = default;
				return false;
			}
			return Enum.TryParse<T>(text, out value);
		}

		/// <summary>
		/// Gets a map (UE <c>TMap&lt;FString, FString&gt;</c>) associated with the specified key, parsed from the
		/// inline map format (eg. <c>(("Key1","Value1"),("Key2","Value2"))</c>). Simplifies reading config TMap
		/// properties
		/// </summary>
		/// <param name="sectionName">Section name</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">On success, receives the parsed key/value pairs (with quotes trimmed)</param>
		/// <returns>True if the key exists and every value line could be parsed as a map</returns>
		public bool TryGetValue(string sectionName, string keyName, [NotNullWhen(true)] out Dictionary<string, string>? value)
		{
			IReadOnlyList<string>? lines;
			if (!TryGetValues(sectionName, keyName, out lines) || lines.Count == 0)
			{
				value = null;
				return false;
			}

			Dictionary<string, string> map = new(StringComparer.OrdinalIgnoreCase);
			foreach (string line in lines)
			{
				if (!TryParseAsMap(line, out Dictionary<string, string>? lineMap))
				{
					value = null;
					return false;
				}
				foreach (KeyValuePair<string, string> pair in lineMap)
				{
					map[pair.Key] = pair.Value;
				}
			}

			value = map;
			return true;
		}

		/// <summary>
		/// Gets all values associated with the specified key
		/// </summary>
		/// <param name="sectionName">Section where the key is located</param>
		/// <param name="keyName">Key name</param>
		/// <param name="values">Copy of the list containing all values associated with the specified key</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValues(string sectionName, string keyName, [NotNullWhen(true)] out IReadOnlyList<string>? values)
		{
			return FindSection(sectionName).TryGetValues(keyName, out values);
		}

		/// <summary>
		/// Gets the value for the given type. Can return a full struct hierarchy.
		/// </summary>
		/// <param name="sectionName">Section where the key is located</param>
		/// <param name="keyName">Key name</param>
		/// <param name="value">Value hierarchy associated with the specified key. All field names must exist</param>
		/// <returns>True if the key exists and could be parsed</returns>
		public bool TryGetValueGeneric<T>(string sectionName, string keyName, [NotNullWhen(true)] out T? value) where T : new()
		{
			if (TryGetValue(sectionName, keyName, out string? line))
			{
				return ConfigValueParser.TryParseGeneric(line, out value);
			}

			value = default;
			return false;
		}

		/// <summary>
		/// Gets the array of values for the given type. Can return a full struct hierarchy.
		/// </summary>
		/// <param name="sectionName">Section where the key is located</param>
		/// <param name="keyName">Key name</param>
		/// <param name="values">Array of values associated with the specified key. All field names must exist</param>
		/// <returns>True if the key exists and could be parsed</returns>
		public bool TryGetValuesGeneric<T>(string sectionName, string keyName, [NotNullWhen(true)] out T[]? values) where T : new()
		{
			if (TryGetValues(sectionName, keyName, out IReadOnlyList<string>? lines))
			{
				return ConfigValueParser.TryParseArrayGeneric([.. lines], out values);
			}

			values = null;
			return false;
		}

		/// <summary>
		/// Parse a string as a boolean value
		/// </summary>
		/// <param name="text">The text to parse</param>
		/// <param name="value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string text, out bool value)
		{
			// C# Boolean type expects "False" or "True" but since we're not case sensitive, we need to suppor that manually
			if (text == "1" || text.Equals("true", StringComparison.OrdinalIgnoreCase))
			{
				value = true;
				return true;
			}
			else if (text == "0" || text.Equals("false", StringComparison.OrdinalIgnoreCase))
			{
				value = false;
				return true;
			}
			else
			{
				value = false;
				return false;
			}
		}

		/// <summary>
		/// Parse a string as an integer value
		/// </summary>
		/// <param name="text">The text to parse</param>
		/// <param name="value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string text, out int value)
		{
			return Int32.TryParse(text, out value);
		}

		/// <summary>
		/// Parse a string as a GUID value
		/// </summary>
		/// <param name="text">The text to parse</param>
		/// <param name="value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string text, out Guid value)
		{
			bool textContainsAbcd =
				text.Contains("A=", StringComparison.Ordinal) &&
				text.Contains("B=", StringComparison.Ordinal) &&
				text.Contains("C=", StringComparison.Ordinal) &&
				text.Contains("D=", StringComparison.Ordinal);
			if (textContainsAbcd)
			{
				char[] separators = ['(', ')', '=', ',', ' ', 'A', 'B', 'C', 'D'];
				string[] componentValues = text.Split(separators, StringSplitOptions.RemoveEmptyEntries);
				if (componentValues.Length == 4)
				{
					StringBuilder hexString = new();
					for (int componentIndex = 0; componentIndex < 4; componentIndex++)
					{
						int integerValue;
						if (!Int32.TryParse(componentValues[componentIndex], out integerValue))
						{
							value = Guid.Empty;
							return false;
						}
						hexString.Append(integerValue.ToString("X8"));
					}
					text = hexString.ToString();
				}
			}
			return Guid.TryParseExact(text, "N", out value);
		}

		/// <summary>
		/// Parse a string as a single-precision floating point value
		/// </summary>
		/// <param name="text">The text to parse</param>
		/// <param name="value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string text, out float value)
		{
			if (text.EndsWith('f'))
			{
				return Single.TryParse(text.AsSpan(0, text.Length - 1), out value);
			}
			else
			{
				return Single.TryParse(text, out value);
			}
		}

		/// <summary>
		/// Parse a string as a double-precision floating point value
		/// </summary>
		/// <param name="text">The text to parse</param>
		/// <param name="value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string text, out double value)
		{
			if (text.EndsWith('f'))
			{
				return Double.TryParse(text.AsSpan(0, text.Length - 1), out value);
			}
			else
			{
				return Double.TryParse(text, out value);
			}
		}

		/// <summary>
		/// Attempts to parse the given line as a UE config object (eg. (Name="Foo",Number=1234)).
		/// </summary>
		/// <param name="line">Line of text to parse</param>
		/// <param name="properties">Receives key/value pairs for the config object</param>
		/// <returns>True if an object was parsed, false otherwise</returns>
		public static bool TryParse(string line, [NotNullWhen(true)] out Dictionary<string, string>? properties)
		{
			// Convert the string to a zero-terminated array, to make parsing easier.
			char[] chars = new char[line.Length + 1];
			line.CopyTo(0, chars, 0, line.Length);

			// Get the opening paren
			int idx = 0;
			while (Char.IsWhiteSpace(chars[idx]))
			{
				idx++;
			}
			if (chars[idx] != '(')
			{
				properties = null;
				return false;
			}

			// Read to the next token
			idx++;
			while (Char.IsWhiteSpace(chars[idx]))
			{
				idx++;
			}

			// Create the dictionary to receive the new properties
			Dictionary<string, string> newProperties = [];

			// Read a sequence of key/value pairs
			StringBuilder value = new();
			if (chars[idx] != ')')
			{
				for (; ; )
				{
					// Find the end of the name
					int nameIdx = idx;
					while (Char.IsLetterOrDigit(chars[idx]) || chars[idx] == '_')
					{
						idx++;
					}
					if (idx == nameIdx)
					{
						properties = null;
						return false;
					}

					// Extract the key string, and make sure it hasn't already been added
					string key = new(chars, nameIdx, idx - nameIdx);
					if (newProperties.ContainsKey(key))
					{
						properties = null;
						return false;
					}

					// Consume the equals character
					while (Char.IsWhiteSpace(chars[idx]))
					{
						idx++;
					}
					if (chars[idx] != '=')
					{
						properties = null;
						return false;
					}

					// Move to the value
					idx++;
					while (Char.IsWhiteSpace(chars[idx]))
					{
						idx++;
					}

					// Parse the value
					value.Clear();
					if (Char.IsLetterOrDigit(chars[idx]) || chars[idx] == '_' || chars[idx] == '-')
					{
						while (Char.IsLetterOrDigit(chars[idx]) || chars[idx] == '_' || chars[idx] == '-' || chars[idx] == '.')
						{
							value.Append(chars[idx]);
							idx++;
						}
					}
					else if (chars[idx] == '\"')
					{
						idx++;
						for (; chars[idx] != '\"'; idx++)
						{
							if (chars[idx] == '\0')
							{
								properties = null;
								return false;
							}
							else
							{
								value.Append(chars[idx]);
							}
						}
						idx++;
					}
					else if (chars[idx] == '(')
					{
						value.Append(chars[idx++]);

						bool inQuotes = false;
						for (int nesting = 1; nesting > 0; idx++)
						{
							if (chars[idx] == '\0')
							{
								properties = null;
								return false;
							}
							else if (chars[idx] == '(' && !inQuotes)
							{
								nesting++;
							}
							else if (chars[idx] == ')' && !inQuotes)
							{
								nesting--;
							}
							else if (chars[idx] == '\"' || chars[idx] == '\'')
							{
								inQuotes ^= true;
							}
							value.Append(chars[idx]);
						}
					}
					else if (chars[idx] != ')' && chars[idx] != ',')
					{
						properties = null;
						return false;
					}

					// Extract the value string
					newProperties[key] = value.ToString();

					// Move to the separator
					while (Char.IsWhiteSpace(chars[idx]))
					{
						idx++;
					}
					if (chars[idx] == ')')
					{
						break;
					}
					if (chars[idx] != ',')
					{
						properties = null;
						return false;
					}

					// Move to the next field
					idx++;
					while (Char.IsWhiteSpace(chars[idx]))
					{
						idx++;
					}
				}
			}

			// Make sure we're at the end of the string
			idx++;
			while (Char.IsWhiteSpace(chars[idx]))
			{
				idx++;
			}
			if (chars[idx] != '\0')
			{
				properties = null;
				return false;
			}

			properties = newProperties;
			return true;
		}

		/// <summary>
		/// Attempts to parse the given line as a UE config array (eg. ("one", "two", "three") ).
		/// </summary>
		/// <param name="line">Line of text to parse</param>
		/// <param name="array">Receives array for the config array</param>
		/// <returns>True if an array was parsed, false otherwise</returns>
		public static bool TryParse(string line, [NotNullWhen(true)] out string[]? array)
		{
			// Convert the string to a zero-terminated array, to make parsing easier.
			char[] chars = new char[line.Length + 1];
			line.CopyTo(0, chars, 0, line.Length);

			// Get the opening paren
			int idx = 0;
			while (Char.IsWhiteSpace(chars[idx]))
			{
				idx++;
			}
			if (chars[idx] != '(')
			{
				array = null;
				return false;
			}

			// Read to the next token
			idx++;
			while (Char.IsWhiteSpace(chars[idx]))
			{
				idx++;
			}

			// Create the list to receive the new items
			List<string> newArray = [];

			// Read a sequence items
			StringBuilder value = new();
			if (chars[idx] != ')')
			{
				for (; ; )
				{
					// Skip whitespace
					while (Char.IsWhiteSpace(chars[idx]))
					{
						idx++;
					}

					// Parse the value
					value.Clear();
					if (Char.IsLetterOrDigit(chars[idx]) || chars[idx] == '_' || chars[idx] == '-')
					{
						while (Char.IsLetterOrDigit(chars[idx]) || chars[idx] == '_' || chars[idx] == '-' || chars[idx] == '.')
						{
							value.Append(chars[idx]);
							idx++;
						}
					}
					else if (chars[idx] == '\"')
					{
						idx++;
						for (; chars[idx] != '\"'; idx++)
						{
							if (chars[idx] == '\0')
							{
								array = null;
								return false;
							}
							else
							{
								value.Append(chars[idx]);
							}
						}
						idx++;
					}
					else if (chars[idx] == '(')
					{
						value.Append(chars[idx++]);

						bool inQuotes = false;
						for (int nesting = 1; nesting > 0; idx++)
						{
							if (chars[idx] == '\0')
							{
								array = null;
								return false;
							}
							else if (chars[idx] == '(' && !inQuotes)
							{
								nesting++;
							}
							else if (chars[idx] == ')' && !inQuotes)
							{
								nesting--;
							}
							else if (chars[idx] == '\"' || chars[idx] == '\'')
							{
								inQuotes ^= true;
							}
							value.Append(chars[idx]);
						}
					}
					else
					{
						array = null;
						return false;
					}

					// Store the item
					newArray.Add(value.ToString());

					// Move to the separator
					while (Char.IsWhiteSpace(chars[idx]))
					{
						idx++;
					}
					if (chars[idx] == ')')
					{
						break;
					}
					if (chars[idx] != ',')
					{
						array = null;
						return false;
					}

					// Move to the next field
					idx++;
					while (Char.IsWhiteSpace(chars[idx]))
					{
						idx++;
					}
				}
			}

			// Make sure we're at the end of the string
			idx++;
			while (Char.IsWhiteSpace(chars[idx]))
			{
				idx++;
			}
			if (chars[idx] != '\0')
			{
				array = null;
				return false;
			}

			array = [.. newArray];
			return true;
		}

		/// <summary>
		/// Attempts to parse the given line as a UE map (eg. (("key1","value1"), ("key2","value2")).
		/// </summary>
		/// <param name="line">Line of text to parse</param>
		/// <param name="map">Receives dictionary for the config map</param>
		/// <returns>True if a map was parsed, false otherwise</returns>
		public static bool TryParseAsMap(string line, [NotNullWhen(true)] out Dictionary<string, string>? map)
		{
			// read outer array
			if (!TryParse(line, out string[]? array))
			{
				map = null;
				return false;
			}

			// read each pair - they're stored in the same way as an array of 2
			Dictionary<string, string> newMap = [];
			foreach (string arrayItem in array)
			{
				if (!TryParse(arrayItem, out string[]? pairs) || pairs.Length != 2)
				{
					map = null;
					return false;
				}

				newMap[pairs[0]] = pairs[1];
			}

			map = newMap;
			return true;
		}

		class ConfigLayerExpansion
		{
			// a set of replacements from the source file to possible other files
			public string? Before1 = null;
			public string? After1 = null;
			public string? Before2 = null;
			public string? After2 = null;
		};

		static readonly string[] s_configLayers =
		[
			// Engine/Base.ini
			"{ENGINE}/Config/Base.ini",
			// Engine/Base*.ini
 			"{ENGINE}/Config/Base{TYPE}.ini",
			// Engine/Platform/BasePlatform*.ini
			"{ENGINE}/Config/{PLATFORM}/Base{PLATFORM}{TYPE}.ini",
			// Project/Default*.ini
			"{PROJECT}/Config/Default{TYPE}.ini",
			// Project/Generated*.ini  this is reserved for files which are generated by buildmachine processes (i.e. should never be checked in)
			"{PROJECT}/Config/Generated{TYPE}.ini",
			// Project/Config/Custom/CustomConfig/Default*.ini only if CustomConfig is defined
			"{PROJECT}/Config/Custom/{CUSTOMCONFIG}/Default{TYPE}.ini",
			// Engine/Platform/Platform*.ini
			"{ENGINE}/Config/{PLATFORM}/{PLATFORM}{TYPE}.ini",
			// Project/Platform/Platform*.ini
			"{PROJECT}/Config/{PLATFORM}/{PLATFORM}{TYPE}.ini",
			// Project/Platform/GeneratedPlatform*.ini  this is reserved for files which are generated by buildmachine processes (i.e. should never be checked in)
			"{PROJECT}/Config/{PLATFORM}/Generated{PLATFORM}{TYPE}.ini",
			// Project/Platform/Custom/CustomConfig/Platform*.ini only if CustomConfig is defined
			"{PROJECT}/Config/{PLATFORM}/Custom/{CUSTOMCONFIG}/{PLATFORM}{TYPE}.ini",
			// Project/Platform/Custom/CustomConfig/GeneratedPlatform*.ini only if CustomConfig is defined. This is reserved for files which are generated by buildmachine processes (i.e. should never be checked in).
			"{PROJECT}/Config/{PLATFORM}/Custom/{CUSTOMCONFIG}/Generated{PLATFORM}{TYPE}.ini",
			// AppSettings/.../System*.ini
			"{APPSETTINGS}/Unreal Engine/Engine/Config/System{TYPE}.ini",
			"{APPSETTINGS}/UnrealEngine/Engine/Config/System{TYPE}.ini",
			// UserSettings/.../User*.ini
			"{USERSETTINGS}/Unreal Engine/Engine/Config/User{TYPE}.ini",
			"{USERSETTINGS}/UnrealEngine/Engine/Config/User{TYPE}.ini",
			// UserDir/.../User*.ini
			"{USER}/Unreal Engine/Engine/Config/User{TYPE}.ini",
			"{USER}/UnrealEngine/Engine/Config/User{TYPE}.ini",
			// Project/User*.ini
			"{PROJECT}/Config/User{TYPE}.ini",
		];

		static readonly ConfigLayerExpansion[] s_configLayerExpansions =
		[
			// The base expansion (ie, no expansion)
			new ConfigLayerExpansion { }, 
			// Restricted Locations
			new ConfigLayerExpansion { Before1 = "{ENGINE}/", After1 = "{ENGINE}/Restricted/NotForLicensees/", Before2 = "{PROJECT}/Config/", After2 = "{RESTRICTEDPROJECT_NFL}/Config/" },
			new ConfigLayerExpansion { Before1 = "{ENGINE}/", After1 = "{ENGINE}/Restricted/NoRedist/",         Before2 = "{PROJECT}/Config/", After2 = "{RESTRICTEDPROJECT_NR}/Config/" },
			new ConfigLayerExpansion { Before1 = "{ENGINE}/", After1 = "{ENGINE}/Restricted/LimitedAccess/",    Before2 = "{PROJECT}/Config/", After2 = "{RESTRICTEDPROJECT_LA}/Config/" },
			// Platform Extensions
			new ConfigLayerExpansion { Before1 = "{ENGINE}/Config/{PLATFORM}/", After1 = "{EXTENGINE}/Config/",    Before2 = "{PROJECT}/Config/{PLATFORM}/", After2 = "{EXTPROJECT}/Config/" },
			// Platform Extensions in Restricted Locations
			new ConfigLayerExpansion { Before1 = "{ENGINE}/Config/{PLATFORM}/", After1 = "{ENGINE}/Restricted/NotForLicensees/Platforms/{PLATFORM}/Config/",   Before2 = "{PROJECT}/Config/{PLATFORM}/", After2 = "{RESTRICTEDPROJECT_NFL}/Platforms/{PLATFORM}/{OPT_SUBDIR}Config/" },
			new ConfigLayerExpansion { Before1 = "{ENGINE}/Config/{PLATFORM}/", After1 = "{ENGINE}/Restricted/NoRedist/Platforms/{PLATFORM}/Config/",          Before2 = "{PROJECT}/Config/{PLATFORM}/", After2 = "{RESTRICTEDPROJECT_NR}/Platforms/{PLATFORM}/{OPT_SUBDIR}Config/" },
			new ConfigLayerExpansion { Before1 = "{ENGINE}/Config/{PLATFORM}/", After1 = "{ENGINE}/Restricted/LimitedAccess/Platforms/{PLATFORM}/Config/",     Before2 = "{PROJECT}/Config/{PLATFORM}/", After2 = "{RESTRICTEDPROJECT_LA}/Platforms/{PLATFORM}/{OPT_SUBDIR}Config/" },
		];

		private static string PerformBasicReplacements(string inString, string baseIniName, string customConfig)
		{
			string outString = inString.Replace("{TYPE}", baseIniName, StringComparison.Ordinal);

			outString = outString.Replace("{APPSETTINGS}", Unreal.ApplicationSettingDirectory.FullName, StringComparison.Ordinal);
			outString = outString.Replace("{USERSETTINGS}", Unreal.UserSettingDirectory.FullName, StringComparison.Ordinal);

			DirectoryReference? userDir = Unreal.UserDirectory;
			if (userDir != null)
			{
				outString = outString.Replace("{USER}", userDir.FullName, StringComparison.Ordinal);
			}

			outString = outString.Replace("{CUSTOMCONFIG}", customConfig, StringComparison.Ordinal);

			return outString;
		}

		private static string? PerformExpansionReplacements(ConfigLayerExpansion expansion, string inString)
		{
			// if there's replacement to do, the output is just the output
			if (expansion.Before1 == null)
			{
				return inString;
			}

			// if nothing to replace, then skip it entirely
			if (!inString.Contains(expansion.Before1, StringComparison.Ordinal) && (expansion.Before2 == null || !inString.Contains(expansion.Before2, StringComparison.Ordinal)))
			{
				return null;
			}

			// replace the directory bits
			string outString = inString.Replace(expansion.Before1, expansion.After1, StringComparison.Ordinal);
			if (expansion.Before2 != null)
			{
				outString = outString.Replace(expansion.Before2, expansion.After2, StringComparison.Ordinal);
			}
			return outString;
		}

		private static string PerformFinalExpansions(string inString, string platformName, DirectoryReference? projectDir)
		{
			string platformExtensionEngineConfigDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Platforms", platformName).FullName;

			string outString = inString.Replace("{ENGINE}", Unreal.EngineDirectory.FullName, StringComparison.Ordinal);
			outString = outString.Replace("{EXTENGINE}", platformExtensionEngineConfigDir, StringComparison.Ordinal);
			outString = outString.Replace("{PLATFORM}", platformName, StringComparison.Ordinal);

			if (projectDir != null)
			{
				DirectoryReference notForLicenseesDir;
				DirectoryReference noRedistDir;
				DirectoryReference limitedAccessDir;
				string optionalSubDir = "";

				if (projectDir.IsUnderDirectory(Unreal.EngineDirectory))
				{
					optionalSubDir = projectDir.MakeRelativeTo(Unreal.EngineDirectory) + "/";
					notForLicenseesDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted/NotForLicensees");
					noRedistDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted/NoRedist");
					limitedAccessDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted/LimitedAccess");
				}
				else
				{
					notForLicenseesDir = DirectoryReference.Combine(projectDir, "Restricted/NotForLicensees");
					noRedistDir = DirectoryReference.Combine(projectDir, "Restricted/NoRedist");
					limitedAccessDir = DirectoryReference.Combine(projectDir, "Restricted/LimitedAccess");
				}

				if (projectDir.IsUnderDirectory(notForLicenseesDir))
				{
					optionalSubDir = projectDir.MakeRelativeTo(notForLicenseesDir) + "/";
				}
				else if (projectDir.IsUnderDirectory(noRedistDir))
				{
					optionalSubDir = projectDir.MakeRelativeTo(noRedistDir) + "/";
				}
				else if (projectDir.IsUnderDirectory(limitedAccessDir))
				{
					optionalSubDir = projectDir.MakeRelativeTo(limitedAccessDir) + "/";
				}

				string platformExtensionProjectConfigDir = DirectoryReference.Combine(projectDir, "Platforms", platformName).FullName;

				outString = outString.Replace("{PROJECT}", projectDir.FullName, StringComparison.Ordinal);
				outString = outString.Replace("{EXTPROJECT}", platformExtensionProjectConfigDir, StringComparison.Ordinal);
				outString = outString.Replace("{RESTRICTEDPROJECT_NFL}", notForLicenseesDir.FullName, StringComparison.Ordinal);
				outString = outString.Replace("{RESTRICTEDPROJECT_NR}", noRedistDir.FullName, StringComparison.Ordinal);
				outString = outString.Replace("{RESTRICTEDPROJECT_LA}", limitedAccessDir.FullName, StringComparison.Ordinal);
				outString = outString.Replace("{OPT_SUBDIR}", optionalSubDir, StringComparison.Ordinal);

			}

			return outString;
		}

		/// <summary>
		/// Returns a list of INI filenames for the given project
		/// </summary>
		public static IEnumerable<FileReference> EnumerateConfigFileLocations(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string customConfig, TargetType? includePluginsForTargetType, IReadOnlyList<DirectoryReference>? additionalPluginDirs = null)
		{
			string baseIniName = Enum.GetName(typeof(ConfigHierarchyType), type) ?? String.Empty;
			string platformName = GetIniPlatformName(platform);
			List<DirectoryReference> pluginDirs = [];
			List<DirectoryReference> pluginPlatformExtDirs = [];

			if (includePluginsForTargetType.HasValue)
			{
				ProjectDescriptor? project = null;
				if (projectDir != null)
				{
					project = ProjectDescriptor.FromDirectory(projectDir);
				}
				List<PluginInfo> allPLugins = Plugins.ReadAvailablePlugins(Unreal.EngineDirectory, projectDir, null);
				foreach (PluginInfo plugin in allPLugins)
				{
					if (Plugins.IsPluginEnabledForTarget(plugin, project, platform, UnrealTargetConfiguration.Development, includePluginsForTargetType.Value))
					{
						pluginDirs.Add(plugin.Directory);
						foreach (FileReference childPlugin in plugin.ChildFiles)
						{
							// only look at a child plugin for a platform we are enumerating (ie, it is in a /PlatformName/ subdir), but always look in Restricted folders
							if (childPlugin.ContainsName("Platforms", 0))
							{
								if (childPlugin.ContainsName(platformName, 0))
								{
									pluginPlatformExtDirs.Add(childPlugin.Directory);
								}
							}
							else
							{
								pluginDirs.Add(childPlugin.Directory);
							}
						}
					}
				}
			}

			if (additionalPluginDirs != null)
			{
				pluginDirs.AddRange(additionalPluginDirs.Where(x => !pluginDirs.Contains(x)));
			}

			foreach (string layer in s_configLayers)
			{
				bool hasPlatformTag = layer.Contains("{PLATFORM}", StringComparison.Ordinal);
				bool hasProjectTag = layer.Contains("{PROJECT}", StringComparison.Ordinal);
				bool hasUserTag = layer.Contains("{USER}", StringComparison.Ordinal);
				bool hasCustomConfigTag = layer.Contains("{CUSTOMCONFIG}", StringComparison.Ordinal);

				// skip certain layers if we are platform-less, project-less, or userdir-less
				if ((hasPlatformTag && platformName == "None") ||
					(hasProjectTag && projectDir == null) ||
					(hasUserTag && Unreal.UserSettingDirectory == null) ||
					(hasCustomConfigTag && String.IsNullOrEmpty(customConfig)))
				{
					continue;
				}

				string layerPath = PerformBasicReplacements(layer, baseIniName, customConfig);

				// we only expand engine/project inis
				if (layer.Contains("{ENGINE}", StringComparison.Ordinal) || layer.Contains("{PROJECT}", StringComparison.Ordinal))
				{
					foreach (ConfigLayerExpansion expansion in s_configLayerExpansions)
					{
						// expansion replacements
						string? expandedPath = PerformExpansionReplacements(expansion, layerPath);

						// if nothing was replaced, then skip it, as it won't change anything
						if (expandedPath == null)
						{
							continue;
						}

						// now go up the ini parent chain
						if (hasPlatformTag)
						{
							DataDrivenPlatformInfo.ConfigDataDrivenPlatformInfo? info = DataDrivenPlatformInfo.GetDataDrivenInfoForPlatform(platformName);
							if (info != null && info.IniParentChain != null)
							{
								// the IniParentChain
								foreach (string parentPlatform in info.IniParentChain)
								{
									// @note: We are using the ParentPlatform as both PlatformExtensionName _and_ IniPlatformName. This is because the parent
									// may not even exist as a UnrealTargetPlatform, and all we have is a string to look up, and it would just get the same
									// string back, if we did look it up. This could become an issue if Win64 becomes a PlatformExtension, and wants to have 
									// a parent Platform, of ... something. This is likely to never be an issue, but leaving this note here just in case.
									yield return new FileReference(PerformFinalExpansions(expandedPath, parentPlatform, projectDir));
								}
							}
							// always yield the active platform last 
							yield return new FileReference(PerformFinalExpansions(expandedPath, platformName, projectDir));
						}
						else
						{
							yield return new FileReference(PerformFinalExpansions(expandedPath, "", projectDir));
						}
					}
				}
				else
				{
					yield return new FileReference(layerPath);
				}
			}

			foreach (DirectoryReference pluginDir in pluginDirs)
			{
				yield return FileReference.Combine(pluginDir, "Config", $"{type}.ini");
				yield return FileReference.Combine(pluginDir, "Config", platformName, $"{platformName}{type}.ini");
			}
			foreach (DirectoryReference pluginDir in pluginPlatformExtDirs)
			{
				yield return FileReference.Combine(pluginDir, "Config", $"{platformName}{type}.ini");
			}

			// Find all the generated config files
			foreach (FileReference generatedConfigFile in EnumerateGeneratedConfigFileLocations(type, projectDir, platform))
			{
				yield return generatedConfigFile;
			}
		}

		/// <summary>
		/// Returns a list of INI filenames for the given project
		/// </summary>
		public static IEnumerable<FileReference> EnumerateGeneratedConfigFileLocations(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform)
		{
			string baseIniName = Enum.GetName(typeof(ConfigHierarchyType), type)!;
			string platformName = GetIniPlatformName(platform);

			// Get the generated config file too. EditorSettings overrides this from 
			if (type == ConfigHierarchyType.EditorSettings)
			{
				yield return FileReference.Combine(GetGameAgnosticSavedDir(), "Config", platformName + "Editor", baseIniName + ".ini");
			}
			else if (type == ConfigHierarchyType.EditorPerProjectUserSettings)
			{
				yield return FileReference.Combine(GetGeneratedConfigDir(projectDir), platformName + "Editor", baseIniName + ".ini");
			}
			else
			{
				yield return FileReference.Combine(GetGeneratedConfigDir(projectDir), platformName, baseIniName + ".ini");
			}
		}

		/// <summary>
		/// Determines the path to the generated config directory (same as FPaths::GeneratedConfigDir())
		/// </summary>
		/// <returns></returns>
		public static DirectoryReference GetGeneratedConfigDir(DirectoryReference? projectDir)
		{
			if (projectDir == null)
			{
				return DirectoryReference.Combine(Unreal.EngineDirectory, "Saved", "Config");
			}
			else
			{
				return DirectoryReference.Combine(projectDir, "Saved", "Config");
			}
		}

		/// <summary>
		/// Determes the path to the game-agnostic saved directory (same as FPaths::GameAgnosticSavedDir())
		/// </summary>
		/// <returns></returns>
		public static DirectoryReference GetGameAgnosticSavedDir()
		{
			if (Unreal.IsEngineInstalled())
			{
				DirectoryReference? userSettingDir = Unreal.UserSettingDirectory;
				if (userSettingDir != null)
				{
					return DirectoryReference.Combine(userSettingDir, "UnrealEngine", String.Format("{0}.{1}", ReadOnlyBuildVersion.Current.MajorVersion, ReadOnlyBuildVersion.Current.MinorVersion), "Saved");
				}
			}
			return DirectoryReference.Combine(Unreal.EngineDirectory, "Saved");
		}

		/// <summary>
		/// Returns the platform name to use as part of platform-specific config files
		/// </summary>
		public static string GetIniPlatformName(UnrealTargetPlatform targetPlatform)
		{
			if (targetPlatform == UnrealTargetPlatform.Win64)
			{
				return "Windows";
			}
			else
			{
				return targetPlatform.ToString();
			}
		}

		#region Unreal struct/map parsing helpers

		/// <summary>
		/// Gets an ini setting, and then pulls the value for a property out of a struct, in the format:
		///   [SomeSection]
		///   SomeStruct=(Foo=Bar,Prop="My Value")
		/// </summary>
		/// <param name="section">Ini section ('SomeSection' in this example)</param>
		/// <param name="setting">Name of the struct setting ('SomeStruct' in this example)</param>
		/// <param name="property">Name of the property inside the struct ('Prop' in this example)</param>
		/// <returns>The value retrieved from the struct ('My Value' in this example), or null if anything was not found</returns>
		public string? GetStructEntryForSetting(string section, string setting, string property)
		{
			string configEntry;
			if (GetString(section, setting, out configEntry))
			{
				return GetStructEntry(configEntry, property, false);
			}
			return null;
		}

		/// <summary>
		/// Pulls the value for a property out of a struct in the given input, in the format:
		///   (Foo=Bar,Prop="My Value")
		/// </summary>
		/// <param name="input">The entire struct as retrieved from the ini via GetString()</param>
		/// <param name="property">Name of the property inside the struct ('Prop' in this example)</param>
		/// <param name="isArrayProperty">Pass true when the value pulled is an array, like (Foo=(X=1,Y=2)), this would return X=1,Y=2</param>
		/// <returns>The value retrieved from the struct ('My Value' in this example), or null if anything was not found</returns>
		public static string? GetStructEntry(string input, string property, bool isArrayProperty)
		{
			string primaryRegex;
			string? altRegex = null;
			if (isArrayProperty)
			{
				primaryRegex = String.Format("{0}\\s*=\\s*\\((.*?)\\)", property);
			}
			else
			{
				// handle quoted strings, allowing for escaped quotation marks (basically doing " followed by whatever, until we see a quote that was not proceeded by a \, and gather the whole mess in an outer group)
				primaryRegex = String.Format("{0}\\s*=\\s*\"((.*?)[^\\\\])\"", property);
				// when no quotes, we skip over whitespace, and we end when we see whitespace, a comma or a ). This will handle (Ip = 192.168.0.1 , Name=....) , and return only '192.168.0.1'
				altRegex = String.Format("{0}\\s*=\\s*(.*?)[\\s,\\)]", property);
			}

			// attempt to match it!
			Match result = Regex.Match(input, primaryRegex);
			if (!result.Success && altRegex != null)
			{
				result = Regex.Match(input, altRegex);
			}

			// if we got a success, return the main match value
			if (result.Success)
			{
				return result.Groups[1].Value.ToString();
			}

			return null;
		}

		/// <summary>
		/// Gets an ini setting, and then pulls the value for a property out of a map, in the format:
		///   [SomeSection]
		///   SomeMap=((Foo=Bar),(SomeKey="My Value"))
		/// </summary>
		/// <param name="section">Ini section ('SomeSection' in this example)</param>
		/// <param name="setting">Name of the struct setting ('SomeMap' in this example)</param>
		/// <param name="key">Name of the key inside the struct ('SomeKey' in this example)</param>
		/// <returns>The value retrieved from the map ('My Value' in this example), or null if anything was not found</returns>
		public string? GetMapValueForSetting(string section, string setting, string key)
		{
			string configEntry;
			if (GetString(section, setting, out configEntry))
			{
				return GetMapValue(configEntry, key);
			}
			return null;
		}

		/// <summary>
		/// Pulls the value for a property out of a struct in the given input, in the format:
		///   ((Foo=Bar),(SomeKey="My Value"))
		/// </summary>
		/// <param name="input">The entire struct as retrieved from the ini via GetString()</param>
		/// <param name="key">Name of the key inside the struct ('SomeKey' in this example). Key cannot have escaped quotes or commas</param>
		/// <returns>The value retrieved from the map ('My Value' in this example), or null if anything was not found</returns>
		public static string? GetMapValue(string input, string key)
		{
			// handle quoted strings, allowing for escaped quotation marks (and possibly the key in quotes as well)
			string primaryRegex = String.Format("{0}\"?\\s*,\\s*\"((.*?)[^\\\\])\"", key);
			string altRegex = String.Format("{0}\"?\\s*,\\s*(.*?)[\\s,\\)]", key);

			// attempt to match it!
			Match result = Regex.Match(input, primaryRegex);
			if (!result.Success && altRegex != null)
			{
				result = Regex.Match(input, altRegex);
			}

			// if we got a success, return the main match value
			if (result.Success)
			{
				return result.Groups[1].Value.ToString();
			}

			return null;
		}

		/// <summary>
		/// Load a ini value for the given key, then use GetStructKeyValuePairs to return the key/value pairs of the struct
		/// </summary>
		/// <param name="section">Ini section to read from</param>
		/// <param name="setting">Name of the ini key to read from</param>
		/// <returns>Dictionary of struct vars/values</returns>
		public Dictionary<string, string>? GetStructKeyValuePairsForSetting(string section, string setting)
		{
			string configEntry;
			if (GetString(section, setting, out configEntry))
			{
				return GetStructKeyValuePairs(configEntry);
			}
			return null;
		}

		/// <summary>
		/// Given a string input (a struct loaded from a .ini file usually), like (Foo=A, Bar="Hello world"), this will return a dictionary of all values, with quotes trimmed off
		/// In this example, { { Foo, A } , { Bar, Hello world } }
		/// </summary>
		/// <param name="input">String containing a struct representation</param>
		/// <returns>Dictionary of struct vars/values</returns>
		public static Dictionary<string, string> GetStructKeyValuePairs(string input)
		{
			// we expect parens around a properly encoded struct
			if (!input.StartsWith('(') || !input.EndsWith(')'))
			{
				return [];
			}
			// strip ()
			input = input.Substring(1, input.Length - 2);

			List<string> props = [];

			int tokenStart = 0;
			int strLen = input.Length;
			while (tokenStart < strLen)
			{
				// get the next location of each special character
				int nextComma = input.IndexOf(',', tokenStart);
				int nextQuote = input.IndexOf('\"', tokenStart);
				// comma first? easy
				if (nextComma != -1 && nextComma < nextQuote)
				{
					props.Add(input.Substring(tokenStart, nextComma - tokenStart));
					tokenStart = nextComma + 1;
				}
				// comma but no quotes
				else if (nextComma != -1 && nextQuote == -1)
				{
					props.Add(input.Substring(tokenStart, nextComma - tokenStart));
					tokenStart = nextComma + 1;
				}
				// neither found, use the rest
				else if (nextComma == -1 && nextQuote == -1)
				{
					props.Add(input.Substring(tokenStart));
					break;
				}
				// quote first? look for quote after
				else
				{
					nextQuote = input.IndexOf('\"', nextQuote + 1);
					// are we at the end?
					if (nextQuote + 1 == strLen)
					{
						// use the rest of the string
						props.Add(input.Substring(tokenStart));
						break;
					}
					// it's expected that the following character is a comma, if not, give up
					if (input[nextQuote + 1] != ',')
					{
						break;
					}
					// if next is comma, we are done this token
					props.Add(input.Substring(tokenStart, (nextQuote - tokenStart) + 1));
					// skip over the quote and following commma
					tokenStart = nextQuote + 2;
				}
			}

			// now make a dictionary from the properties
			Dictionary<string, string> keyValues = [];
			foreach (string untrimmedProp in props)
			{
				string prop = untrimmedProp.Trim(" \t".ToCharArray());
				// find the first = (UE properties can't have an equal sign, so it's valid to do)
				int equals = prop.IndexOf('=', StringComparison.Ordinal);
				// we must have one
				if (equals == -1)
				{
					continue;
				}

				string key = prop.Substring(0, equals);
				string value = prop.Substring(equals + 1);
				// trim off any quotes around the entire value
				value = value.Trim(" \"".ToCharArray());
				key = key.Trim(" ".ToCharArray());
				keyValues.Add(key, value);
			}

			// convert to array type
			return keyValues;
		}

		#endregion
	}
}
