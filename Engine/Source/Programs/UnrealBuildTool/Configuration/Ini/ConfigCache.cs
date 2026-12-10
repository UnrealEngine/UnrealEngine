// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Diagnostics.CodeAnalysis;
using System.Reflection;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;

namespace UnrealBuildTool
{
	/// <summary>
	/// Caches config files and config file hierarchies
	/// </summary>
	public static class ConfigCache
	{
		/// <summary>
		/// Delegate to add a value to an ICollection in a target object
		/// </summary>
		/// <param name="targetObject">The object containing the field to be modified</param>
		/// <param name="valueObject">The value to add</param>
		delegate void AddElementDelegate(object targetObject, object? valueObject);

		/// <summary>
		/// Caches information about a member with a [ConfigFile] attribute in a type
		/// </summary>
		abstract class ConfigMember
		{
			/// <summary>
			/// The attribute instance
			/// </summary>
			public ConfigFileAttribute Attribute;

			/// <summary>
			/// For fields implementing ICollection, specifies the element type
			/// </summary>
			public Type? ElementType;

			/// <summary>
			/// For fields implementing ICollection, a callback to add an element type.
			/// </summary>
			public AddElementDelegate? AddElement;

			/// <summary>
			/// Constructor
			/// </summary>
			/// <param name="attribute"></param>
			public ConfigMember(ConfigFileAttribute attribute)
			{
				Attribute = attribute;
			}

			/// <summary>
			/// Returns Reflection.MemberInfo describing the target class member.
			/// </summary>
			public abstract MemberInfo MemberInfo { get; }

			/// <summary>
			/// Returns Reflection.Type of the target class member.
			/// </summary>
			public abstract Type Type { get; }

			/// <summary>
			/// Returns the value setter of the target class member.
			/// </summary>
			public abstract Action<object?, object?> SetValue { get; }

			/// <summary>
			/// Returns the value getter of the target class member.
			/// </summary>
			public abstract Func<object?, object?> GetValue { get; }
		}

		/// <summary>
		/// Caches information about a field with a [ConfigFile] attribute in a type
		/// </summary>
		class ConfigField : ConfigMember
		{
			/// <summary>
			/// Reflection description of the field with the config attribute.
			/// </summary>
			private readonly FieldInfo _fieldInfo;

			/// <summary>
			/// Constructor
			/// </summary>
			/// <param name="fieldInfo"></param>
			/// <param name="attribute"></param>
			public ConfigField(FieldInfo fieldInfo, ConfigFileAttribute attribute)
				: base(attribute)
			{
				_fieldInfo = fieldInfo;
			}

			public override MemberInfo MemberInfo => _fieldInfo;
			public override Type Type => _fieldInfo.FieldType;
			public override Action<object?, object?> SetValue => _fieldInfo.SetValue;
			public override Func<object?, object?> GetValue => _fieldInfo.GetValue;
		}

		/// <summary>
		/// Caches information about a property with a [ConfigFile] attribute in a type
		/// </summary>
		class ConfigProperty : ConfigMember
		{
			/// <summary>
			/// Reflection description of the property with the config attribute.
			/// </summary>
			private readonly PropertyInfo _propertyInfo;

			/// <summary>
			/// Constructor
			/// </summary>
			/// <param name="propertyInfo"></param>
			/// <param name="attribute"></param>
			public ConfigProperty(PropertyInfo propertyInfo, ConfigFileAttribute attribute)
				: base(attribute)
			{
				_propertyInfo = propertyInfo;
			}

			public override MemberInfo MemberInfo => _propertyInfo;
			public override Type Type => _propertyInfo.PropertyType;
			public override Action<object?, object?> SetValue => _propertyInfo.SetValue;
			public override Func<object?, object?> GetValue => _propertyInfo.GetValue;
		}

		/// <summary>
		/// Allowed modification types allowed for default config files
		/// </summary>
		public enum ConfigDefaultUpdateType
		{
			/// <summary>
			/// Used for non-array types, this will replace a setting, or it will add a setting if it doesn't exist
			/// </summary>
			SetValue,
			/// <summary>
			/// Used to add an array entry to the end of any existing array entries, or will add to the end of the section
			/// </summary>
			AddArrayEntry,
		}

