// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using Microsoft.Build.Construction;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Stores all the registered platform project generators
	/// </summary>
	class PlatformProjectGeneratorCollection
	{
		readonly Dictionary<UnrealTargetPlatform, PlatformProjectGenerator> _projectGeneratorDictionary = [];

		/// <summary>
		/// Returns the list of platforms that have been registered in this collection
		/// </summary>
		/// <returns>Registered platforms</returns>
		public List<UnrealTargetPlatform> GetRegisteredPlatforms()
		{
			return [.. _projectGeneratorDictionary.Keys];
		}

		/// <summary>
		/// Register the given platforms UEPlatformProjectGenerator instance
		/// </summary>
		/// <param name="inPlatform">  The UnrealTargetPlatform to register with</param>
		/// <param name="inProjectGenerator">The UEPlatformProjectGenerator instance to use for the InPlatform</param>
		/// <param name="logger">Logger for output</param>
		public void RegisterPlatformProjectGenerator(UnrealTargetPlatform inPlatform, PlatformProjectGenerator inProjectGenerator, ILogger logger)
		{
			// Make sure the build platform is legal
			if (UEBuildPlatform.TryGetBuildPlatform(inPlatform, out _))
			{
				if (_projectGeneratorDictionary.ContainsKey(inPlatform) == true)
				{
					logger.LogInformation("RegisterPlatformProjectGenerator Warning: Registering project generator {Generator} for {Platform} when it is already set to {ExistingGenerator}",
						inProjectGenerator.ToString(), inPlatform.ToString(), _projectGeneratorDictionary[inPlatform].ToString());
					_projectGeneratorDictionary[inPlatform] = inProjectGenerator;
				}
				else
				{
					_projectGeneratorDictionary.Add(inPlatform, inProjectGenerator);
				}
			}
			else
			{
				logger.LogDebug("Skipping project file generator registration for {Platform} due to no valid BuildPlatform.", inPlatform.ToString());
			}
		}

		/// <summary>
		/// Retrieve the UEPlatformProjectGenerator instance for the given TargetPlatform
		/// </summary>
		/// <param name="inPlatform">    The UnrealTargetPlatform being built</param>
		/// <param name="inAllowFailure">   If true, do not throw an exception and return null</param>
		/// <returns>UEPlatformProjectGenerator The instance of the project generator</returns>
		public PlatformProjectGenerator? GetPlatformProjectGenerator(UnrealTargetPlatform inPlatform, bool inAllowFailure = false)
		{
			if (_projectGeneratorDictionary.ContainsKey(inPlatform) == true)
			{
				return _projectGeneratorDictionary[inPlatform];
			}
			if (inAllowFailure == true)
			{
				return null;
			}
			throw new BuildException("GetPlatformProjectGenerator: No PlatformProjectGenerator found for {Platform}", inPlatform.ToString());
		}

		/// <summary>
		/// Allow various platform project generators to generate stub projects if required
		/// </summary>
		/// <param name="inGenerator"></param>
		/// <param name="inTargetName"></param>
		/// <param name="inTargetFilepath"></param>
		/// <param name="inTargetRules"></param>
		/// <param name="inPlatforms"></param>
		/// <param name="inConfigurations"></param>
		/// <returns></returns>
		public bool GenerateGameProjectStubs(ProjectFileGenerator inGenerator, string inTargetName, string inTargetFilepath, TargetRules inTargetRules,
			List<UnrealTargetPlatform> inPlatforms, List<UnrealTargetConfiguration> inConfigurations)
		{
			foreach (KeyValuePair<UnrealTargetPlatform, PlatformProjectGenerator> entry in _projectGeneratorDictionary)
			{
				PlatformProjectGenerator projGen = entry.Value;
				projGen.GenerateGameProjectStub(inGenerator, inTargetName, inTargetFilepath, inTargetRules, inPlatforms, inConfigurations);
			}
			return true;
		}

		/// <summary>
		/// Allow various platform project generators to generate any special project properties if required
		/// </summary>
		/// <param name="inPlatform"></param>
		/// <param name="configuration"></param>
		/// <param name="targetType"></param>
		/// <param name="vcProjectFileContent"></param>
		/// <param name="rootDirectory"></param>
		/// <param name="targetFilePath"></param>
		/// <returns></returns>
		public bool GenerateGamePlatformSpecificProperties(UnrealTargetPlatform inPlatform, UnrealTargetConfiguration configuration, TargetType targetType, StringBuilder vcProjectFileContent, DirectoryReference rootDirectory, FileReference targetFilePath)
		{
			if (_projectGeneratorDictionary.ContainsKey(inPlatform) == true)
			{
				_projectGeneratorDictionary[inPlatform].GenerateGameProperties(configuration, vcProjectFileContent, targetType, rootDirectory, targetFilePath);
			}
			return true;
		}

		/// <summary>
		/// Appends the special project properties of the platform project generator of a platform, if it has one, to a property group
		/// </summary>
		/// <param name="inPlatform">The UnrealTargetPlatform being built</param>
		/// <param name="configuration">The UnrealTargetConfiguration being built</param>
		/// <param name="targetType">The type of target (game or program)</param>
		/// <param name="rootDirectory">The root directory of the target</param>
		/// <param name="targetFilePath">Path to the .target.cs file</param>
		/// <param name="propertyGroup">The property group of the configuration</param>
		public void AppendGamePlatformSpecificProperties(UnrealTargetPlatform inPlatform, UnrealTargetConfiguration configuration, TargetType targetType, DirectoryReference rootDirectory, FileReference targetFilePath, ProjectPropertyGroupElement propertyGroup)
		{
			if (_projectGeneratorDictionary.TryGetValue(inPlatform, out PlatformProjectGenerator? generator))
			{
				generator.AppendGameProperties(inPlatform, configuration, targetType, rootDirectory, targetFilePath, propertyGroup);
			}
		}

		public bool PlatformRequiresVSUserFileGeneration(List<UnrealTargetPlatform> inPlatforms)
		{
			bool requiresVSUserFileGeneration = false;
			foreach (KeyValuePair<UnrealTargetPlatform, PlatformProjectGenerator> entry in _projectGeneratorDictionary)
			{
				if (inPlatforms.Contains(entry.Key))
				{
					PlatformProjectGenerator projGen = entry.Value;
					requiresVSUserFileGeneration |= projGen.RequiresVSUserFileGeneration();
				}
			}
			return requiresVSUserFileGeneration;
		}
	}
}
