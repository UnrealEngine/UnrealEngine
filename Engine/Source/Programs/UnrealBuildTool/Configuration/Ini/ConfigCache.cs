// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// <param name="TargetObject">The object containing the field to be modified</param>
		/// <param name="ValueObject">The value to add</param>
		delegate void AddElementDelegate(object TargetObject, object? ValueObject);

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
			/// Constructor
			/// </summary>
			/// <param name="type">The hierarchy type</param>
			/// <param name="projectDir">The project directory to read from</param>
			/// <param name="platform">Which platform-specific files to read</param>
			/// <param name="customConfig">Custom config subdirectory to load</param>
			/// <param name="overrideStrings">Custom override strings</param>
			/// <param name="hotfixDir">A hotfix directory where modifications/additions to config files can be read from</param>
			/// <param name="includePluginsForTargetType">If specified, this hierarchy will unclude plugins enabled for the given target type</param>
			public ConfigHierarchyKey(ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string customConfig, List<string> overrideStrings, DirectoryReference? hotfixDir, TargetType? includePluginsForTargetType)
			{
				Type = type;
				ProjectDir = projectDir;
				Platform = platform;
				CustomConfig = customConfig;
				OverrideStrings = overrideStrings;
				HotfixDir = hotfixDir;
				IncludePluginsForTargetType = includePluginsForTargetType;
			}

			/// <summary>
			/// Test whether this key is equal to another object
			/// </summary>
			/// <param name="Other">The object to compare against</param>
			/// <returns>True if the objects match, false otherwise</returns>
			public override bool Equals(object? Other)
			{
				ConfigHierarchyKey? otherKey = Other as ConfigHierarchyKey;
				return otherKey != null &&
					otherKey.Type == Type &&
					otherKey.ProjectDir == ProjectDir &&
					otherKey.Platform == Platform &&
					otherKey.CustomConfig == CustomConfig &&
					otherKey.OverrideStrings.SequenceEqual(OverrideStrings) &&
					otherKey.HotfixDir == HotfixDir &&
					otherKey.IncludePluginsForTargetType == IncludePluginsForTargetType;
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
		/// <param name="ConfigFile">On success, receives the parsed config file</param>
		/// <returns>True if the file exists and was read, false otherwise</returns>
		internal static bool TryReadFile(FileReference location, [NotNullWhen(true)] out ConfigFile? ConfigFile)
		{
			ConfigFile = s_locationToConfigFile.GetOrAdd(location, static location => new Lazy<ConfigFile?>(() =>
			{
				if (FileReference.Exists(location))
				{
					return new ConfigFile(location);
				}

				// Note: it's important to keep the null value here so we don't keep checking for files that don't exist
				return null;
			})).Value;
			return ConfigFile != null;
		}

		/// <summary>
		/// Reads a config hierarchy (or retrieve it from the cache)
		/// </summary>
		/// <param name="Type">The type of hierarchy to read</param>
		/// <param name="ProjectDir">The project directory to read the hierarchy for</param>
		/// <param name="Platform">Which platform to read platform-specific config files for</param>
		/// <param name="CustomConfig">Optional override config directory to search, for support of multiple target types</param>
		/// <param name="CustomArgs">Optional list of command line arguments added to the existing command line arguments</param>
		/// <param name="HotfixDir">A hotfix directory where modifications/additions to config files can be read from</param>
		/// <param name="IncludePluginsForTargetType">If specified, this hierarchy will unclude plugins enabled for the given target type</param>
		/// <returns>The requested config hierarchy</returns>
		public static ConfigHierarchy ReadHierarchy(ConfigHierarchyType Type, DirectoryReference? ProjectDir, UnrealTargetPlatform Platform, string CustomConfig = "", string[]? CustomArgs = null, DirectoryReference? HotfixDir = null, TargetType? IncludePluginsForTargetType = null)
		{
			CommandLineArguments combinedArgs;
			if (CustomArgs != null)
			{
				List<string> commandLineArgs = [.. Environment.GetCommandLineArgs()];
				foreach (string customArg in CustomArgs)
				{
					if (customArg.StartsWith("-", StringComparison.InvariantCultureIgnoreCase))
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

			return ReadHierarchy(Type, ProjectDir, Platform, CustomConfig, combinedArgs, HotfixDir, IncludePluginsForTargetType);
		}

		/// <summary>
		/// Reads a config hierarchy (or retrieve it from the cache)
		/// </summary>
		/// <param name="Type">The type of hierarchy to read</param>
		/// <param name="ProjectDir">The project directory to read the hierarchy for</param>
		/// <param name="Platform">Which platform to read platform-specific config files for</param>
		/// <param name="CustomConfig">Optional override config directory to search, for support of multiple target types</param>
		/// <param name="CmdLineArgs">The command line arguments to parse</param>
		/// <param name="HotfixDir">A hotfix directory where modifications/additions to config files can be read from</param>
		/// <param name="IncludePluginsForTargetType">If specified, this hierarchy will unclude plugins enabled for the given target type</param>
		/// <returns>The requested config hierarchy</returns>
		public static ConfigHierarchy ReadHierarchy(ConfigHierarchyType Type, DirectoryReference? ProjectDir, UnrealTargetPlatform Platform,
			string CustomConfig, CommandLineArguments CmdLineArgs, DirectoryReference? HotfixDir = null, TargetType? IncludePluginsForTargetType = null)
		{
			// Handle command line overrides
			List<string> overrideStrings = [];

			string iniConfigArgPrefix = "-ini:" + Enum.GetName(typeof(ConfigHierarchyType), Type) + ":";
			string customConfigPrefix = "-CustomConfig=";
			bool bDumpIniLoads = false;
			foreach (string cmdLineArg in CmdLineArgs)
			{
				if (cmdLineArg.StartsWith(iniConfigArgPrefix, StringComparison.OrdinalIgnoreCase))
				{
					overrideStrings.Add(cmdLineArg.Substring(iniConfigArgPrefix.Length));
				}
				if (cmdLineArg.StartsWith(customConfigPrefix, StringComparison.OrdinalIgnoreCase))
				{
					CustomConfig = cmdLineArg.Substring(customConfigPrefix.Length);
				}
				if (cmdLineArg.Equals("-dumpiniloads", StringComparison.OrdinalIgnoreCase))
				{
					bDumpIniLoads = true;
				}
			}

			CustomConfig ??= String.Empty;

			// Get the key to use for the cache. It cannot be null, so we use the engine directory if a project directory is not given.
			ConfigHierarchyKey key = new(Type, ProjectDir, Platform, CustomConfig, overrideStrings, HotfixDir, IncludePluginsForTargetType);

			ILogger logger = NullLogger.Instance;

			if (bDumpIniLoads)
			{
				logger = Log.Logger;
			}

			// Try to get the cached hierarchy with this key
			logger.LogInformation("Requested Hierarchy: {Type},{ProjectDir},{Platform},{CustomConfig}", Type, ProjectDir, Platform, CustomConfig);
			return s_hierarchyKeyToHierarchy.GetOrAdd(key, new Lazy<ConfigHierarchy>(() => InternalReadHierarchy(logger, Type, ProjectDir, Platform, CustomConfig, HotfixDir, IncludePluginsForTargetType, overrideStrings))).Value;
		}

		static ConfigHierarchy InternalReadHierarchy(ILogger logger, ConfigHierarchyType type, DirectoryReference? projectDir, UnrealTargetPlatform platform, string customConfig
			, DirectoryReference? hotfixDir, TargetType? includePluginsForTargetType, List<string> overrideStrings)
		{
			// Find all the input files
			List<ConfigFile> files = [];
			IEnumerable<FileReference> iniFileNames = ConfigHierarchy.EnumerateConfigFileLocations(type, projectDir, platform, customConfig, includePluginsForTargetType);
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
		/// <param name="ProjectDir">Path to the project directory</param>
		/// <param name="Platform">The platform being built</param>
		/// <param name="TargetObject">Object to receive the settings</param>
		/// <param name="CustomConfig">Optional override config directory to search, for support of multiple target types</param>
		public static void ReadSettings(DirectoryReference? ProjectDir, UnrealTargetPlatform Platform, object TargetObject, string CustomConfig = "")
		{
			ReadSettings(ProjectDir, Platform, TargetObject, null, null, CustomConfig);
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
					ConfigDependencyKey key = new(member.Attribute.ConfigType, projectDir, platform, member.Attribute.SectionName, keyName);
					configValues[key] = values;
				}
			}
		}

		/// <summary>
		/// Attempts to parse the given text into an object which matches a specific field type
		/// </summary>
		/// <param name="Text">The text to parse</param>
		/// <param name="FieldType">The type of field to parse</param>
		/// <param name="Value">If successful, a value of type 'FieldType'</param>
		/// <returns>True if the value could be parsed, false otherwise</returns>
		public static bool TryParseValue(string Text, Type FieldType, out object? Value)
		{
			if (FieldType == typeof(string))
			{
				Value = Text;
				return true;
			}
			else if (FieldType == typeof(bool))
			{
				bool boolValue;
				if (ConfigHierarchy.TryParse(Text, out boolValue))
				{
					Value = boolValue;
					return true;
				}
				else
				{
					Value = null;
					return false;
				}
			}
			else if (FieldType == typeof(int))
			{
				int intValue;
				if (ConfigHierarchy.TryParse(Text, out intValue))
				{
					Value = intValue;
					return true;
				}
				else
				{
					Value = null;
					return false;
				}
			}
			else if (FieldType == typeof(float))
			{
				float floatValue;
				if (ConfigHierarchy.TryParse(Text, out floatValue))
				{
					Value = floatValue;
					return true;
				}
				else
				{
					Value = null;
					return false;
				}
			}
			else if (FieldType == typeof(double))
			{
				double doubleValue;
				if (ConfigHierarchy.TryParse(Text, out doubleValue))
				{
					Value = doubleValue;
					return true;
				}
				else
				{
					Value = null;
					return false;
				}
			}
			else if (FieldType == typeof(Guid))
			{
				Guid guidValue;
				if (ConfigHierarchy.TryParse(Text, out guidValue))
				{
					Value = guidValue;
					return true;
				}
				else
				{
					Value = null;
					return false;
				}
			}
			else if (FieldType.IsEnum)
			{
				try
				{
					Value = Enum.Parse(FieldType, Text);
					return true;
				}
				catch
				{
					Value = null;
					return false;
				}
			}
			else if (FieldType.GetGenericTypeDefinition() == typeof(Nullable<>))
			{
				return TryParseValue(Text, FieldType.GetGenericArguments()[0], out Value);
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
		/// <param name="ConfigType">Game, Engine, etc</param>
		/// <param name="ProjectDir">Project directory, used to find Config/Default[Type].ini</param>
		public static FileReference GetDefaultConfigFileReference(ConfigHierarchyType ConfigType, DirectoryReference ProjectDir)
		{
			return FileReference.Combine(ProjectDir, "Config", $"Default{ConfigType}.ini");
		}

		/// <summary>
		/// Calculates the path to where the project's platform specific config of the type given (ie DefaultEngine.ini)
		/// </summary>
		/// <param name="ConfigType">Game, Engine, etc</param>
		/// <param name="ProjectDir">Project directory, used to find Config/Default[Type].ini</param>
		/// <param name="Platform">Platform name</param>
		public static FileReference GetPlatformConfigFileReference(ConfigHierarchyType ConfigType, DirectoryReference ProjectDir, string Platform)
		{
			return FileReference.Combine(ProjectDir, "Platforms", Platform, "Config", $"{Platform}{ConfigType}.ini");
		}

		/// <summary>
		/// Updates a section in a Default***.ini, and will write it out. If the file is not writable, p4 can attempt to check it out.
		/// </summary>
		/// <param name="ConfigType">Game, Engine, etc</param>
		/// <param name="ProjectDir">Project directory, used to find Config/Default[Type].ini</param>
		/// <param name="UpdateType">How to modify the secion</param>
		/// <param name="Section">Name of the section with the Key in it</param>
		/// <param name="Key">Key to update</param>
		/// <param name="Value">Value to write for te Key</param>
		/// <param name="Logger">Logger for output</param>
		/// <returns></returns>		
		public static bool WriteSettingToDefaultConfig(ConfigHierarchyType ConfigType, DirectoryReference ProjectDir, ConfigDefaultUpdateType UpdateType, string Section, string Key, string Value, ILogger Logger)
		{
			FileReference defaultConfigFile = GetDefaultConfigFileReference(ConfigType, ProjectDir);
			return WriteSettingToConfigFile(defaultConfigFile, UpdateType, Section, Key, Value, Logger);
		}

		/// <summary>
		/// Updates a section in a Default***.ini, and will write it out. If the file is not writable, p4 can attempt to check it out.
		/// </summary>
		/// <param name="ConfigType">Game, Engine, etc</param>
		/// <param name="ProjectDir">Project directory, used to find Config/Default[Type].ini</param>
		/// <param name="Platform">Platform name. Must have a directory under projects Platforms subdirectory</param>
		/// <param name="UpdateType">How to modify the secion</param>
		/// <param name="Section">Name of the section with the Key in it</param>
		/// <param name="Key">Key to update</param>
		/// <param name="Value">Value to write for te Key</param>
		/// <param name="Logger">Logger for output</param>
		/// <returns></returns>		
		public static bool WriteSettingToPlatformConfigFile(ConfigHierarchyType ConfigType, DirectoryReference ProjectDir, string Platform, ConfigDefaultUpdateType UpdateType, string Section, string Key, string Value, ILogger Logger)
		{
			FileReference platformConfigFile = GetPlatformConfigFileReference(ConfigType, ProjectDir, Platform);
			return WriteSettingToConfigFile(platformConfigFile, UpdateType, Section, Key, Value, Logger);
		}

		/// <summary>
		/// Updates a section in config file, and will write it out. If the file is not writable, p4 can attempt to check it out.
		/// </summary>
		/// <param name="ConfigFile">Config file (.ini) name</param>
		/// <param name="UpdateType">How to modify the secion</param>
		/// <param name="Section">Name of the section with the Key in it</param>
		/// <param name="Key">Key to update</param>
		/// <param name="Value">Value to write for te Key</param>
		/// <param name="Logger">Logger for output</param>
		/// <returns></returns>		
		public static bool WriteSettingToConfigFile(FileReference ConfigFile, ConfigDefaultUpdateType UpdateType, string Section, string Key, string Value, ILogger Logger)
		{

			if (!FileReference.Exists(ConfigFile))
			{
				Logger.LogWarning("Failed to find config file '{DefaultConfigFile}' to update", ConfigFile);
				return false;
			}

			if (File.GetAttributes(ConfigFile.FullName).HasFlag(FileAttributes.ReadOnly))
			{
				Logger.LogWarning("Config file '{ConfigFile}' is read-only, unable to write setting {Key}", ConfigFile.FullName, Key);
				return false;
			}

			// generate the section header
			string sectionString = $"[{Section}]";

			// genrate the line we are going to write to the config
			string keyWithEquals = $"{Key}=";
			string lineToWrite = (UpdateType == ConfigDefaultUpdateType.AddArrayEntry ? "+" : "");
			lineToWrite += keyWithEquals + Value;

			// read in all the lines so we can insert or replace one
			List<string> lines = [.. File.ReadAllLines(ConfigFile.FullName)];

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

				File.WriteAllLines(ConfigFile.FullName, lines);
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
				else if (lines[index].StartsWith("[", StringComparison.Ordinal))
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
				if (UpdateType == ConfigDefaultUpdateType.AddArrayEntry)
				{
					lines.Insert(lastIndexOfPrefix + 1, lineToWrite);
				}
				else
				{
					lines[lastIndexOfPrefix] = lineToWrite;
				}
			}

			// now the lines are updated, we can overwrite the file
			File.WriteAllLines(ConfigFile.FullName, lines);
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