		/// <summary>
		/// Stores information identifying a unique config hierarchy
		/// </summary>
		class ConfigHierarchyKey
		{
			/// <summary>
			/// The hierarchy type
			/// </summary>
			public ConfigHierarchyType Type;

			/// <summary>
			/// The project directory to read from
			/// </summary>
			public DirectoryReference? ProjectDir;

			/// <summary>
			/// Which platform-specific files to read
			/// </summary>
			public UnrealTargetPlatform Platform;

			/// <summary>
			/// Custom config subdirectory to load
			/// </summary>
			public string CustomConfig;

			/// <summary>
			/// Custom override strings
			/// </summary>
			public List<string> OverrideStrings;

			/// <summary>
			/// A hotfix directory where modifications/additions to config files can be read from
			/// </summary>
			public DirectoryReference? HotfixDir;

			/// <summary>
			/// If specified, this hierarchy will include plugins enabled for the given target type
			/// </summary>
			public TargetType? IncludePluginsForTargetType;

			/// <summary>
			/// Plugins whose config is read regardless of their enabled state
			/// </summary>
			public IReadOnlyList<DirectoryReference> AdditionalPluginDirs;

			/// <summary>
			/// Constructor
			/// </summary>
			/// <param name="type">The hierarchy type</param>
			/// <param name="projectDir">The project directory to read from</param>
			/// <param name="platform">Which platform-specific files to read</param>
			/// <param name="customConfig">Custom config subdirectory to load</param>
			/// <param name="overrideStrings">Custom override strings</param>
			/// <param name="hotfixDir">A hotfix directory where modifications/additions to config files can be read from</param>
			/// <param name="includePluginsForTargetType">If specified, this hierarchy will unclude plugins enabled for the given target type</param>
			/// <param name="additionalPluginDirs">Plugins whose config is read regardless of their enabled state</param>
			public ConfigHierarchyKey(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string customConfig, List<string> overrideStrings, DirectoryReference? hotfixDir, TargetType? includePluginsForTargetType, IReadOnlyList<DirectoryReference>? additionalPluginDirs = null)
			{
				Type = type;
				ProjectDir = projectDir;
				Platform = platform;
				CustomConfig = customConfig;
				OverrideStrings = overrideStrings;
				HotfixDir = hotfixDir;
				IncludePluginsForTargetType = includePluginsForTargetType;
				AdditionalPluginDirs = additionalPluginDirs ?? [];
			}

			/// <summary>
			/// Test whether this key is equal to another object
			/// </summary>
			/// <param name="obj">The object to compare against</param>
			/// <returns>True if the objects match, false otherwise</returns>
			public override bool Equals(object? obj)
			{
				ConfigHierarchyKey? otherKey = obj as ConfigHierarchyKey;
				return otherKey != null &&
					otherKey.Type == Type &&
					otherKey.ProjectDir == ProjectDir &&
					otherKey.Platform == Platform &&
					otherKey.CustomConfig == CustomConfig &&
					otherKey.OverrideStrings.SequenceEqual(OverrideStrings) &&
					otherKey.HotfixDir == HotfixDir &&
					otherKey.IncludePluginsForTargetType == IncludePluginsForTargetType &&
					otherKey.AdditionalPluginDirs.SequenceEqual(AdditionalPluginDirs);
			}

			/// <summary>
			/// Returns a stable hash of this object
			/// </summary>
			/// <returns>Hash value for this object</returns>
			public override int GetHashCode()
			{
				int hash = 17;
				hash = (hash * 31) + Type.GetHashCode();
				hash = (hash * 31) + ((ProjectDir == null) ? 0 : ProjectDir.GetHashCode());
				hash = (hash * 31) + Platform.GetHashCode();
				hash = (hash * 31) + CustomConfig.GetHashCode(StringComparison.Ordinal);
				foreach (string overrideString in OverrideStrings)
				{
					hash = (hash * 31) + overrideString.GetHashCode(StringComparison.Ordinal);
				}
				hash = (hash * 31) + ((HotfixDir == null) ? 0 : HotfixDir.GetHashCode());
				hash = (hash * 31) + ((IncludePluginsForTargetType == null) ? 0 : IncludePluginsForTargetType.GetHashCode());
				foreach (DirectoryReference additionalPluginDir in AdditionalPluginDirs)
				{
					hash = (hash * 31) + additionalPluginDir.GetHashCode();
				}

				return hash;
			}
		}

