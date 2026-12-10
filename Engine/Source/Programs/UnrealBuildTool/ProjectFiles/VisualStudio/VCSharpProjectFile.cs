// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Concurrent;
using System.Text.RegularExpressions;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using UnrealBuildTool.ProjectFiles.VisualStudio;

namespace UnrealBuildTool;

/// <summary>
/// Represents an existing C# project file, created by using MSBuild to parse the file from disk.
/// </summary>
internal class VCSharpProjectFile : MSBuildProjectFile
{
	/// <summary>
	/// This is the GUID that Visual Studio uses to identify a C# project file in the solution
	/// </summary>
	public override string ProjectTypeGUID => "{FAE04EC0-301F-11D3-BF4B-00C04F79EFBC}";

	/// <summary>
	/// Configurations that this project supports
	/// </summary>
	public IReadOnlySet<string> Configurations => _configurations;

	/// <summary>
	/// Constructs a new project file object
	/// </summary>
	/// <param name="initFilePath">The path to the project file on disk</param>
	/// <param name="logger">Logger for output</param>
	public VCSharpProjectFile(FileReference initFilePath, ILogger logger)
		: base(initFilePath, initFilePath.Directory, true)
	{
		try
		{
			XmlDocument document = new();
			document.Load(initFilePath.FullName);

			// Check the root element is the right type
			if (document.DocumentElement?.Name != "Project")
			{
				throw new BuildException("Unexpected root element '{0}' in project file", document.DocumentElement?.Name);
			}

			// Parse all the configurations and platforms
			// Parse the basic structure of the document, updating properties and recursing into other referenced projects as we go
			if (!IsDotnetCoreOrDotnet5Plus())
			{
				foreach (XmlElement element in document.DocumentElement.ChildNodes.OfType<XmlElement>())
				{
					if (element.Name == "PropertyGroup")
					{
						string condition = element.GetAttribute("Condition");
						if (!String.IsNullOrEmpty(condition))
						{
							Match match = Regex.Match(condition, "^\\s*'\\$\\(Configuration\\)\\|\\$\\(Platform\\)'\\s*==\\s*'(.+)\\|(.+)'\\s*$");
							if (match.Success && match.Groups.Count == 3)
							{
								_configurations.Add(match.Groups[1].Value);
								_platforms.Add(match.Groups[2].Value);
							}
							else
							{
								logger.LogWarning("Unable to parse configuration/platform from condition '{InitFilePath}': {Condition}", initFilePath, condition);
							}
						}
					}
				}
			}
			else
			{
				foreach (string c in GetProjectProperty("Configurations").Split(';'))
				{
					_configurations.Add(c);
				}
				bool configurationsFound = _configurations.Count != 0;

				if (!configurationsFound)
				{
					foreach (XmlElement propertyGroup in document.DocumentElement.ChildNodes.OfType<XmlElement>()
						.Where(element => element.Name == "PropertyGroup"))
					{
						XmlNodeList configNodeList = propertyGroup.GetElementsByTagName("Configurations");
						// if this property group does not set configurations we do not care about it
						if (configNodeList.Count == 0)
						{
							continue;
						}

						if (propertyGroup.HasAttribute("Condition"))
						{
							string condition = propertyGroup.GetAttribute("Condition");
							logger.LogWarning("Unable to parse configuration from property group with condition '{InitFilePath}': {Condition}. UBT Requires you to set the configuration without conditionals.", initFilePath, condition);
							continue;
						}
						string[]? parsedConfigurations = configNodeList[0]?.FirstChild?.Value?.Split(';');
						if (parsedConfigurations != null)
						{
							foreach (string c in parsedConfigurations)
							{
								_configurations.Add(c);
							}
						}

						// platforms change meaning quite a bit in .net core but typically you do not specify this and its derived from the build instead
						// for most intents it is just Any CPU from .net framework
						_platforms.Add("AnyCPU");

						configurationsFound = true;
						break;
					}
				}

				// dotnet does not require you to specify configurations or platforms, if you do not debug and release are the defaults
				if (!configurationsFound)
				{
					_configurations.Add("Debug");
					_configurations.Add("Release");
					_platforms.Add("AnyCPU");
				}
			}
		}
		catch (Exception ex)
		{
			logger.LogWarning("Unable to parse {Path}: {Ex}", initFilePath, ex.ToString());
		}
	}

