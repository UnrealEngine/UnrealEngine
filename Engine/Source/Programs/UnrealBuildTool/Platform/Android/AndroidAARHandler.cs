// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Xml.Linq;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class AndroidAARHandler
	{
		public class AndroidAAREntry
		{
			public string BaseName;
			public string Version;
			public string Filename;
			public List<string> Dependencies;

			public AndroidAAREntry(string inBaseName, string inVersion, string inFilename)
			{
				BaseName = inBaseName;
				Version = inVersion;
				Filename = inFilename;
				Dependencies = [];
			}

			public void AddDependency(string inBaseName)
			{
				Dependencies.Add(inBaseName);  // + "-" + InVersion);  will replace version with latest
			}

			public void ClearDependencies()
			{
				Dependencies.Clear();
			}
		}

		public readonly List<string> Repositories;
		public readonly List<AndroidAAREntry> AARList;
		private readonly List<AndroidAAREntry> _jarList;

		/// <summary>
		/// Handler for AAR and JAR dependency determination and staging
		/// </summary>
		public AndroidAARHandler()
		{
			Repositories = [];
			AARList = [];
			_jarList = [];
		}

		/// <summary>
		/// Add a new respository path to search for AAR and JAR files
		/// </summary>
		/// <param name="repositoryPath">Directory containing the repository</param>
		/// <param name="logger">Logger for output</param>
		public void AddRepository(string repositoryPath, ILogger logger)
		{
			if (Directory.Exists(repositoryPath))
			{
				logger.LogInformation("Added repository: {RepositoryPath}", repositoryPath);
				Repositories!.Add(repositoryPath);
			}
			else
			{
				logger.LogWarning("AddRepository: Directory {RepositoryPath} not found!", repositoryPath);
			}
		}

		/// <summary>
		/// Add new respository paths to search for AAR and JAR files (recursive)
		/// </summary>
		/// <param name="repositoryPath">Root directory containing the repository</param>
		/// <param name="searchPattern">Search pattern to match</param>
		/// <param name="logger">Logger for output</param>
		public void AddRepositories(string repositoryPath, string searchPattern, ILogger logger)
		{
			if (Directory.Exists(repositoryPath))
			{
				List<string> toCheck = [repositoryPath];
				while (toCheck.Count > 0)
				{
					int lastIndex = toCheck.Count - 1;
					string currentDir = toCheck[lastIndex];
					toCheck.RemoveAt(lastIndex);
					foreach (string searchPath in Directory.GetDirectories(currentDir))
					{
						if (searchPath.Contains(searchPattern, StringComparison.Ordinal))
						{
							logger.LogInformation("Added repository: {SearchPath}", searchPath);
							Repositories!.Add(searchPath);
						}
						else
						{
							toCheck.Add(searchPath);
						}
					}
				}
			}
			else
			{
				logger.LogInformation("AddRepositories: Directory {RepositoryPath} not found; ignored", repositoryPath);
			}
		}

		private static string GetElementValue(XElement sourceElement, XName elementName, string defaultValue)
		{
			XElement? element = sourceElement.Element(elementName);
			return (element != null) ? element.Value : defaultValue;
		}

		private string? FindPackageFile(string packageName, string baseName, string version)
		{
			string[] sections = packageName.Split('.');
			string packagePath = Path.Combine(sections);

			foreach (string repository in Repositories!)
			{
				string packageDirectory = Path.Combine(repository, packagePath, baseName, version);

				if (Directory.Exists(packageDirectory))
				{
					return packageDirectory;
				}
			}

			return null;
		}
		private static bool HasAnyVersionCharacters(string inValue)
		{
			for (int index = 0; index < inValue.Length; index++)
			{
				char c = inValue[index];
				if (c == '.' || (c >= '0' && c <= '9'))
				{
					return true;
				}
			}
			return false;
		}

		private static bool HasOnlyVersionCharacters(string inValue)
		{
			for (int index = 0; index < inValue.Length; index++)
			{
				char c = inValue[index];
				if (c != '.' && !(c >= '0' && c <= '9'))
				{
					return false;
				}
			}
			return true;
		}

		private static uint GetVersionValue(string versionString)
		{
			// read up to 4 sections (ie. 20.0.3.5), first section most significant
			// each section assumed to be 0 to 255 range
			uint value = 0;
			try
			{
				string[] sections = versionString.Split(".".ToCharArray());
				value |= (sections.Length > 0) ? (UInt32.Parse(sections[0]) << 24) : 0;
				value |= (sections.Length > 1) ? (UInt32.Parse(sections[1]) << 16) : 0;
				value |= (sections.Length > 2) ? (UInt32.Parse(sections[2]) << 8) : 0;
				value |= (sections.Length > 3) ? UInt32.Parse(sections[3]) : 0;
			}
			catch (Exception)
			{
				// ignore poorly formed version
			}
			return value;
		}

		// clean up the version (Maven version info here: https://docs.oracle.com/middleware/1212/core/MAVEN/maven_version.htm)
		// only going to handle a few cases, not proper ranges (keeps the rightmost valid version which should be highest)
		// will still return something but will include an error in log, but don't want to throw an exception
		private static string CleanupVersion(string filename, string inVersion, ILogger logger)
		{
			string workVersion = inVersion;

			// if has commas, keep the rightmost part with actual numbers
			if (workVersion.Contains(',', StringComparison.Ordinal))
			{
				string[] commaParts = workVersion.Split(',');
				workVersion = "";
				for (int index = commaParts.Length - 1; index >= 0; index--)
				{
					if (HasAnyVersionCharacters(commaParts[index]))
					{
						workVersion = commaParts[index];
						break;
					}
				}
			}

			// if not left with a possibly valid number, stop
			if (!HasAnyVersionCharacters(workVersion))
			{
				logger.LogError("AAR Dependency file {Filename} version unknown! {InVersion}", filename, inVersion);
				return inVersion;
			}

			// just remove any parens or brackets left
			workVersion = workVersion
				.Replace("(", "", StringComparison.Ordinal)
				.Replace(")", "", StringComparison.Ordinal)
				.Replace("[", "", StringComparison.Ordinal)
				.Replace("]", "", StringComparison.Ordinal);

			// just return it if now looks value
			if (HasOnlyVersionCharacters(workVersion))
			{
				return workVersion;
			}

			// give an error, not likely going to work, though
			logger.LogError("AAR Dependency file {Filename} version unknown! {InVersion}", filename, inVersion);
			return inVersion;
		}

		/// <summary>
		/// Adds a new required JAR file and resolves dependencies
		/// </summary>
		/// <param name="packageName">Name of the package the JAR belongs to in repository</param>
		/// <param name="baseName">Directory in repository containing the JAR</param>
		/// <param name="version">Version of the AAR to use</param>
		/// <param name="logger">Logger instance</param>
		public void AddNewJAR(string packageName, string baseName, string version, ILogger logger)
		{
			string? basePath = FindPackageFile(packageName, baseName, version);
			if (basePath == null)
			{
				logger.LogError("AAR: Unable to find package {Package}!", packageName + "/" + baseName);
				return;
			}
			string baseFilename = Path.Combine(basePath, baseName + "-" + version);

			// Check if already added
			uint newVersionValue = GetVersionValue(version);
			for (int jarIndex = 0; jarIndex < _jarList!.Count; jarIndex++)
			{
				if (_jarList[jarIndex].BaseName == baseName)
				{
					// Is it the same version or older?  ignore if so
					uint entryVersionValue = GetVersionValue(_jarList[jarIndex].Version);
					if (newVersionValue <= entryVersionValue)
					{
						return;
					}

					logger.LogInformation("AAR: {BaseName}: {Version1} newer than {Version2}", _jarList[jarIndex].BaseName, version, _jarList[jarIndex].Version);

					// This is a newer version; remove old one
					_jarList.RemoveAt(jarIndex);
					break;
				}
			}

			//Logger.LogInformation("JAR: {BaseName}", BaseName);
			AndroidAAREntry aarEntry = new(baseName, version, baseFilename);
			_jarList.Add(aarEntry);

			// Check for dependencies
			XDocument dependsXML;
			string dependencyFilename = baseFilename + ".pom";
			if (File.Exists(dependencyFilename))
			{
				try
				{
					dependsXML = XDocument.Load(dependencyFilename);
				}
				catch (Exception e)
				{
					logger.LogError("AAR Dependency file {File} parsing error! {Ex}", dependencyFilename, e);
					return;
				}
			}
			else
			{
				logger.LogError("AAR: Dependency file {DependencyFilename} missing!", dependencyFilename);
				return;
			}

			string nameSpace = dependsXML.Root!.Name.NamespaceName;
			XName dependencyName = XName.Get("dependency", nameSpace);
			XName groupIdName = XName.Get("groupId", nameSpace);
			XName artifactIdName = XName.Get("artifactId", nameSpace);
			XName versionName = XName.Get("version", nameSpace);
			XName scopeName = XName.Get("scope", nameSpace);
			XName typeName = XName.Get("type", nameSpace);

			foreach (XElement dependNode in dependsXML.Descendants(dependencyName))
			{
				string depGroupId = GetElementValue(dependNode, groupIdName, "");
				string depArtifactId = GetElementValue(dependNode, artifactIdName, "");
				string depVersion = CleanupVersion(dependencyFilename + "." + depGroupId + "." + depArtifactId, GetElementValue(dependNode, versionName, ""), logger);
				string depScope = GetElementValue(dependNode, scopeName, "compile");
				string depType = GetElementValue(dependNode, typeName, "jar");

				//Logger.LogInformation("Dependency: {DepGroupId} {DepArtifactId} {DepVersion} {DepScope} {DepType}", DepGroupId, DepArtifactId, DepVersion, DepScope, DepType);

				// ignore test scope
				if (depScope == "test")
				{
					continue;
				}

				if (depType == "aar")
				{
					AddNewAAR(depGroupId, depArtifactId, depVersion, logger);
				}
				else if (depType == "jar")
				{
					AddNewJAR(depGroupId, depArtifactId, depVersion, logger);
				}
			}
		}

		/// <summary>
		/// Adds a new required AAR file and resolves dependencies
		/// </summary>
		/// <param name="packageName">Name of the package the AAR belongs to in repository</param>
		/// <param name="baseName">Directory in repository containing the AAR</param>
		/// <param name="version">Version of the AAR to use</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="handleDependencies">Optionally process POM file for dependencies (default)</param>
		public void AddNewAAR(string packageName, string baseName, string version, ILogger logger, bool handleDependencies = true)
		{
			if (!handleDependencies)
			{
				AndroidAAREntry newAAREntry = new(baseName, version, packageName);
				AARList!.Add(newAAREntry);
				return;
			}

			string? basePath = FindPackageFile(packageName, baseName, version);
			if (basePath == null)
			{
				logger.LogError("AAR: Unable to find package {Package}!", packageName + "/" + baseName);
				return;
			}
			string baseFilename = Path.Combine(basePath, baseName + "-" + version);

			// Check if already added
			uint newVersionValue = GetVersionValue(version);
			for (int aarIndex = 0; aarIndex < AARList!.Count; aarIndex++)
			{
				if (AARList[aarIndex].BaseName == baseName)
				{
					// Is it the same version or older?  ignore if so
					uint entryVersionValue = GetVersionValue(AARList[aarIndex].Version);
					if (newVersionValue <= entryVersionValue)
					{
						return;
					}

					logger.LogInformation("AAR: {BaseName}: {Version1} newer than {Version2}", AARList[aarIndex].BaseName, version, AARList[aarIndex].Version);

					// This is a newer version; remove old one
					// @TODO: be smarter about dependency cleanup (newer AAR might not need older dependencies)
					AARList.RemoveAt(aarIndex);
					break;
				}
			}

			//Logger.LogInformation("AAR: {BaseName}", BaseName);
			AndroidAAREntry aarEntry = new(baseName, version, baseFilename);
			AARList.Add(aarEntry);

			if (!handleDependencies)
			{
				return;
			}

			// Check for dependencies
			XDocument dependsXML;
			string dependencyFilename = baseFilename + ".pom";
			if (File.Exists(dependencyFilename))
			{
				try
				{
					dependsXML = XDocument.Load(dependencyFilename);
				}
				catch (Exception e)
				{
					logger.LogError("AAR Dependency file {File} parsing error! {Ex}", dependencyFilename, e);
					return;
				}
			}
			else
			{
				logger.LogError("AAR: Dependency file {DependencyFilename} missing!", dependencyFilename);
				return;
			}

			string nameSpace = dependsXML.Root!.Name.NamespaceName;
			XName dependencyName = XName.Get("dependency", nameSpace);
			XName groupIdName = XName.Get("groupId", nameSpace);
			XName artifactIdName = XName.Get("artifactId", nameSpace);
			XName versionName = XName.Get("version", nameSpace);
			XName scopeName = XName.Get("scope", nameSpace);
			XName typeName = XName.Get("type", nameSpace);

			foreach (XElement dependNode in dependsXML.Descendants(dependencyName))
			{
				string depGroupId = GetElementValue(dependNode, groupIdName, "");
				string depArtifactId = GetElementValue(dependNode, artifactIdName, "");
				string depVersion = CleanupVersion(dependencyFilename + "." + depGroupId + "." + depArtifactId, GetElementValue(dependNode, versionName, ""), logger);
				string depScope = GetElementValue(dependNode, scopeName, "compile");
				string depType = GetElementValue(dependNode, typeName, "jar");

				//Logger.LogInformation("Dependency: {DepGroupId} {DepArtifactId} {DepVersion} {DepScope} {DepType}", DepGroupId, DepArtifactId, DepVersion, DepScope, DepType);

				// ignore test scope
				if (depScope == "test")
				{
					continue;
				}

				if (depType == "aar")
				{
					// Add dependency
					aarEntry.AddDependency(depArtifactId);

					AddNewAAR(depGroupId, depArtifactId, depVersion, logger);
				}
				else
				if (depType == "jar")
				{
					AddNewJAR(depGroupId, depArtifactId, depVersion, logger);
				}
			}
		}
	}
}