		/// <summary>
		/// Cache of individual config files
		/// </summary>
		static readonly ConcurrentDictionary<FileReference, Lazy<ConfigFile?>> s_locationToConfigFile = [];

		/// <summary>
		/// Cache of config hierarchies by project
		/// </summary>
		static readonly ConcurrentDictionary<ConfigHierarchyKey, Lazy<ConfigHierarchy>> s_hierarchyKeyToHierarchy = [];

		/// <summary>
		/// Cache of config fields by type
		/// </summary>
		static readonly ConcurrentDictionary<Type, Lazy<List<ConfigMember>>> s_typeToConfigMembers = [];

		/// <summary>
		/// Attempts to read a config file (or retrieve it from the cache)
		/// </summary>
		/// <param name="location">Location of the file to read</param>
		/// <param name="configFile">On success, receives the parsed config file</param>
		/// <returns>True if the file exists and was read, false otherwise</returns>
		internal static bool TryReadFile(FileReference location, [NotNullWhen(true)] out ConfigFile? configFile)
		{
			configFile = s_locationToConfigFile.GetOrAdd(location, static location => new Lazy<ConfigFile?>(() =>
			{
				if (FileReference.Exists(location))
				{
					return new ConfigFile(location);
				}

				// Note: it's important to keep the null value here so we don't keep checking for files that don't exist
				return null;
			})).Value;
			return configFile != null;
		}

		/// <summary>
		/// Reads a config hierarchy (or retrieve it from the cache)
		/// </summary>
		/// <param name="type">The type of hierarchy to read</param>
		/// <param name="projectDir">The project directory to read the hierarchy for</param>
		/// <param name="platform">Which platform to read platform-specific config files for</param>
		/// <param name="customConfig">Optional override config directory to search, for support of multiple target types</param>
		/// <param name="customArgs">Optional list of command line arguments added to the existing command line arguments</param>
		/// <param name="hotfixDir">A hotfix directory where modifications/additions to config files can be read from</param>
		/// <param name="includePluginsForTargetType">If specified, this hierarchy will unclude plugins enabled for the given target type</param>
		/// <param name="additionalPluginDirs">Plugins whose config is read regardless of their enabled state</param>
		/// <returns>The requested config hierarchy</returns>
		public static ConfigHierarchy ReadHierarchy(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string customConfig = "", string[]? customArgs = null, DirectoryReference? hotfixDir = null, TargetType? includePluginsForTargetType = null, IReadOnlyList<DirectoryReference>? additionalPluginDirs = null)
		{
			CommandLineArguments combinedArgs;
			if (customArgs != null)
			{
				List<string> commandLineArgs = [.. Environment.GetCommandLineArgs()];
				foreach (string customArg in customArgs)
				{
					if (customArg.StartsWith('-'))
					{
						commandLineArgs.Add(customArg);
					}
					else
					{
						commandLineArgs.Add("-" + customArg);
					}
				}
				combinedArgs = new CommandLineArguments([.. commandLineArgs]);
			}
			else
			{
				combinedArgs = new CommandLineArguments(Environment.GetCommandLineArgs());
			}

			return ReadHierarchy(type, projectDir, platform, customConfig, combinedArgs, hotfixDir, includePluginsForTargetType, additionalPluginDirs);
		}

		/// <summary>
		/// The argument that sets the custom config directory a hierarchy is read with
		/// </summary>
		const string CustomConfigArgPrefix = "-CustomConfig=";

		/// <summary>
		/// Gets the prefix of the arguments that override a value in a hierarchy
		/// </summary>
		/// <param name="type">The config hierarchy type</param>
		/// <returns>The prefix, for example "-ini:Engine:"</returns>
		static string GetIniOverridePrefix(ConfigHierarchyType type) => $"-ini:{type}:";