	/// <summary>
	/// Partially clone a VCSharpProjectFile, sharing platforms, configurations and cached project info, but with separate base class properties.
	/// </summary>
	/// <param name="other">The instance to partially clone</param>
	public VCSharpProjectFile(VCSharpProjectFile other)
		: base(other.ProjectFilePath, other.BaseDir, true)
	{
		_platforms = other._platforms;
		_configurations = other._configurations;
		CachedProjectInfo = other.CachedProjectInfo;
	}

	/// <summary>
	/// Extract information from the csproj file based on the supplied configuration
	/// </summary>
	public IDotnetProjectInfo GetProjectInfo(UnrealTargetConfiguration inConfiguration)
	{
		return CachedProjectInfo.GetOrAdd(inConfiguration, ReadProjectInfo);
	}

	/// <summary>
	/// Read information from the csproj file for the supplied configuration
	/// </summary>
	/// <param name="inConfiguration">Configuration to read</param>
	/// <returns>Information about the project</returns>
	IDotnetProjectInfo ReadProjectInfo(UnrealTargetConfiguration inConfiguration)
	{
		Dictionary<string, string> properties = [];
		properties.Add("Platform", "AnyCPU");
		properties.Add("Configuration", inConfiguration.ToString());
		properties.Add("EngineDir", Unreal.EngineDirectory.FullName);
		properties.Add("EnginePath", Unreal.EngineDirectory.FullName);

		return DotnetProjectInfo.Read(ProjectFilePath, properties);
	}

	/// <summary>
	/// Determine if this project is a .NET Core or .NET 5+ project
	/// </summary>
	public bool IsDotnetCoreOrDotnet5Plus()
	{
		IDotnetProjectInfo info = GetProjectInfo(UnrealTargetConfiguration.Debug);
		return info.IsDotnetCoreOrDotnet5Plus();
	}

	/// <summary>
	/// Gets a property from the project
	/// </summary>
	public string GetProjectProperty(string property)
	{
		IDotnetProjectInfo info = GetProjectInfo(UnrealTargetConfiguration.Debug)!;
		info.Properties.TryGetValue(property, out string? value);
		return value ?? String.Empty;
	}

	/// <inheritdoc/>
	public override MSBuildProjectContext? GetMatchingProjectContext(
		VisualStudioPrimarySolutionProjectParams solutionCombination,
		PlatformProjectGeneratorCollection platformProjectGenerators,
		ILogger logger)
	{
		bool preferBuildByDefault = solutionCombination.ProjectTargetType is TargetType.Game or TargetType.Editor;
		return GetMatchingProjectContextForCSharp(preferBuildByDefault, solutionCombination.SolutionConfiguration);
	}

	public MSBuildProjectContext GetMatchingProjectContextForCSharp(
		bool preferBuildByDefault,
		string solutionConfiguration)
	{
		// Find the matching platform name
		string projectPlatformName;
		if (_platforms.Contains("x64"))
		{
			projectPlatformName = "x64";
		}
		else
		{
			projectPlatformName = "Any CPU";
		}

		// Find the matching configuration
		string projectConfigurationName;
		if (_configurations.Contains(solutionConfiguration))
		{
			projectConfigurationName = solutionConfiguration;
		}
		else if (_configurations.Contains("Development"))
		{
			projectConfigurationName = "Development";
		}
		else
		{
			projectConfigurationName = "Release";
		}

		// Figure out whether to build it by default
		bool buildByDefault = ShouldBuildByDefaultForSolutionTargets || preferBuildByDefault;

		// Create the context
		return new MSBuildProjectContext(projectConfigurationName, projectPlatformName) { BuildByDefault = buildByDefault };
	}

	/// <summary>
	/// Basic csproj file support. Generates C# library project with one build config.
	/// </summary>
	/// <param name="inPlatforms">Not used.</param>
	/// <param name="inConfigurations">Not Used.</param>
	/// <param name="platformProjectGenerators">Set of platform project generators</param>
	/// <param name="logger"></param>
	/// <returns>true if the opration was successful, false otherwise</returns>
	public override bool WriteProjectFile(List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
	{
		throw new BuildException("Support for writing C# projects from UnrealBuildTool has been removed.");
	}

	/// <summary>
	/// Platforms that this project supports
	/// </summary>
	private readonly HashSet<string> _platforms = [];

	/// <summary>
	/// Configurations that this project supports
	/// </summary>
	private readonly HashSet<string> _configurations = [];

	/// Cache of parsed info about this project
	protected readonly ConcurrentDictionary<UnrealTargetConfiguration, IDotnetProjectInfo> CachedProjectInfo = [];
}
