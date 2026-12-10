// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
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
		/// The custom config directory the key is read with
		/// </summary>
		public string CustomConfig;

		/// <summary>
		/// How the config hierarchy of the key is read, besides its custom config
		/// </summary>
		public ConfigReadContext ReadContext;

		/// <summary>
		/// The arguments the key is read with when ReadContext is Arguments, limited to the ones that change its hierarchy; empty otherwise
		/// </summary>
		public string[] Arguments;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="type">The config hierarchy type</param>
		/// <param name="projectDir">Project directory to read config files from</param>
		/// <param name="platform">The platform being built</param>
		/// <param name="sectionName">The section name</param>
		/// <param name="keyName">The key name</param>
		/// <param name="customConfig">The custom config directory the key is read with</param>
		/// <param name="arguments">The arguments the key is read with, or null for the process command line</param>
		public ConfigDependencyKey(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string sectionName, string keyName, string customConfig, CommandLineArguments? arguments)
		{
			Type = type;
			ProjectDir = projectDir;
			Platform = platform;
			SectionName = sectionName;
			KeyName = keyName;
			CustomConfig = customConfig;
			ReadContext = (arguments == null) ? ConfigReadContext.ProcessCommandLine : ConfigReadContext.Arguments;
			Arguments = (arguments == null) ? [] : [.. ConfigCache.SelectHierarchyArguments(type, arguments)];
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
			CustomConfig = reader.ReadString() ?? String.Empty;
			ReadContext = (ConfigReadContext)reader.ReadInt();
			Arguments = reader.ReadArray(() => reader.ReadString() ?? String.Empty) ?? [];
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
			writer.WriteString(CustomConfig);
			writer.WriteInt((int)ReadContext);
			writer.WriteArray(Arguments, x => writer.WriteString(x));
		}

		/// <summary>
		/// Reads the values of this key, with the context it was read with
		/// </summary>
		/// <returns>The values of the key, or null if it is not set</returns>
		public IReadOnlyList<string>? ReadValues()
		{
			ConfigHierarchy hierarchy = (ReadContext == ConfigReadContext.ProcessCommandLine) ? ConfigCache.ReadHierarchy(Type, ProjectDir, Platform, CustomConfig) : ConfigCache.ReadHierarchy(Type, ProjectDir, Platform, CustomConfig, new CommandLineArguments(Arguments));
			hierarchy.TryGetValues(SectionName, KeyName, out IReadOnlyList<string>? values);
			return values;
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
			return other is not null && Type == other.Type && ProjectDir == other.ProjectDir && Platform == other.Platform && SectionName == other.SectionName && KeyName == other.KeyName
				&& CustomConfig == other.CustomConfig && ReadContext == other.ReadContext && Enumerable.SequenceEqual(Arguments, other.Arguments, StringComparer.Ordinal);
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
			hash = (hash * 31) + CustomConfig.GetHashCode(StringComparison.Ordinal);
			hash = (hash * 31) + ReadContext.GetHashCode();
			foreach (string argument in Arguments)
			{
				hash = (hash * 31) + argument.GetHashCode(StringComparison.Ordinal);
			}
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
		readonly Dictionary<ConfigDependencyKey, IReadOnlyList<string>?> _dependencies;

		/// <summary>
		/// Arguments that TryGetValues reads the config hierarchy with, or null for the process command line
		/// </summary>
		readonly CommandLineArguments? _arguments;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="configValues">Values that have been read</param>
		/// <param name="arguments">Arguments to read further values with, such as the target's own; null for the process command line</param>
		public ConfigValueTracker(IReadOnlyDictionary<ConfigDependencyKey, IReadOnlyList<string>?> configValues, CommandLineArguments? arguments = null)
		{
			_dependencies = new Dictionary<ConfigDependencyKey, IReadOnlyList<string>?>(configValues);
			_arguments = arguments;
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
		/// Reads the values of a config key and records them, so that a makefile using this tracker is invalidated when they change
		/// </summary>
		/// <param name="type">The config hierarchy type</param>
		/// <param name="projectDir">Project directory to read config files from</param>
		/// <param name="platform">The platform being built</param>
		/// <param name="sectionName">The section name</param>
		/// <param name="keyName">The key name</param>
		/// <param name="values">The values of the key, or null if it is not set</param>
		/// <returns>True if the key is set</returns>
		public bool TryGetValues(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string sectionName, string keyName, [NotNullWhen(true)] out IReadOnlyList<string>? values)
		{
			ConfigDependencyKey key = new(type, projectDir, platform, sectionName, keyName, String.Empty, _arguments);
			values = key.ReadValues();
			_dependencies[key] = values;
			return values != null;
		}

		/// <summary>
		/// Adds the keys another tracker has recorded, each with the context it was read with
		/// </summary>
		/// <param name="other">The tracker to add the keys of</param>
		internal void Merge(ConfigValueTracker other)
		{
			foreach (KeyValuePair<ConfigDependencyKey, IReadOnlyList<string>?> pair in other._dependencies)
			{
				_dependencies[pair.Key] = pair.Value;
			}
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
		/// Checks whether the list of dependencies is still valid
		/// </summary>
		/// <returns></returns>
		public bool IsValid()
		{
			foreach (KeyValuePair<ConfigDependencyKey, IReadOnlyList<string>?> pair in _dependencies)
			{
				// Get the value(s) associated with this key
				IReadOnlyList<string>? newValues = pair.Key.ReadValues();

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