		/// <summary>
		/// Selects the arguments that ReadHierarchy reads for a hierarchy: its -ini: overrides and -CustomConfig=
		/// </summary>
		/// <param name="type">The config hierarchy type</param>
		/// <param name="arguments">The arguments to select from</param>
		/// <returns>The selected arguments in their original order, or an empty sequence if there are none</returns>
		internal static IEnumerable<string> SelectHierarchyArguments(ConfigHierarchyType type, IEnumerable<string> arguments)
		{
			string iniPrefix = GetIniOverridePrefix(type);
			return arguments.Where(x => x.StartsWith(iniPrefix, StringComparison.OrdinalIgnoreCase) || x.StartsWith(CustomConfigArgPrefix, StringComparison.OrdinalIgnoreCase));
		}

		/// <summary>
		/// Reads a config hierarchy (or retrieve it from the cache)
		/// </summary>
		/// <param name="type">The type of hierarchy to read</param>
		/// <param name="projectDir">The project directory to read the hierarchy for</param>
		/// <param name="platform">Which platform to read platform-specific config files for</param>
		/// <param name="customConfig">Optional override config directory to search, for support of multiple target types</param>
		/// <param name="cmdLineArgs">The command line arguments to parse</param>
		/// <param name="hotfixDir">A hotfix directory where modifications/additions to config files can be read from</param>
		/// <param name="includePluginsForTargetType">If specified, this hierarchy will unclude plugins enabled for the given target type</param>
		/// <param name="additionalPluginDirs">Plugins whose config is read regardless of their enabled state</param>
		/// <returns>The requested config hierarchy</returns>
		public static ConfigHierarchy ReadHierarchy(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform,
			string customConfig, CommandLineArguments cmdLineArgs, DirectoryReference? hotfixDir = null, TargetType? includePluginsForTargetType = null, IReadOnlyList<DirectoryReference>? additionalPluginDirs = null)
		{
			// Handle command line overrides
			List<string> overrideStrings = [];

			string iniConfigArgPrefix = GetIniOverridePrefix(type);
			foreach (string hierarchyArg in SelectHierarchyArguments(type, cmdLineArgs))
			{
				if (hierarchyArg.StartsWith(iniConfigArgPrefix, StringComparison.OrdinalIgnoreCase))
				{
					overrideStrings.Add(hierarchyArg.Substring(iniConfigArgPrefix.Length));
				}
				else
				{
					customConfig = hierarchyArg.Substring(CustomConfigArgPrefix.Length);
				}
			}
			bool dumpIniLoads = cmdLineArgs.Any(x => x.Equals("-dumpiniloads", StringComparison.OrdinalIgnoreCase));

			customConfig ??= String.Empty;

			// Get the key to use for the cache. It cannot be null, so we use the engine directory if a project directory is not given.
			ConfigHierarchyKey key = new(type, projectDir, platform, customConfig, overrideStrings, hotfixDir, includePluginsForTargetType, additionalPluginDirs);

			ILogger logger = NullLogger.Instance;

			if (dumpIniLoads)
			{
				logger = Log.Logger;
			}

			// Try to get the cached hierarchy with this key
			logger.LogInformation("Requested Hierarchy: {Type},{ProjectDir},{Platform},{CustomConfig}", type, projectDir, platform, customConfig);
			return s_hierarchyKeyToHierarchy.GetOrAdd(key, new Lazy<ConfigHierarchy>(() => InternalReadHierarchy(logger, type, projectDir, platform, customConfig, hotfixDir, includePluginsForTargetType, overrideStrings, key.AdditionalPluginDirs))).Value;
		}

