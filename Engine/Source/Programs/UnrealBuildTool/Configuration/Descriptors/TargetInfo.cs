// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;

namespace UnrealBuildTool
{
	/// <summary>
	/// Information about a target, passed along when creating a module descriptor
	/// </summary>
	public class TargetInfo
	{
		/// <summary>
		/// Name of the target
		/// </summary>
		public string Name { get; }

		/// <summary>
		/// The platform that the target is being built for
		/// </summary>
		public UnrealTargetPlatform Platform { get; }

		/// <summary>
		/// The configuration being built
		/// </summary>
		public UnrealTargetConfiguration Configuration { get; }

		/// <summary>
		/// Architecture that the target is being built for
		/// </summary>
		public UnrealArchitectures Architectures { get; }

		/// <summary>
		/// Intermediate environment. Determines if the intermediates end up in a different folder than normal.
		/// </summary>
		public UnrealIntermediateEnvironment IntermediateEnvironment { get; set; }

		/// <summary>
		/// The project containing the target
		/// </summary>
		public FileReference? ProjectFile { get; }

		/// <summary>
		/// The current build version
		/// </summary>
#pragma warning disable CA1822 // Mark members as static - used in module build files, leave as-is
		public ReadOnlyBuildVersion Version => ReadOnlyBuildVersion.Current;
#pragma warning restore CA1822

		/// <summary>
		/// Additional command line arguments for this target
		/// </summary>
		public CommandLineArguments? Arguments { get; set; }

		/// <summary>
		/// Project generation context for the target rules, or null for the values that the project generation statics give when the rules are created
		/// </summary>
		internal ProjectGenerationContext? GenerationContext { get; init; }

		/// <summary>
		/// Constructs a TargetInfo for passing to the TargetRules constructor.
		/// </summary>
		/// <param name="name">Name of the target being built</param>
		/// <param name="platform">The platform that the target is being built for</param>
		/// <param name="configuration">The configuration being built</param>
		/// <param name="architectures">The architectures being built for</param>
		/// <param name="projectFile">Path to the project file containing the target</param>
		/// <param name="arguments">Additional command line arguments for this target</param>
		/// <param name="intermediateEnvironment">Intermediate environment to use</param>
		public TargetInfo(string name, UnrealTargetPlatform platform, UnrealTargetConfiguration configuration, UnrealArchitectures? architectures, FileReference? projectFile, CommandLineArguments? arguments, UnrealIntermediateEnvironment intermediateEnvironment = UnrealIntermediateEnvironment.Default)
		{
			Name = name;
			Platform = platform;
			Configuration = configuration;
			IntermediateEnvironment = intermediateEnvironment;
			ProjectFile = projectFile;
			Arguments = arguments;

			if (architectures == null)
			{
				Architectures = UnrealArchitectureConfig.ForPlatform(platform).ActiveArchitectures(projectFile, name);
			}
			else
			{
				Architectures = architectures;
			}
		}

		/// <summary>
		/// Construct a TargetInfo from an archive on disk
		/// </summary>
		/// <param name="reader">Archive to read from</param>
		public TargetInfo(BinaryArchiveReader reader)
		{
			Name = reader.ReadString()!;
			Platform = UnrealTargetPlatform.Parse(reader.ReadString()!);
			string configurationStr = reader.ReadString()!;
			Architectures = new UnrealArchitectures(reader.ReadArray(() => reader.ReadString()!)!);
			ProjectFile = reader.ReadFileReferenceOrNull();
			string[]? argumentStrs = reader.ReadArray(() => reader.ReadString()!);

			if (!UnrealTargetConfiguration.TryParse(configurationStr, out UnrealTargetConfiguration configuration))
			{
				throw new BuildException(String.Format("The configration name {0} is not a valid configration name. Valid names are ({1})", Name,
					String.Join(",", Enum.GetValues(typeof(UnrealTargetConfiguration)).Cast<UnrealTargetConfiguration>().Select(x => x.ToString()))));
			}
			Configuration = configuration;

			string? intermediateEnvironmentStr = reader.ReadString();
			// @TODO Should this log or throw on failure?
			if (intermediateEnvironmentStr != null && UnrealIntermediateEnvironment.TryParse(intermediateEnvironmentStr, out UnrealIntermediateEnvironment intermediateEnvironment))
			{
				IntermediateEnvironment = intermediateEnvironment;
			}

			Arguments = argumentStrs == null ? null : new CommandLineArguments(argumentStrs);
		}

		/// <summary>
		/// Write a TargetInfo to an archive on disk
		/// </summary>
		/// <param name="writer">Archive to write to</param>
		public void Write(BinaryArchiveWriter writer)
		{
			writer.WriteString(Name);
			writer.WriteString(Platform.ToString());
			writer.WriteString(Configuration.ToString());
			writer.WriteArray(Architectures.Architectures.ToArray(), item => writer.WriteString(item.ToString()));
			writer.WriteFileReference(ProjectFile);
			writer.WriteArray(Arguments?.GetRawArray(), item => writer.WriteString(item));
			writer.WriteString(IntermediateEnvironment.ToString());
		}
	}
}
