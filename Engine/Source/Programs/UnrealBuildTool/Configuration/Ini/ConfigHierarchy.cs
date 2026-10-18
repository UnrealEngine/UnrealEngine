// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// <param name="FileSections">Config sections from individual files</param>
		public ConfigHierarchySection(IEnumerable<ConfigFileSection> FileSections)
		{
			foreach (ConfigFileSection fileSection in FileSections)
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
		/// <param name="KeyName">The key name to search for</param>
		/// <param name="Value">On success, receives the corresponding value</param>
		/// <returns>True if the key was found, false otherwise</returns>
		public bool TryGetValue(string KeyName, [NotNullWhen(true)] out string? Value)
		{
			List<string>? valuesList;
			if (_keyToValue.TryGetValue(KeyName, out valuesList) && valuesList.Count > 0)
			{
				Value = valuesList[0];
				return true;
			}
			else
			{
				Value = null;
				return false;
			}
		}

		/// <summary>
		/// Tries to find the values for a given key
		/// </summary>
		/// <param name="KeyName">The key name to search for</param>
		/// <param name="Values">On success, receives a list of the corresponding values</param>
		/// <returns>True if the key was found, false otherwise</returns>
		public bool TryGetValues(string KeyName, [NotNullWhen(true)] out IReadOnlyList<string>? Values)
		{
			List<string>? valuesList;
			if (_keyToValue.TryGetValue(KeyName, out valuesList))
			{
				Values = valuesList;
				return true;
			}
			else
			{
				Values = null;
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
		/// <param name="Files">Set of files to include (in order)</param>
		/// <param name="FileReferences">Set of file paths, for tracking</param>
		public ConfigHierarchy(IEnumerable<ConfigFile> Files, IEnumerable<FileReference>? FileReferences = null)
		{
			_files = [.. Files];
			this.FileReferences = FileReferences ?? [];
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
		/// <param name="SectionName">Name of the section to look for</param>
		/// <returns>The merged config section</returns>
		public ConfigHierarchySection FindSection(string SectionName)
		{
			return _nameToSection.GetOrAdd(SectionName, new Lazy<ConfigHierarchySection>(() =>
			{
				// Find all the raw sections from the file hierarchy
				List<ConfigFileSection> rawSections = [];
				foreach (ConfigFile file in _files)
				{
					ConfigFileSection? rawSection;
					if (file.TryGetSection(SectionName, out rawSection))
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
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetBool(string SectionName, string KeyName, out bool Value)
		{
			return TryGetValue(SectionName, KeyName, out Value);
		}

		/// <summary>
		/// Legacy function for ease of transition from ConfigCacheIni to ConfigHierarchy. Gets an array with the given key name, returning null on failure.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Values">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetArray(string SectionName, string KeyName, [NotNullWhen(true)] out List<string>? Values)
		{
			IReadOnlyList<string>? valuesEnumerable;
			if (TryGetValues(SectionName, KeyName, out valuesEnumerable))
			{
				Values = [.. valuesEnumerable];
				return true;
			}
			else
			{
				Values = null;
				return false;
			}
		}

		/// <summary>
		/// Legacy function for ease of transition from ConfigCacheIni to ConfigHierarchy. Gets a string with the given key name, returning an empty string on failure.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetString(string SectionName, string KeyName, out string Value)
		{
			string? retrievedValue;
			if (TryGetValue(SectionName, KeyName, out retrievedValue))
			{
				Value = retrievedValue;
				return true;
			}
			else
			{
				Value = "";
				return false;
			}
		}

		/// <summary>
		/// Legacy function for ease of transition from ConfigCacheIni to ConfigHierarchy. Gets an int with the given key name.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool GetInt32(string SectionName, string KeyName, out int Value)
		{
			return TryGetValue(SectionName, KeyName, out Value);
		}

		/// <summary>
		/// Gets a single string value associated with the specified key.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string SectionName, string KeyName, [NotNullWhen(true)] out string? Value)
		{
			return FindSection(SectionName).TryGetValue(KeyName, out Value);
		}

		/// <summary>
		/// Gets a single bool value associated with the specified key.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string SectionName, string KeyName, out bool Value)
		{
			string? text;
			if (!TryGetValue(SectionName, KeyName, out text))
			{
				Value = false;
				return false;
			}
			return TryParse(text, out Value);
		}

		/// <summary>
		/// Gets a single Int32 value associated with the specified key.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string SectionName, string KeyName, out int Value)
		{
			string? text;
			if (!TryGetValue(SectionName, KeyName, out text))
			{
				Value = 0;
				return false;
			}
			return TryParse(text, out Value);
		}

		/// <summary>
		/// Gets a single GUID value associated with the specified key.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string SectionName, string KeyName, out Guid Value)
		{
			string? text;
			if (!TryGetValue(SectionName, KeyName, out text))
			{
				Value = Guid.Empty;
				return false;
			}
			return TryParse(text, out Value);
		}

		/// <summary>
		/// Gets a single-precision floating point value associated with the specified key.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string SectionName, string KeyName, out float Value)
		{
			string? text;
			if (!TryGetValue(SectionName, KeyName, out text))
			{
				Value = 0;
				return false;
			}
			return TryParse(text, out Value);
		}

		/// <summary>
		/// Gets a double-precision floating point value associated with the specified key.
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue(string SectionName, string KeyName, out double Value)
		{
			string? text;
			if (!TryGetValue(SectionName, KeyName, out text))
			{
				Value = 0;
				return false;
			}
			return TryParse(text, out Value);
		}

		/// <summary>
		/// Gets an enumeration value associated with the specified key.
		/// </summary>
		/// <typeparam name="T"></typeparam>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value associated with the specified key. If the key has more than one value, only the first one is returned</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValue<T>(string SectionName, string KeyName, out T Value) where T : struct
		{
			string? text;
			if (!TryGetValue(SectionName, KeyName, out text))
			{
				Value = default;
				return false;
			}
			return Enum.TryParse<T>(text, out Value);
		}

		/// <summary>
		/// Gets a map (UE <c>TMap&lt;FString, FString&gt;</c>) associated with the specified key, parsed from the
		/// inline map format (eg. <c>(("Key1","Value1"),("Key2","Value2"))</c>). Simplifies reading config TMap
		/// properties
		/// </summary>
		/// <param name="SectionName">Section name</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">On success, receives the parsed key/value pairs (with quotes trimmed)</param>
		/// <returns>True if the key exists and every value line could be parsed as a map</returns>
		public bool TryGetValue(string SectionName, string KeyName, [NotNullWhen(true)] out Dictionary<string, string>? Value)
		{
			IReadOnlyList<string>? lines;
			if (!TryGetValues(SectionName, KeyName, out lines) || lines.Count == 0)
			{
				Value = null;
				return false;
			}

			Dictionary<string, string> map = new(StringComparer.OrdinalIgnoreCase);
			foreach (string line in lines)
			{
				if (!TryParseAsMap(line, out Dictionary<string, string>? lineMap))
				{
					Value = null;
					return false;
				}
				foreach (KeyValuePair<string, string> pair in lineMap)
				{
					map[pair.Key] = pair.Value;
				}
			}

			Value = map;
			return true;
		}

		/// <summary>
		/// Gets all values associated with the specified key
		/// </summary>
		/// <param name="SectionName">Section where the key is located</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Values">Copy of the list containing all values associated with the specified key</param>
		/// <returns>True if the key exists</returns>
		public bool TryGetValues(string SectionName, string KeyName, [NotNullWhen(true)] out IReadOnlyList<string>? Values)
		{
			return FindSection(SectionName).TryGetValues(KeyName, out Values);
		}

		/// <summary>
		/// Gets the value for the given type. Can return a full struct hierarchy.
		/// </summary>
		/// <param name="SectionName">Section where the key is located</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Value">Value hierarchy associated with the specified key. All field names must exist</param>
		/// <returns>True if the key exists and could be parsed</returns>
		public bool TryGetValueGeneric<T>(string SectionName, string KeyName, [NotNullWhen(true)] out T? Value) where T : new()
		{
			if (TryGetValue(SectionName, KeyName, out string? line))
			{
				return ConfigValueParser.TryParseGeneric(line, out Value);
			}

			Value = default;
			return false;
		}

		/// <summary>
		/// Gets the array of values for the given type. Can return a full struct hierarchy.
		/// </summary>
		/// <param name="SectionName">Section where the key is located</param>
		/// <param name="KeyName">Key name</param>
		/// <param name="Values">Array of values associated with the specified key. All field names must exist</param>
		/// <returns>True if the key exists and could be parsed</returns>
		public bool TryGetValuesGeneric<T>(string SectionName, string KeyName, [NotNullWhen(true)] out T[]? Values) where T : new()
		{
			if (TryGetValues(SectionName, KeyName, out IReadOnlyList<string>? lines))
			{
				return ConfigValueParser.TryParseArrayGeneric([.. lines], out Values);
			}

			Values = null;
			return false;
		}

		/// <summary>
		/// Parse a string as a boolean value
		/// </summary>
		/// <param name="Text">The text to parse</param>
		/// <param name="Value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string Text, out bool Value)
		{
			// C# Boolean type expects "False" or "True" but since we're not case sensitive, we need to suppor that manually
			if (Text == "1" || Text.Equals("true", StringComparison.OrdinalIgnoreCase))
			{
				Value = true;
				return true;
			}
			else if (Text == "0" || Text.Equals("false", StringComparison.OrdinalIgnoreCase))
			{
				Value = false;
				return true;
			}
			else
			{
				Value = false;
				return false;
			}
		}

		/// <summary>
		/// Parse a string as an integer value
		/// </summary>
		/// <param name="Text">The text to parse</param>
		/// <param name="Value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string Text, out int Value)
		{
			return Int32.TryParse(Text, out Value);
		}

		/// <summary>
		/// Parse a string as a GUID value
		/// </summary>
		/// <param name="Text">The text to parse</param>
		/// <param name="Value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string Text, out Guid Value)
		{
			bool textContainsAbcd =
				Text.Contains("A=", StringComparison.Ordinal) &&
				Text.Contains("B=", StringComparison.Ordinal) &&
				Text.Contains("C=", StringComparison.Ordinal) &&
				Text.Contains("D=", StringComparison.Ordinal);
			if (textContainsAbcd)
			{
				char[] separators = ['(', ')', '=', ',', ' ', 'A', 'B', 'C', 'D'];
				string[] componentValues = Text.Split(separators, StringSplitOptions.RemoveEmptyEntries);
				if (componentValues.Length == 4)
				{
					StringBuilder hexString = new();
					for (int componentIndex = 0; componentIndex < 4; componentIndex++)
					{
						int integerValue;
						if (!Int32.TryParse(componentValues[componentIndex], out integerValue))
						{
							Value = Guid.Empty;
							return false;
						}
						hexString.Append(integerValue.ToString("X8"));
					}
					Text = hexString.ToString();
				}
			}
			return Guid.TryParseExact(Text, "N", out Value);
		}

		/// <summary>
		/// Parse a string as a single-precision floating point value
		/// </summary>
		/// <param name="Text">The text to parse</param>
		/// <param name="Value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string Text, out float Value)
		{
			if (Text.EndsWith("f", StringComparison.Ordinal))
			{
				return Single.TryParse(Text.Substring(0, Text.Length - 1), out Value);
			}
			else
			{
				return Single.TryParse(Text, out Value);
			}
		}

		/// <summary>
		/// Parse a string as a double-precision floating point value
		/// </summary>
		/// <param name="Text">The text to parse</param>
		/// <param name="Value">The parsed value, if successful</param>
		/// <returns>True if the text was parsed, false otherwise</returns>
		public static bool TryParse(string Text, out double Value)
		{
			if (Text.EndsWith("f", StringComparison.Ordinal))
			{
				return Double.TryParse(Text.Substring(0, Text.Length - 1), out Value);
			}
			else
			{
				return Double.TryParse(Text, out Value);
			}
		}

		/// <summary>
		/// Attempts to parse the given line as a UE config object (eg. (Name="Foo",Number=1234)).
		/// </summary>
		/// <param name="Line">Line of text to parse</param>
		/// <param name="Properties">Receives key/value pairs for the config object</param>
		/// <returns>True if an object was parsed, false otherwise</returns>
		public static bool TryParse(string Line, [NotNullWhen(true)] out Dictionary<string, string>? Properties)
		{
			// Convert the string to a zero-terminated array, to make parsing easier.
			char[] chars = new char[Line.Length + 1];
			Line.CopyTo(0, chars, 0, Line.Length);

			// Get the opening paren
			int idx = 0;
			while (Char.IsWhiteSpace(chars[idx]))
			{
				idx++;
			}
			if (chars[idx] != '(')
			{
				Properties = null;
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
						Properties = null;
						return false;
					}

					// Extract the key string, and make sure it hasn't already been added
					string key = new(chars, nameIdx, idx - nameIdx);
					if (newProperties.ContainsKey(key))
					{
						Properties = null;
						return false;
					}

					// Consume the equals character
					while (Char.IsWhiteSpace(chars[idx]))
					{
						idx++;
					}
					if (chars[idx] != '=')
					{
						Properties = null;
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
								Properties = null;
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

						bool bInQuotes = false;
						for (int nesting = 1; nesting > 0; idx++)
						{
							if (chars[idx] == '\0')
							{
								Properties = null;
								return false;
							}
							else if (chars[idx] == '(' && !bInQuotes)
							{
								nesting++;
							}
							else if (chars[idx] == ')' && !bInQuotes)
							{
								nesting--;
							}
							else if (chars[idx] == '\"' || chars[idx] == '\'')
							{
								bInQuotes ^= true;
							}
							value.Append(chars[idx]);
						}
					}
					else if (chars[idx] != ')' && chars[idx] != ',')
					{
						Properties = null;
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
						Properties = null;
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
				Properties = null;
				return false;
			}

			Properties = newProperties;
			return true;
		}

		/// <summary>
		/// Attempts to parse the given line as a UE config array (eg. ("one", "two", "three") ).
		/// </summary>
		/// <param name="Line">Line of text to parse</param>
		/// <param name="Array">Receives array for the config array</param>
		/// <returns>True if an array was parsed, false otherwise</returns>
		public static bool TryParse(string Line, [NotNullWhen(true)] out string[]? Array)
		{
			// Convert the string to a zero-terminated array, to make parsing easier.
			char[] chars = new char[Line.Length + 1];
			Line.CopyTo(0, chars, 0, Line.Length);

			// Get the opening paren
			int idx = 0;
			while (Char.IsWhiteSpace(chars[idx]))
			{
				idx++;
			}
			if (chars[idx] != '(')
			{
				Array = null;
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
								Array = null;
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

						bool bInQuotes = false;
						for (int nesting = 1; nesting > 0; idx++)
						{
							if (chars[idx] == '\0')
							{
								Array = null;
								return false;
							}
							else if (chars[idx] == '(' && !bInQuotes)
							{
								nesting++;
							}
							else if (chars[idx] == ')' && !bInQuotes)
							{
								nesting--;
							}
							else if (chars[idx] == '\"' || chars[idx] == '\'')
							{
								bInQuotes ^= true;
							}
							value.Append(chars[idx]);
						}
					}
					else
					{
						Array = null;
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
						Array = null;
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
				Array = null;
				return false;
			}

			Array = [.. newArray];
			return true;
		}

		/// <summary>
		/// Attempts to parse the given line as a UE map (eg. (("key1","value1"), ("key2","value2")).
		/// </summary>
		/// <param name="Line">Line of text to parse</param>
		/// <param name="Map">Receives dictionary for the config map</param>
		/// <returns>True if a map was parsed, false otherwise</returns>
		public static bool TryParseAsMap(string Line, [NotNullWhen(true)] out Dictionary<string, string>? Map)
		{
			// read outer array
			if (!TryParse(Line, out string[]? array))
			{
				Map = null;
				return false;
			}

			// read each pair - they're stored in the same way as an array of 2
			Dictionary<string, string> newMap = [];
			foreach (string arrayItem in array)
			{
				if (!TryParse(arrayItem, out string[]? pairs) || pairs.Length != 2)
				{
					Map = null;
					return false;
				}

				newMap[pairs[0]] = pairs[1];
			}

			Map = newMap;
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
				DirectoryReference nflDir;
				DirectoryReference nrDir;
				DirectoryReference laDir;
				string optionalSubDir = "";

				if (projectDir.IsUnderDirectory(Unreal.EngineDirectory))
				{
					optionalSubDir = projectDir.MakeRelativeTo(Unreal.EngineDirectory) + "/";
					nflDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted/NotForLicensees");
					nrDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted/NoRedist");
					laDir = DirectoryReference.Combine(Unreal.EngineDirectory, "Restricted/LimitedAccess");
				}
				else
				{
					nflDir = DirectoryReference.Combine(projectDir, "Restricted/NotForLicensees");
					nrDir = DirectoryReference.Combine(projectDir, "Restricted/NoRedist");
					laDir = DirectoryReference.Combine(projectDir, "Restricted/LimitedAccess");
				}

				if (projectDir.IsUnderDirectory(nflDir))
				{
					optionalSubDir = projectDir.MakeRelativeTo(nflDir) + "/";
				}
				else if (projectDir.IsUnderDirectory(nrDir))
				{
					optionalSubDir = projectDir.MakeRelativeTo(nrDir) + "/";
				}
				else if (projectDir.IsUnderDirectory(laDir))
				{
					optionalSubDir = projectDir.MakeRelativeTo(laDir) + "/";
				}

				string platformExtensionProjectConfigDir = DirectoryReference.Combine(projectDir, "Platforms", platformName).FullName;

				outString = outString.Replace("{PROJECT}", projectDir.FullName, StringComparison.Ordinal);
				outString = outString.Replace("{EXTPROJECT}", platformExtensionProjectConfigDir, StringComparison.Ordinal);
				outString = outString.Replace("{RESTRICTEDPROJECT_NFL}", nflDir.FullName, StringComparison.Ordinal);
				outString = outString.Replace("{RESTRICTEDPROJECT_NR}", nrDir.FullName, StringComparison.Ordinal);
				outString = outString.Replace("{RESTRICTEDPROJECT_LA}", laDir.FullName, StringComparison.Ordinal);
				outString = outString.Replace("{OPT_SUBDIR}", optionalSubDir, StringComparison.Ordinal);

			}

			return outString;
		}

		/// <summary>
		/// Returns a list of INI filenames for the given project
		/// </summary>
		public static IEnumerable<FileReference> EnumerateConfigFileLocations(ConfigHierarchyType Type, DirectoryReference? ProjectDir, UnrealTargetPlatform Platform, string CustomConfig, TargetType? IncludePluginsForTargetType)
		{
			string baseIniName = Enum.GetName(typeof(ConfigHierarchyType), Type) ?? String.Empty;
			string platformName = GetIniPlatformName(Platform);
			List<DirectoryReference> pluginDirs = [];
			List<DirectoryReference> pluginPlatformExtDirs = [];

			if (IncludePluginsForTargetType.HasValue)
			{
				ProjectDescriptor? project = null;
				if (ProjectDir != null)
				{
					project = ProjectDescriptor.FromDirectory(ProjectDir);
				}
				List<PluginInfo> allPLugins = Plugins.ReadAvailablePlugins(Unreal.EngineDirectory, ProjectDir, null);
				foreach (PluginInfo plugin in allPLugins)
				{
					if (Plugins.IsPluginEnabledForTarget(plugin, project, Platform, UnrealTargetConfiguration.Development, IncludePluginsForTargetType.Value))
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

			foreach (string layer in s_configLayers)
			{
				bool bHasPlatformTag = layer.Contains("{PLATFORM}", StringComparison.Ordinal);
				bool bHasProjectTag = layer.Contains("{PROJECT}", StringComparison.Ordinal);
				bool bHasUserTag = layer.Contains("{USER}", StringComparison.Ordinal);
				bool bHasCustomConfigTag = layer.Contains("{CUSTOMCONFIG}", StringComparison.Ordinal);

				// skip certain layers if we are platform-less, project-less, or userdir-less
				if ((bHasPlatformTag && platformName == "None") ||
					(bHasProjectTag && ProjectDir == null) ||
					(bHasUserTag && Unreal.UserSettingDirectory == null) ||
					(bHasCustomConfigTag && String.IsNullOrEmpty(CustomConfig)))
				{
					continue;
				}

				string layerPath = PerformBasicReplacements(layer, baseIniName, CustomConfig);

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
						if (bHasPlatformTag)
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
									yield return new FileReference(PerformFinalExpansions(expandedPath, parentPlatform, ProjectDir));
								}
							}
							// always yield the active platform last 
							yield return new FileReference(PerformFinalExpansions(expandedPath, platformName, ProjectDir));
						}
						else
						{
							yield return new FileReference(PerformFinalExpansions(expandedPath, "", ProjectDir));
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
				yield return FileReference.Combine(pluginDir, "Config", $"{Type}.ini");
				yield return FileReference.Combine(pluginDir, "Config", platformName, $"{platformName}{Type}.ini");
			}
			foreach (DirectoryReference pluginDir in pluginPlatformExtDirs)
			{
				yield return FileReference.Combine(pluginDir, "Config", $"{platformName}{Type}.ini");
			}

			// Find all the generated config files
			foreach (FileReference generatedConfigFile in EnumerateGeneratedConfigFileLocations(Type, ProjectDir, Platform))
			{
				yield return generatedConfigFile;
			}
		}

		/// <summary>
		/// Returns a list of INI filenames for the given project
		/// </summary>
		public static IEnumerable<FileReference> EnumerateGeneratedConfigFileLocations(ConfigHierarchyType Type, DirectoryReference? ProjectDir, UnrealTargetPlatform Platform)
		{
			string baseIniName = Enum.GetName(typeof(ConfigHierarchyType), Type)!;
			string platformName = GetIniPlatformName(Platform);

			// Get the generated config file too. EditorSettings overrides this from 
			if (Type == ConfigHierarchyType.EditorSettings)
			{
				yield return FileReference.Combine(GetGameAgnosticSavedDir(), "Config", platformName + "Editor", baseIniName + ".ini");
			}
			else if (Type == ConfigHierarchyType.EditorPerProjectUserSettings)
			{
				yield return FileReference.Combine(GetGeneratedConfigDir(ProjectDir), platformName + "Editor", baseIniName + ".ini");
			}
			else
			{
				yield return FileReference.Combine(GetGeneratedConfigDir(ProjectDir), platformName, baseIniName + ".ini");
			}
		}

		/// <summary>
		/// Determines the path to the generated config directory (same as FPaths::GeneratedConfigDir())
		/// </summary>
		/// <returns></returns>
		public static DirectoryReference GetGeneratedConfigDir(DirectoryReference? ProjectDir)
		{
			if (ProjectDir == null)
			{
				return DirectoryReference.Combine(Unreal.EngineDirectory, "Saved", "Config");
			}
			else
			{
				return DirectoryReference.Combine(ProjectDir, "Saved", "Config");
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
		public static string GetIniPlatformName(UnrealTargetPlatform TargetPlatform)
		{
			if (TargetPlatform == UnrealTargetPlatform.Win64)
			{
				return "Windows";
			}
			else
			{
				return TargetPlatform.ToString();
			}
		}

		#region Unreal struct/map parsing helpers

		/// <summary>
		/// Gets an ini setting, and then pulls the value for a property out of a struct, in the format:
		///   [SomeSection]
		///   SomeStruct=(Foo=Bar,Prop="My Value")
		/// </summary>
		/// <param name="Section">Ini section ('SomeSection' in this example)</param>
		/// <param name="Setting">Name of the struct setting ('SomeStruct' in this example)</param>
		/// <param name="Property">Name of the property inside the struct ('Prop' in this example)</param>
		/// <returns>The value retrieved from the struct ('My Value' in this example), or null if anything was not found</returns>
		public string? GetStructEntryForSetting(string Section, string Setting, string Property)
		{
			string configEntry;
			if (GetString(Section, Setting, out configEntry))
			{
				return GetStructEntry(configEntry, Property, false);
			}
			return null;
		}

		/// <summary>
		/// Pulls the value for a property out of a struct in the given input, in the format:
		///   (Foo=Bar,Prop="My Value")
		/// </summary>
		/// <param name="Input">The entire struct as retrieved from the ini via GetString()</param>
		/// <param name="Property">Name of the property inside the struct ('Prop' in this example)</param>
		/// <param name="bIsArrayProperty">Pass true when the value pulled is an array, like (Foo=(X=1,Y=2)), this would return X=1,Y=2</param>
		/// <returns>The value retrieved from the struct ('My Value' in this example), or null if anything was not found</returns>
		public static string? GetStructEntry(string Input, string Property, bool bIsArrayProperty)
		{
			string primaryRegex;
			string? altRegex = null;
			if (bIsArrayProperty)
			{
				primaryRegex = String.Format("{0}\\s*=\\s*\\((.*?)\\)", Property);
			}
			else
			{
				// handle quoted strings, allowing for escaped quotation marks (basically doing " followed by whatever, until we see a quote that was not proceeded by a \, and gather the whole mess in an outer group)
				primaryRegex = String.Format("{0}\\s*=\\s*\"((.*?)[^\\\\])\"", Property);
				// when no quotes, we skip over whitespace, and we end when we see whitespace, a comma or a ). This will handle (Ip = 192.168.0.1 , Name=....) , and return only '192.168.0.1'
				altRegex = String.Format("{0}\\s*=\\s*(.*?)[\\s,\\)]", Property);
			}

			// attempt to match it!
			Match result = Regex.Match(Input, primaryRegex);
			if (!result.Success && altRegex != null)
			{
				result = Regex.Match(Input, altRegex);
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
		/// <param name="Section">Ini section ('SomeSection' in this example)</param>
		/// <param name="Setting">Name of the struct setting ('SomeMap' in this example)</param>
		/// <param name="Key">Name of the key inside the struct ('SomeKey' in this example)</param>
		/// <returns>The value retrieved from the map ('My Value' in this example), or null if anything was not found</returns>
		public string? GetMapValueForSetting(string Section, string Setting, string Key)
		{
			string configEntry;
			if (GetString(Section, Setting, out configEntry))
			{
				return GetMapValue(configEntry, Key);
			}
			return null;
		}

		/// <summary>
		/// Pulls the value for a property out of a struct in the given input, in the format:
		///   ((Foo=Bar),(SomeKey="My Value"))
		/// </summary>
		/// <param name="Input">The entire struct as retrieved from the ini via GetString()</param>
		/// <param name="Key">Name of the key inside the struct ('SomeKey' in this example). Key cannot have escaped quotes or commas</param>
		/// <returns>The value retrieved from the map ('My Value' in this example), or null if anything was not found</returns>
		public static string? GetMapValue(string Input, string Key)
		{
			// handle quoted strings, allowing for escaped quotation marks (and possibly the key in quotes as well)
			string primaryRegex = String.Format("{0}\"?\\s*,\\s*\"((.*?)[^\\\\])\"", Key);
			string altRegex = String.Format("{0}\"?\\s*,\\s*(.*?)[\\s,\\)]", Key);

			// attempt to match it!
			Match result = Regex.Match(Input, primaryRegex);
			if (!result.Success && altRegex != null)
			{
				result = Regex.Match(Input, altRegex);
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
		/// <param name="Section">Ini section to read from</param>
		/// <param name="Setting">Name of the ini key to read from</param>
		/// <returns>Dictionary of struct vars/values</returns>
		public Dictionary<string, string>? GetStructKeyValuePairsForSetting(string Section, string Setting)
		{
			string configEntry;
			if (GetString(Section, Setting, out configEntry))
			{
				return GetStructKeyValuePairs(configEntry);
			}
			return null;
		}

		/// <summary>
		/// Given a string input (a struct loaded from a .ini file usually), like (Foo=A, Bar="Hello world"), this will return a dictionary of all values, with quotes trimmed off
		/// In this example, { { Foo, A } , { Bar, Hello world } }
		/// </summary>
		/// <param name="Input">String containing a struct representation</param>
		/// <returns>Dictionary of struct vars/values</returns>
		public static Dictionary<string, string> GetStructKeyValuePairs(string Input)
		{
			// we expect parens around a properly encoded struct
			if (!Input.StartsWith("(", StringComparison.Ordinal) || !Input.EndsWith(")", StringComparison.Ordinal))
			{
				return [];
			}
			// strip ()
			Input = Input.Substring(1, Input.Length - 2);

			List<string> props = [];

			int tokenStart = 0;
			int strLen = Input.Length;
			while (tokenStart < strLen)
			{
				// get the next location of each special character
				int nextComma = Input.IndexOf(',', tokenStart);
				int nextQuote = Input.IndexOf('\"', tokenStart);
				// comma first? easy
				if (nextComma != -1 && nextComma < nextQuote)
				{
					props.Add(Input.Substring(tokenStart, nextComma - tokenStart));
					tokenStart = nextComma + 1;
				}
				// comma but no quotes
				else if (nextComma != -1 && nextQuote == -1)
				{
					props.Add(Input.Substring(tokenStart, nextComma - tokenStart));
					tokenStart = nextComma + 1;
				}
				// neither found, use the rest
				else if (nextComma == -1 && nextQuote == -1)
				{
					props.Add(Input.Substring(tokenStart));
					break;
				}
				// quote first? look for quote after
				else
				{
					nextQuote = Input.IndexOf('\"', nextQuote + 1);
					// are we at the end?
					if (nextQuote + 1 == strLen)
					{
						// use the rest of the string
						props.Add(Input.Substring(tokenStart));
						break;
					}
					// it's expected that the following character is a comma, if not, give up
					if (Input[nextQuote + 1] != ',')
					{
						break;
					}
					// if next is comma, we are done this token
					props.Add(Input.Substring(tokenStart, (nextQuote - tokenStart) + 1));
					// skip over the quote and following commma
					tokenStart = nextQuote + 2;
				}
			}

			// now make a dictionary from the properties
			Dictionary<string, string> keyValues = [];
			foreach (string aProp in props)
			{
				string prop = aProp.Trim(" \t".ToCharArray());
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