		static ConfigHierarchy InternalReadHierarchy(ILogger logger, ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string customConfig
			, DirectoryReference? hotfixDir, TargetType? includePluginsForTargetType, List<string> overrideStrings, IReadOnlyList<DirectoryReference> additionalPluginDirs)
		{
			// Find all the input files
			List<ConfigFile> files = [];
			IEnumerable<FileReference> iniFileNames = ConfigHierarchy.EnumerateConfigFileLocations(type, projectDir, platform, customConfig, includePluginsForTargetType, additionalPluginDirs);
			List<FileReference> readFiles = [];
			foreach (FileReference iniFileName in iniFileNames)
			{
				ConfigFile? file;
				logger.LogInformation("Trying to load: {IniPath}", iniFileName);
				if (TryReadFile(iniFileName, out file))
				{
					logger.LogInformation($"    Found!");
					files.Add(file);
					readFiles.Add(iniFileName);
				}

				if (hotfixDir != null)
				{
					FileReference hotfixFile = FileReference.Combine(hotfixDir, iniFileName.GetFileName());

					if (TryReadFile(hotfixFile, out file))
					{
						logger.LogInformation("    Hotfixed with '{HotfixPath}'", hotfixFile);
						files.Add(file);
						readFiles.Add(hotfixFile);
					}
				}
			}

			foreach (string overrideString in overrideStrings)
			{
				ConfigFile overrideFile = new(overrideString);
				files.Add(overrideFile);
				logger.LogInformation("Trying to load override: {OverridePath}", overrideFile);
			}

			// Create the hierarchy
			return new ConfigHierarchy(files, readFiles);
		}

		/// <summary>
		/// Gets a list of ConfigFields for the given type
		/// </summary>
		/// <param name="targetObjectType">Type to get configurable fields for</param>
		/// <returns>List of config fields for the given type</returns>
		static List<ConfigMember> FindConfigMembersForType(Type targetObjectType)
		{
			return s_typeToConfigMembers.GetOrAdd(targetObjectType, static targetObjectType => new Lazy<List<ConfigMember>>(() =>
			{
				List<ConfigMember> members = [];
				if (targetObjectType.BaseType != null)
				{
					members.AddRange(FindConfigMembersForType(targetObjectType.BaseType));
				}
				foreach (FieldInfo fieldInfo in targetObjectType.GetFields(BindingFlags.Instance | BindingFlags.GetField | BindingFlags.GetProperty | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly))
				{
					ProcessConfigTypeMember<FieldInfo>(fieldInfo, members, (fieldInfo, attribute) => new ConfigField(fieldInfo, attribute));
				}
				foreach (PropertyInfo propertyInfo in targetObjectType.GetProperties(BindingFlags.Instance | BindingFlags.GetField | BindingFlags.GetProperty | BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.DeclaredOnly))
				{
					ProcessConfigTypeMember<PropertyInfo>(propertyInfo, members, (propertyInfo, attribute) => new ConfigProperty(propertyInfo, attribute));
				}
				return members;
			})).Value;
		}

		static void ProcessConfigTypeMember<MEMBER>(MEMBER memberInfo, List<ConfigMember> members, Func<MEMBER, ConfigFileAttribute, ConfigMember> createConfigMember)
			where MEMBER : System.Reflection.MemberInfo
		{
			IEnumerable<ConfigFileAttribute> attributes = memberInfo.GetCustomAttributes<ConfigFileAttribute>();
			foreach (ConfigFileAttribute attribute in attributes)
			{
				// Copy the field 
				ConfigMember setter = createConfigMember(memberInfo, attribute);

				// Check if the field type implements ICollection<>. If so, we can take multiple values.
				foreach (Type interfaceType in setter.Type.GetInterfaces())
				{
					if (interfaceType.IsGenericType && interfaceType.GetGenericTypeDefinition() == typeof(ICollection<>))
					{
						MethodInfo methodInfo = interfaceType.GetRuntimeMethod("Add", [interfaceType.GenericTypeArguments[0]])!;
						setter.AddElement = (target, value) => { methodInfo.Invoke(setter.GetValue(target), [value]); };
						setter.ElementType = interfaceType.GenericTypeArguments[0];
						break;
					}
				}

				// Add it to the output list
				members.Add(setter);
			}
		}

