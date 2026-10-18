// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool
{
	/// <summary>
	/// Maps a unique string to an integer
	/// </summary>
	public class UniqueStringRegistry
	{
		// protect the InstanceMap
		private readonly Lock _lockObject = new();

		// holds a mapping of string name to single instance
		private Dictionary<string, int> _stringToInstanceMap = new(StringComparer.OrdinalIgnoreCase);

		// holds a mapping of string aliases to original string name
		private Dictionary<string, string> _aliasToStringMap = new(StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// Default constructor
		/// </summary>
		public UniqueStringRegistry()
		{
		}

		/// <summary>
		/// See if string is in registry
		/// </summary>
		/// <returns>True if string is present in registry</returns>
		public bool HasString(string Name)
		{
			return _stringToInstanceMap.ContainsKey(Name);
		}

		/// <summary>
		/// Add string if missing and/or lookup
		/// </summary>
		/// <returns>String instance id</returns>
		public int FindOrAddByName(string Name)
		{
			// look for existing one
			if (!_stringToInstanceMap.TryGetValue(Name, out int instance))
			{
				lock (_lockObject)
				{
					if (!_stringToInstanceMap.TryGetValue(Name, out instance))
					{
						// copy over the dictionary and add, so that other threads can keep reading out of the old one until it's time
						Dictionary<string, int> newStringToInstanceMap = new(_stringToInstanceMap, StringComparer.OrdinalIgnoreCase);

						// make and add a new instance number
						instance = _stringToInstanceMap.Count;
						newStringToInstanceMap[Name] = instance;

						// replace the class's map
						_stringToInstanceMap = newStringToInstanceMap;
					}
				}
			}
			return instance;
		}

		/// <summary>
		/// Get list of strings
		/// </summary>
		/// <returns>String list</returns>
		public string[] GetStringNames()
		{
			return [.. _stringToInstanceMap.Keys];
		}

		/// <summary>
		/// Get list of string ids
		/// </summary>
		/// <returns>String id list</returns>
		public int[] GetStringIds()
		{
			return [.. _stringToInstanceMap.Values];
		}

		/// <summary>
		/// Get string given instance id
		/// </summary>
		/// <returns>String</returns>
		public string GetStringForId(int Id)
		{
			return _stringToInstanceMap.First(x => x.Value == Id).Key;
		}

		/// <summary>
		/// See if alias exists in registry
		/// </summary>
		/// <returns>True if alias exists</returns>
		public bool HasAlias(string Alias)
		{
			return _aliasToStringMap.ContainsKey(Alias);
		}

		/// <summary>
		/// Get instance id of alias
		/// </summary>
		/// <returns>Instance id of alias</returns>
		public int FindExistingAlias(string Alias)
		{
			string? name;
			if (!_aliasToStringMap.TryGetValue(Alias, out name) || name == null)
			{
				throw new BuildException($"Alias {Alias} not found");
			}

			return FindOrAddByName(name);
		}

		/// <summary>
		/// Add alias if missing and/or lookup
		/// </summary>
		/// <returns>Instance id of alias</returns>
		public int FindOrAddAlias(string Alias, string OriginalName)
		{
			string? name;
			if (!_aliasToStringMap.TryGetValue(Alias, out name))
			{
				lock (_lockObject)
				{
					// copy over the dictionary and add, so that other threads can keep reading out of the old one until it's time
					Dictionary<string, string> newAliasToStringMap = new(_aliasToStringMap, StringComparer.OrdinalIgnoreCase);

					// add a new alias
					newAliasToStringMap[Alias] = OriginalName;

					// replace the instance map
					_aliasToStringMap = newAliasToStringMap;
				}
				name = OriginalName;
			}
			else
			{
				if (name != OriginalName || name == null)
				{
					throw new BuildException($"{Alias} is already an alias for {name}. Can't associate with {OriginalName}");
				}
			}

			return FindOrAddByName(name);
		}
	}
}