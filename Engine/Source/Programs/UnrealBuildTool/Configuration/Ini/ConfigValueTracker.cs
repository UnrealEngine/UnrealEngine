// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Identifier for a config file key, including information about the hierarchy used to read it
	/// </summary>
	[DebuggerDisplay("{Name}")]
	class ConfigDependencyKey : IEquatable<ConfigDependencyKey>
	{
		/// <summary>
		/// The config hierarchy type
		/// </summary>
		public ConfigHierarchyType Type;

		/// <summary>
		/// Project directory to read config files from
		/// </summary>
		public DirectoryReference? ProjectDir;

		/// <summary>
		/// The platform being built
		/// </summary>
		public UnrealTargetPlatform Platform;

		/// <summary>
		/// The section name
		/// </summary>
		public string SectionName;

		/// <summary>
		/// The key name
		/// </summary>
		public string KeyName;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="type">The config hierarchy type</param>
		/// <param name="projectDir">Project directory to read config files from</param>
		/// <param name="platform">The platform being built</param>
		/// <param name="sectionName">The section name</param>
		/// <param name="keyName">The key name</param>
		public ConfigDependencyKey(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string sectionName, string keyName)
		{
			Type = type;
			ProjectDir = projectDir;
			Platform = platform;
			SectionName = sectionName;
			KeyName = keyName;
		}

		/// <summary>
		/// Construct a key from an archive
		/// </summary>
		/// <param name="reader">Archive to read from</param>
		public ConfigDependencyKey(BinaryArchiveReader reader)
		{
			Type = (ConfigHierarchyType)reader.ReadInt();
			ProjectDir = reader.ReadDirectoryReference();
			Platform = reader.ReadUnrealTargetPlatform();
			SectionName = reader.ReadString()!;
			KeyName = reader.ReadString()!;
		}

		/// <summary>
		/// Writes this key to an archive
		/// </summary>
		/// <param name="writer">Archive to write to</param>
		public void Write(BinaryArchiveWriter writer)
		{
			writer.WriteInt((int)Type);
			writer.WriteDirectoryReference(ProjectDir);
			writer.WriteUnrealTargetPlatform(Platform);
			writer.WriteString(SectionName);
			writer.WriteString(KeyName);
		}

		/// <summary>
		/// Tests whether this key is equal to another object
		/// </summary>
		/// <param name="obj">The object to compare to</param>
		/// <returns>True if the keys are equal, false otherwise</returns>
		public override bool Equals(object? obj)
		{
			return (obj is ConfigDependencyKey key) && Equals(key);
		}

		/// <summary>
		/// Tests whether this key is equal to another key
		/// </summary>
		/// <param name="other">The key to compare to</param>
		/// <returns>True if the keys are equal, false otherwise</returns>
		public bool Equals(ConfigDependencyKey? other)
		{
			return other is not null && Type == other.Type && ProjectDir == other.ProjectDir && Platform == other.Platform && SectionName == other.SectionName && KeyName == other.KeyName;
		}

		/// <summary>
		/// Gets a hash code for this object
		/// </summary>
		/// <returns>Hash code for the object</returns>
		public override int GetHashCode()
		{
			int hash = 17;
			hash = (hash * 31) + Type.GetHashCode();
			hash = (hash * 31) + ((ProjectDir == null) ? 0 : ProjectDir.GetHashCode());
			hash = (hash * 31) + Platform.GetHashCode();
			hash = (hash * 31) + SectionName.GetHashCode(StringComparison.Ordinal);
			hash = (hash * 31) + KeyName.GetHashCode(StringComparison.Ordinal);
			return hash;
		}
	}

	/// <summary>
	/// Stores a list of config key/value pairs that have been read
	/// </summary>
	class ConfigValueTracker
	{
		/// <summary>
		/// The dependencies list
		/// </summary>
		readonly IReadOnlyDictionary<ConfigDependencyKey, IReadOnlyList<string>?> _dependencies;

		/// <summary>
		/// Constructor
		/// </summary>
		public ConfigValueTracker(IReadOnlyDictionary<ConfigDependencyKey, IReadOnlyList<string>?> configValues)
		{
			_dependencies = new Dictionary<ConfigDependencyKey, IReadOnlyList<string>?>(configValues);
		}

		/// <summary>
		/// Construct an object from an archive on disk
		/// </summary>
		/// <param name="reader">Archive to read from</param>
		public ConfigValueTracker(BinaryArchiveReader reader)
		{
			_dependencies = reader.ReadDictionary(() => new ConfigDependencyKey(reader), () => (IReadOnlyList<string>?)reader.ReadList(() => reader.ReadString()))!;
		}

		/// <summary>
		/// Write the dependencies object to disk
		/// </summary>
		/// <param name="writer">Archive to write to</param>
		public void Write(BinaryArchiveWriter writer)
		{
			writer.WriteDictionary(_dependencies, key => key.Write(writer), value => writer.WriteList(value, x => writer.WriteString(x)));
		}

		/// <summary>
		/// Creates a tracker that also checks the given values
		/// </summary>
		/// <param name="configValues">Values to check as well, replacing any for the same key</param>
		/// <returns>The combined tracker</returns>
		public ConfigValueTracker With(IReadOnlyDictionary<ConfigDependencyKey, IReadOnlyList<string>?> configValues)
		{
			if (configValues.Count == 0)
			{
				return this;
			}
			Dictionary<ConfigDependencyKey, IReadOnlyList<string>?> combined = new(_dependencies);
			foreach ((ConfigDependencyKey key, IReadOnlyList<string>? values) in configValues)
			{
				combined[key] = values;
			}
			return new ConfigValueTracker(combined);
		}

		/// <summary>
		/// Checks whether the list of dependencies is still valid
		/// </summary>
		/// <returns></returns>
		public bool IsValid()
		{
			foreach (KeyValuePair<ConfigDependencyKey, IReadOnlyList<string>?> pair in _dependencies)
			{
				// Read the appropriate hierarchy
				ConfigHierarchy hierarchy = ConfigCache.ReadHierarchy(pair.Key.Type, pair.Key.ProjectDir, pair.Key.Platform);

				// Get the value(s) associated with this key
				IReadOnlyList<string>? newValues;
				hierarchy.TryGetValues(pair.Key.SectionName, pair.Key.KeyName, out newValues);

				// Check if they're different
				if (pair.Value == null)
				{
					if (newValues != null)
					{
						return false;
					}
				}
				else
				{
					if (newValues == null || !Enumerable.SequenceEqual(pair.Value, newValues, StringComparer.Ordinal))
					{
						return false;
					}
				}
			}
			return true;
		}
	}
}