		/// <summary>
		/// Read config settings for the given object
		/// </summary>
		/// <param name="projectDir">Path to the project directory</param>
		/// <param name="platform">The platform being built</param>
		/// <param name="targetObject">Object to receive the settings</param>
		/// <param name="customConfig">Optional override config directory to search, for support of multiple target types</param>
		public static void ReadSettings(DirectoryReference? projectDir, UnrealTargetPlatform platform, object targetObject, string customConfig = "")
		{
			ReadSettings(projectDir, platform, targetObject, null, null, customConfig);
		}

		/// <summary>
		/// Read config settings for the given object
		/// </summary>
		/// <param name="projectDir">Path to the project directory</param>
		/// <param name="platform">The platform being built</param>
		/// <param name="targetObject">Object to receive the settings</param>
		/// <param name="configValues">Will be populated with config values that were retrieved. May be null.</param>
		/// <param name="cmdLineArgs">Command line arguments, if null the application's command line arguments will be used</param>
		/// <param name="customConfig">Optional override config directory to search, for support of multiple target types</param>
		internal static void ReadSettings(DirectoryReference? projectDir, UnrealTargetPlatform platform, object targetObject, Dictionary<ConfigDependencyKey, IReadOnlyList<string>?>? configValues, CommandLineArguments? cmdLineArgs, string customConfig = "")
		{
			List<ConfigMember> members = FindConfigMembersForType(targetObject.GetType());

			foreach (ConfigMember member in members)
			{
				// Read the hierarchy listed
				ConfigHierarchy hierarchy;

				if (cmdLineArgs == null)
				{
					hierarchy = ReadHierarchy(member.Attribute.ConfigType, projectDir, platform, customConfig);
				}
				else
				{
					hierarchy = ReadHierarchy(member.Attribute.ConfigType, projectDir, platform, customConfig, cmdLineArgs);
				}

				// Get the key name
				string keyName = member.Attribute.KeyName ?? member.MemberInfo.Name;

				// Get the value(s) associated with this key
				IReadOnlyList<string>? values;
				hierarchy.TryGetValues(member.Attribute.SectionName, keyName, out values);

				// Parse the values from the config files and update the target object
				if (member.AddElement == null)
				{
					if (values != null && values.Count == 1)
					{
						object? value;
						if (TryParseValue(values[0], member.Type, out value))
						{
							member.SetValue(targetObject, value);
						}
					}
				}
				else
				{
					if (values != null)
					{
						foreach (string item in values)
						{
							object? value;
							if (TryParseValue(item, member.ElementType!, out value))
							{
								member.AddElement(targetObject, value);
							}
						}
					}
				}

				// Save the dependency
				if (configValues != null)
				{
					ConfigDependencyKey key = new(member.Attribute.ConfigType, projectDir, platform, member.Attribute.SectionName, keyName, customConfig, cmdLineArgs);
					configValues[key] = values;
				}
			}
		}

		/// <summary>
		/// Attempts to parse the given text into an object which matches a specific field type
		/// </summary>
		/// <param name="text">The text to parse</param>
		/// <param name="fieldType">The type of field to parse</param>
		/// <param name="value">If successful, a value of type 'FieldType'</param>
		/// <returns>True if the value could be parsed, false otherwise</returns>
		public static bool TryParseValue(string text, Type fieldType, out object? value)
		{
			if (fieldType == typeof(string))
			{
				value = text;
				return true;
			}
			else if (fieldType == typeof(bool))
			{
				bool boolValue;
				if (ConfigHierarchy.TryParse(text, out boolValue))
				{
					value = boolValue;
					return true;
				}
				else
				{
					value = null;
					return false;
				}
			}
			else if (fieldType == typeof(int))
			{
				int intValue;
				if (ConfigHierarchy.TryParse(text, out intValue))
				{
					value = intValue;
					return true;
				}
				else
				{
					value = null;
					return false;
				}
			}
			else if (fieldType == typeof(float))
			{
				float floatValue;
				if (ConfigHierarchy.TryParse(text, out floatValue))
				{
					value = floatValue;
					return true;
				}
				else
				{
					value = null;
					return false;
				}
			}
			else if (fieldType == typeof(double))
			{
				double doubleValue;
				if (ConfigHierarchy.TryParse(text, out doubleValue))
				{
					value = doubleValue;
					return true;
				}
				else
				{
					value = null;
					return false;
				}
			}
			else if (fieldType == typeof(Guid))
			{
				Guid guidValue;
				if (ConfigHierarchy.TryParse(text, out guidValue))
				{
					value = guidValue;
					return true;
				}
				else
				{
					value = null;
					return false;
				}
			}
			else if (fieldType.IsEnum)
			{
				try
				{
					value = Enum.Parse(fieldType, text);
					return true;
				}
				catch
				{
					value = null;
					return false;
				}
			}
			else if (fieldType.GetGenericTypeDefinition() == typeof(Nullable<>))
			{
				return TryParseValue(text, fieldType.GetGenericArguments()[0], out value);
			}
			else
			{
				throw new Exception("Unsupported type for [ConfigFile] attribute");
			}
		}

