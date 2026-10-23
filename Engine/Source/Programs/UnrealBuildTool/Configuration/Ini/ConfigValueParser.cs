// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// <param name="T">Type to attempt to parse</param>
		/// <param name="Line">Line of text to parse</param>
		/// <param name="Result">Receives parse result</param>
		/// <returns>True if the parse was successful, false otherwise</returns>
		public static bool TryParseTyped(Type T, string Line, [NotNullWhen(true)] out object? Result)
		{
			try
			{
				if (T == typeof(string))
				{
					Result = Line;
					return true;
				}
				else if (T.IsPrimitive)
				{
					if (T == typeof(bool) && TryParse(Line, out bool boolValue))
					{
						Result = boolValue;
						return true;
					}
					else if (T == typeof(int) && TryParse(Line, out int intValue))
					{
						Result = intValue;
						return true;
					}
					else if (T == typeof(float) && TryParse(Line, out float floatValue))
					{
						Result = floatValue;
						return true;
					}
					else if (T == typeof(double) && TryParse(Line, out double doubleValue))
					{
						Result = doubleValue;
						return true;
					}

					throw new Exception($"Cannot parse \"{Line}\" for primitive type {T}");
				}
				else if (T.IsEnum)
				{
					if (Enum.TryParse(T, Line, out Result) && Result != null)
					{
						return true;
					}

					throw new Exception($"Cannot parse \"{Line}\" for enum {T}");
				}
				else if (T.IsArray)
				{
					if (TryParse(Line, out string[]? arrayValues))
					{
						// check type & early out if we can
						Type itemType = T.GetElementType()!;
						if (itemType == typeof(string))
						{
							Result = arrayValues;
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
								Result = null;
								return false;
							}
						}
						Result = resultArray;
						return true;
					}
				}
				else if (T == typeof(Guid))
				{
					if (TryParse(Line, out Guid guidValue))
					{
						Result = guidValue;
						return true;
					}

					throw new Exception($"Cannot parse Guid from {Line}");
				}
				else if (T.IsGenericType)
				{
					if (T.GetGenericTypeDefinition() == typeof(Dictionary<,>) && TryParseAsMap(Line, out Dictionary<string, string>? dictValues))
					{
						// check types & early out if we can
						Type keyType = T.GetGenericArguments()[0];
						Type valType = T.GetGenericArguments()[1];
						if (keyType == typeof(string) && valType == typeof(string))
						{
							Result = dictValues;
							return true;
						}

						// make a generic dictionary
						IDictionary resultDict = (IDictionary)Activator.CreateInstance(T)!;
						foreach (KeyValuePair<string, string> dictValue in dictValues)
						{
							if (TryParseTyped(keyType, dictValue.Key, out object? key) && key != null &&
								TryParseTyped(valType, dictValue.Value, out object? value) && value != null)
							{
								resultDict.Add(key, value);
							}
							else
							{
								Result = null;
								return false;
							}
						}

						Result = resultDict;
						return true;
					}
					else if (T.GetGenericTypeDefinition() == typeof(List<>) && TryParse(Line, out string[]? listValues))
					{
						// check types & early out if we can
						Type itemType = T.GetGenericArguments()[0];
						if (itemType == typeof(string))
						{
							Result = listValues.ToList();
							return true;
						}

						// make a generic list
						IList resultList = (IList)Activator.CreateInstance(T)!;
						foreach (string value in listValues)
						{
							if (TryParseTyped(itemType, value, out object? itemValue))
							{
								resultList.Add(itemValue);
							}
							else
							{
								Result = null;
								return false;
							}
						}
						Result = resultList;
						return true;
					}

					throw new Exception($"Cannot parse \"{Line}\" for generic type {T}");
				}

				// try to extract fields
				if (!TryParse(Line, out Dictionary<string, string>? properties))
				{
					properties = null;
				}

				// some special cases that may or may not use Properties
				if (T == typeof(FileReference))
				{
					if (properties != null && properties.TryGetValue("FilePath", out string? filePath)) // FFilePath
					{
						Result = FileReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), filePath);
						return true;
					}
					else if (properties == null)
					{
						Result = new FileReference(Line);
						return true;
					}
					else
					{
						throw new Exception($"Cannot parse FileReference from {Line}");
					}
				}
				else if (T == typeof(DirectoryReference))
				{
					if (properties != null && properties.TryGetValue("Path", out string? path)) // FDirectoryPath
					{
						Result = DirectoryReference.Combine(Unreal.EngineDirectory, "Binaries", BuildHostPlatform.Current.Platform.ToString(), path);
						return true;
					}
					else if (properties == null)
					{
						Result = new DirectoryReference(Line);
						return true;
					}
					else
					{
						throw new Exception($"Cannot parse DirectoryReference from {Line}");
					}
				}

				// must have Properties from this point onwards
				if (properties == null)
				{
					Result = null;
					return false;
				}

				// parse out structure
				Result = Activator.CreateInstance(T);
				if (Result == null)
				{
					return false;
				}
				const System.Reflection.FieldAttributes IgnoreFlags = System.Reflection.FieldAttributes.Static | System.Reflection.FieldAttributes.InitOnly;
				foreach (System.Reflection.FieldInfo field in T.GetFields().Where(x => !x.Attributes.HasFlag(IgnoreFlags)))
				{
					if (properties.ContainsKey(field.Name))
					{
						if (TryParseTyped(field.FieldType, properties[field.Name], out object? fieldValue))
						{
							field.SetValue(Result, fieldValue);
							continue;
						}
						else
						{
							Result = null;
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
				Result = null;
				return false;
			}
		}

		/// <summary>
		/// Attempts to parse the given line as the given template type
		/// </summary>
		/// <param name="Line">Line of text to parse</param>
		/// <param name="Result">Receives parse result</param>
		/// <returns>True if the parse was successful, false otherwise</returns>
		public static bool TryParseGeneric<T>(string Line, [NotNullWhen(true)] out T? Result) where T : new()
		{
			if (TryParseTyped(typeof(T), Line, out object? objResult) && objResult != null)
			{
				Result = (T)objResult;
				return true;
			}

			Result = default;
			return false;
		}

		/// <summary>
		/// Attempts to parse the given array of lines as array of the given template type
		/// </summary>
		/// <param name="Lines">Line of text to parse</param>
		/// <param name="Result">Receives parse result</param>
		/// <returns>True if the parse was successful, false otherwise</returns>
		public static bool TryParseArrayGeneric<T>(string[] Lines, [NotNullWhen(true)] out T[]? Result) where T : new()
		{
			if (Lines.Length == 0)
			{
				Result = [];
				return true;
			}

			Result = new T[Lines.Length];
			for (int i = 0; i < Lines.Length; i++)
			{
				if (!TryParseGeneric(Lines[i], out Result[i]!))
				{
					Result = null;
					return false;
				}
			}
			return true;
		}
	}
}
