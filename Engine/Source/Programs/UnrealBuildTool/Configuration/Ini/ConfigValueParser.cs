// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections;
using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using UnrealBuildBase;
using static UnrealBuildTool.ConfigHierarchy;

namespace UnrealBuildTool
{
	/// <summary>
	/// Functionality for parsing values from a config value
	/// </summary>
	public static class ConfigValueParser
	{
		/// <summary>
		/// Attempts to parse the given line as the given type. Struct member variables are expected to match
		/// </summary>
		/// <param name="t">Type to attempt to parse</param>
		/// <param name="line">Line of text to parse</param>
		/// <param name="result">Receives parse result</param>
		/// <returns>True if the parse was successful, false otherwise</returns>
		public static bool TryParseTyped(Type t, string line, [NotNullWhen(true)] out object? result)
		{
			try
			{
				if (t == typeof(string))
				{
					result = line;
					return true;
				}
				else if (t.IsPrimitive)
				{
					if (t == typeof(bool) && TryParse(line, out bool boolValue))
					{
						result = boolValue;
						return true;
					}
					else if (t == typeof(int) && TryParse(line, out int intValue))
					{
						result = intValue;
						return true;
					}
					else if (t == typeof(float) && TryParse(line, out float floatValue))
					{
						result = floatValue;
						return true;
					}
					else if (t == typeof(double) && TryParse(line, out double doubleValue))
					{
						result = doubleValue;
						return true;
					}

					throw new Exception($"Cannot parse \"{line}\" for primitive type {t}");
				}
				else if (t.IsEnum)
				{
					if (Enum.TryParse(t, line, out result) && result != null)
					{
						return true;
					}

					throw new Exception($"Cannot parse \"{line}\" for enum {t}");
				}
				else if (t.IsArray)
				{
					if (TryParse(line, out string[]? arrayValues))
					{
						// check type & early out if we can
						Type itemType = t.GetElementType()!;
						if (itemType == typeof(string))
						{
							result = arrayValues;
							return true;
						}

						// make a generic array
						Array resultArray = Array.CreateInstance(itemType, arrayValues.Length);
						for (int i = 0; i < arrayValues.Length; i++)
						{
							if (TryParseTyped(itemType, arrayValues[i], out object? itemValue))
							{
								resultArray.SetValue(itemValue, i);
							}
							else
							{
								result = null;
								return false;
							}
						}
						result = resultArray;
						return true;
					}
				}
				else if (t == typeof(Guid))
				{
					if (TryParse(line, out Guid guidValue))
					{
						result = guidValue;
						return true;
					}

					throw new Exception($"Cannot parse Guid from {line}");
				}
				else if (t.IsGenericType)
				{
					if (t.GetGenericTypeDefinition() == typeof(Dictionary<,>) && TryParseAsMap(line, out Dictionary<string, string>? dictValues))
					{
						// check types & early out if we can
						Type keyType = t.GetGenericArguments()[0];
						Type valType = t.GetGenericArguments()[1];
						if (keyType == typeof(string) && valType == typeof(string))
						{
							result = dictValues;
							return true;
						}

						// make a generic dictionary
						IDictionary resultDict = (IDictionary)Activator.CreateInstance(t)!;
						foreach (KeyValuePair<string, string> dictValue in dictValues)
						{
							if (TryParseTyped(keyType, dictValue.Key, out object? key) && key != null &&
								TryParseTyped(valType, dictValue.Value, out object? value) && value != null)
							{
								resultDict.Add(key, value);
							}
							else
							{
								result = null;
								return false;
							}
						}

						result = resultDict;
						return true;
					}
					else if (t.GetGenericTypeDefinition() == typeof(List<>) && TryParse(line, out string[]? listValues))
					{
						// check types & early out if we can
						Type itemType = t.GetGenericArguments()[0];
						if (itemType == typeof(string))
						{
							result = listValues.ToList();
							return true;
						}

						// make a generic list
						IList resultList = (IList)Activator.CreateInstance(t)!;
						foreach (string value in listValues)
						{
							if (TryParseTyped(itemType, value, out object? itemValue))
							{
								resultList.Add(itemValue);
							}
							else
							{
								result = null;
								return false;
							}
						}
						result = resultList;
						return true;
					}

					throw new Exception($"Cannot parse \"{line}\" for generic type {t}");
				}

				// try to extract fields
				if (!TryParse(line, out Dictionary<string, string>? properties))
				{
					properties = null;
				}

				// some special cases that may or may not use Properties
				if (t == typeof(FileReference))
				{
					if (properties != null && properties.TryGetValue("FilePath", out string? filePath)) // FFilePath
					{
						result = FileReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), filePath);
						return true;
					}
					else if (properties == null)
					{
						result = new FileReference(line);
						return true;
					}
					else
					{
						throw new Exception($"Cannot parse FileReference from {line}");
					}
				}
				else if (t == typeof(DirectoryReference))
				{
					if (properties != null && properties.TryGetValue("Path", out string? path)) // FDirectoryPath
					{
						result = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), path);
						return true;
					}
					else if (properties == null)
					{
						result = new DirectoryReference(line);
						return true;
					}
					else
					{
						throw new Exception($"Cannot parse DirectoryReference from {line}");
					}
				}

				// must have Properties from this point onwards
				if (properties == null)
				{
					result = null;
					return false;
				}

				// parse out structure
				result = Activator.CreateInstance(t);
				if (result == null)
				{
					return false;
				}
				const System.Reflection.FieldAttributes IgnoreFlags = System.Reflection.FieldAttributes.Static | System.Reflection.FieldAttributes.InitOnly;
				foreach (System.Reflection.FieldInfo field in t.GetFields().Where(x => !x.Attributes.HasFlag(IgnoreFlags)))
				{
					if (properties.ContainsKey(field.Name))
					{
						if (TryParseTyped(field.FieldType, properties[field.Name], out object? fieldValue))
						{
							field.SetValue(result, fieldValue);
							continue;
						}
						else
						{
							result = null;
							return false;
						}
					}

					// NB. We allow uninitialized values in structs/classes - it may be expected & ini saving omits empty strings etc.
				}
				return true;
			}
			catch (Exception)
			{
				//Log.TraceInformation(e.Message);
				result = null;
				return false;
			}
		}

		/// <summary>
		/// Attempts to parse the given line as the given template type
		/// </summary>
		/// <param name="line">Line of text to parse</param>
		/// <param name="result">Receives parse result</param>
		/// <returns>True if the parse was successful, false otherwise</returns>
		public static bool TryParseGeneric<T>(string line, [NotNullWhen(true)] out T? result) where T : new()
		{
			if (TryParseTyped(typeof(T), line, out object? objResult) && objResult != null)
			{
				result = (T)objResult;
				return true;
			}

			result = default;
			return false;
		}

		/// <summary>
		/// Attempts to parse the given array of lines as array of the given template type
		/// </summary>
		/// <param name="lines">Line of text to parse</param>
		/// <param name="result">Receives parse result</param>
		/// <returns>True if the parse was successful, false otherwise</returns>
		public static bool TryParseArrayGeneric<T>(string[] lines, [NotNullWhen(true)] out T[]? result) where T : new()
		{
			if (lines.Length == 0)
			{
				result = [];
				return true;
			}

			result = new T[lines.Length];
			for (int i = 0; i < lines.Length; i++)
			{
				if (!TryParseGeneric(lines[i], out result[i]!))
				{
					result = null;
					return false;
				}
			}
			return true;
		}
	}
}