		#region Updating Default Config file support

		/// <summary>
		/// Calculates the path to where the project's Default config of the type given (ie DefaultEngine.ini)
		/// </summary>
		/// <param name="configType">Game, Engine, etc</param>
		/// <param name="projectDir">Project directory, used to find Config/Default[Type].ini</param>
		public static FileReference GetDefaultConfigFileReference(ConfigHierarchyType configType, DirectoryReference projectDir)
		{
			return FileReference.Combine(projectDir, "Config", $"Default{configType}.ini");
		}

		/// <summary>
		/// Calculates the path to where the project's platform specific config of the type given (ie DefaultEngine.ini)
		/// </summary>
		/// <param name="configType">Game, Engine, etc</param>
		/// <param name="projectDir">Project directory, used to find Config/Default[Type].ini</param>
		/// <param name="platform">Platform name</param>
		public static FileReference GetPlatformConfigFileReference(ConfigHierarchyType configType, DirectoryReference projectDir, string platform)
		{
			return FileReference.Combine(projectDir, "Platforms", platform, "Config", $"{platform}{configType}.ini");
		}

		/// <summary>
		/// Updates a section in a Default***.ini, and will write it out. If the file is not writable, p4 can attempt to check it out.
		/// </summary>
		/// <param name="configType">Game, Engine, etc</param>
		/// <param name="projectDir">Project directory, used to find Config/Default[Type].ini</param>
		/// <param name="updateType">How to modify the secion</param>
		/// <param name="section">Name of the section with the Key in it</param>
		/// <param name="key">Key to update</param>
		/// <param name="value">Value to write for te Key</param>
		/// <param name="logger">Logger for output</param>
		/// <returns></returns>		
		public static bool WriteSettingToDefaultConfig(ConfigHierarchyType configType, DirectoryReference projectDir, ConfigDefaultUpdateType updateType, string section, string key, string value, ILogger logger)
		{
			FileReference defaultConfigFile = GetDefaultConfigFileReference(configType, projectDir);
			return WriteSettingToConfigFile(defaultConfigFile, updateType, section, key, value, logger);
		}

		/// <summary>
		/// Updates a section in a Default***.ini, and will write it out. If the file is not writable, p4 can attempt to check it out.
		/// </summary>
		/// <param name="configType">Game, Engine, etc</param>
		/// <param name="projectDir">Project directory, used to find Config/Default[Type].ini</param>
		/// <param name="platform">Platform name. Must have a directory under projects Platforms subdirectory</param>
		/// <param name="updateType">How to modify the secion</param>
		/// <param name="section">Name of the section with the Key in it</param>
		/// <param name="key">Key to update</param>
		/// <param name="value">Value to write for te Key</param>
		/// <param name="logger">Logger for output</param>
		/// <returns></returns>		
		public static bool WriteSettingToPlatformConfigFile(ConfigHierarchyType configType, DirectoryReference projectDir, string platform, ConfigDefaultUpdateType updateType, string section, string key, string value, ILogger logger)
		{
			FileReference platformConfigFile = GetPlatformConfigFileReference(configType, projectDir, platform);
			return WriteSettingToConfigFile(platformConfigFile, updateType, section, key, value, logger);
		}

		/// <summary>
		/// Updates a section in config file, and will write it out. If the file is not writable, p4 can attempt to check it out.
		/// </summary>
		/// <param name="configFile">Config file (.ini) name</param>
		/// <param name="updateType">How to modify the secion</param>
		/// <param name="section">Name of the section with the Key in it</param>
		/// <param name="key">Key to update</param>
		/// <param name="value">Value to write for te Key</param>
		/// <param name="logger">Logger for output</param>
		/// <returns></returns>		
		public static bool WriteSettingToConfigFile(FileReference configFile, ConfigDefaultUpdateType updateType, string section, string key, string value, ILogger logger)
		{

			if (!FileReference.Exists(configFile))
			{
				logger.LogWarning("Failed to find config file '{DefaultConfigFile}' to update", configFile);
				return false;
			}

			if (File.GetAttributes(configFile.FullName).HasFlag(FileAttributes.ReadOnly))
			{
				logger.LogWarning("Config file '{ConfigFile}' is read-only, unable to write setting {Key}", configFile.FullName, key);
				return false;
			}

			// generate the section header
			string sectionString = $"[{section}]";

			// genrate the line we are going to write to the config
			string keyWithEquals = $"{key}=";
			string lineToWrite = (updateType == ConfigDefaultUpdateType.AddArrayEntry ? "+" : "");
			lineToWrite += keyWithEquals + value;

			// read in all the lines so we can insert or replace one
			List<string> lines = [.. File.ReadAllLines(configFile.FullName)];

			// look for the section
			int sectionIndex = -1;
			for (int index = 0; index < lines.Count; index++)
			{
				if (lines[index].Trim().Equals(sectionString, StringComparison.OrdinalIgnoreCase))
				{
					sectionIndex = index;
					break;
				}
			}

			// if section not found, just append to the end
			if (sectionIndex == -1)
			{
				lines.Add(sectionString);
				lines.Add(lineToWrite);

				File.WriteAllLines(configFile.FullName, lines);
				return true;
			}

			// find the last line in the section with the prefix
			int lastIndexOfPrefix = -1;
			int nextSectionIndex = -1;
			for (int index = sectionIndex + 1; index < lines.Count; index++)
			{
				string line = lines[index];
				if (line.StartsWith('+') || line.StartsWith('-') || line.StartsWith('.') || line.StartsWith('!'))
				{
					line = line.Substring(1);
				}

				// look for last array entry in case of multiples (or the only line for non-array type)
				if (line.StartsWith(keyWithEquals, StringComparison.InvariantCultureIgnoreCase))
				{
					lastIndexOfPrefix = index;
				}
				else if (lines[index].StartsWith('['))
				{
					nextSectionIndex = index;
					// we found another section, so break out
					break;
				}
			}

			// now we know enough to either insert or replace a line

			// if we never found the key, we will insert at the end of the section
			if (lastIndexOfPrefix == -1)
			{
				// if we didn't find a next section, thjen we will insert at the end of the file
				if (nextSectionIndex == -1)
				{
					nextSectionIndex = lines.Count;
				}

				// move past blank lines between sections
				while (String.IsNullOrWhiteSpace(lines[nextSectionIndex - 1]))
				{
					nextSectionIndex--;
				}
				// insert before the next section (or end of file)
				lines.Insert(nextSectionIndex, lineToWrite);
			}
			// otherwise, insert after, or replace, a line, depending on type
			else
			{
				if (updateType == ConfigDefaultUpdateType.AddArrayEntry)
				{
					lines.Insert(lastIndexOfPrefix + 1, lineToWrite);
				}
				else
				{
					lines[lastIndexOfPrefix] = lineToWrite;
				}
			}

			// now the lines are updated, we can overwrite the file
			File.WriteAllLines(configFile.FullName, lines);
			return true;
		}

		/// <summary>
		/// Invalidates the hierarchy internal caches so that next call to ReadHierarchy will re-read from disk
		/// but existing ones will still be valid with old values
		/// </summary>
		public static void InvalidateCaches()
		{
			lock (s_locationToConfigFile)
			{
				s_locationToConfigFile.Clear();
			}

			lock (s_hierarchyKeyToHierarchy)
			{
				s_hierarchyKeyToHierarchy.Clear();
			}
		}

		#endregion
	}
}
