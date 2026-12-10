// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Represents a Mac/IOS framework
	/// </summary>
	class UEBuildFramework
	{
		/// <summary>
		/// The name of this framework
		/// </summary>
		public readonly string Name;

		/// <summary>
		/// Path to a zip file containing the framework. May be null.
		/// </summary>
		public readonly FileReference? ZipFile;

		/// <summary>
		/// Path where the zip should be extracted. May be null.
		/// </summary>
		public readonly DirectoryReference? ZipOutputDirectory;

		/// <summary>
		/// Base path to the framework on disk.
		/// </summary>
		readonly DirectoryReference? _frameworkDirectory;

		/// <summary>
		/// 
		/// </summary>
		public readonly string? CopyBundledAssets;

		/// <summary>
		/// Link the framework libraries into the executable
		/// </summary>
		public readonly bool LinkFramework = true;

		/// <summary>
		/// Copy the framework to the target's Framework directory
		/// </summary>
		public readonly bool CopyFramework = false;

		/// <summary>
		/// For a framework whose directory on disk depends on the build configuration, that directory for each configuration, as
		/// declared by the module. Empty when the directory is the same for every configuration.
		/// </summary>
		public readonly IReadOnlyDictionary<UnrealTargetConfiguration, DirectoryReference> ConfigurationDirectories = new Dictionary<UnrealTargetConfiguration, DirectoryReference>();

		/// <summary>
		/// File created after the framework has been extracted. Used to add dependencies into the action graph, used by Xcode as well
		/// </summary>
		public FileItem? ExtractedTokenFile => ZipOutputDirectory == null ? null : FileItem.GetItemByFileReference(new FileReference(ZipOutputDirectory!.FullName + ".extracted"));
		/// <summary>
		/// For legacy xcode projects, we unzip in UBT (isntead of xcode), so we track if we've made an action for this framework yet (if two
		/// modules use the same framework, we only want to unzip it once. Other than time waste, there could be conflicts
		/// </summary>
		public bool HasMadeUnzipAction;

		/// <summary>
		/// List of variants contained in this XCFramework. Only non null for XCFrameworks
		/// </summary>
		readonly List<XCFrameworkVariantEntry>? _xcFrameworkVariants;

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="name">The framework name</param>
		/// <param name="copyBundledAssets"></param>
		public UEBuildFramework(string name, string? copyBundledAssets = null)
		{
			Name = name;
			CopyBundledAssets = copyBundledAssets;
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="name">The framework name</param>
		/// <param name="zipFile">Path to the zip file for this framework/xcframework</param>
		/// <param name="outputDirectory">Path for the extracted zip file</param>
		/// <param name="copyBundledAssets"></param>
		/// <param name="linkFramework">Link the framework into the executable</param>
		/// <param name="copyFramework">Copy the framework to the target's Framework directory</param>
		/// <param name="logger">Logger for diagnostic output</param>
		public UEBuildFramework(string name, FileReference? zipFile, DirectoryReference outputDirectory, string? copyBundledAssets, bool linkFramework, bool copyFramework, ILogger logger)
		{
			Name = name;
			ZipFile = zipFile;
			ZipOutputDirectory = outputDirectory;
			_frameworkDirectory = outputDirectory;
			CopyBundledAssets = copyBundledAssets;
			CopyFramework = copyFramework;
			LinkFramework = linkFramework;
			if (ZipFile != null && ZipFile.FullName.EndsWith(".xcframework.zip", System.StringComparison.Ordinal))
			{
				_xcFrameworkVariants = LoadXCFrameworkVariantsFromZipFile(logger);
			}
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="name">The framework name</param>
		/// <param name="frameworkDirectory">Path for the framework/xcframework on disk</param>
		/// <param name="copyBundledAssets"></param>
		/// <param name="linkFramework">Link the framework into the executable</param>
		/// <param name="copyFramework">Copy the framework to the target's Framework directory</param>
		/// <param name="logger">Logger for diagnostic output</param>
		/// <param name="configurationDirectories">FrameworkDirectory for each configuration, when it varies by configuration</param>
		public UEBuildFramework(string name, DirectoryReference frameworkDirectory, string? copyBundledAssets, bool linkFramework, bool copyFramework, ILogger logger, IReadOnlyDictionary<UnrealTargetConfiguration, DirectoryReference>? configurationDirectories = null)
		{
			Name = name;
			_frameworkDirectory = frameworkDirectory;
			CopyBundledAssets = copyBundledAssets;
			CopyFramework = copyFramework;
			LinkFramework = linkFramework;
			if (configurationDirectories != null)
			{
				ConfigurationDirectories = configurationDirectories;
			}
			if (_frameworkDirectory.FullName.EndsWith(".xcframework", System.StringComparison.Ordinal))
			{
				_xcFrameworkVariants = LoadXCFrameworkVariants(logger);
			}
		}

		/// <summary>
		/// Gets the framework directory for given build settings
		/// </summary>
		/// <param name="platform"></param>
		/// <param name="architecture"></param>
		/// <param name="logger">Logger for diagnostic output</param>
		public DirectoryReference? GetFrameworkDirectory(UnrealTargetPlatform? platform, UnrealArch? architecture, ILogger logger)
		{
			if (_xcFrameworkVariants != null && platform != null && architecture != null)
			{
				XCFrameworkVariantEntry? frameworkVariant = _xcFrameworkVariants.Find(x => x.Matches(platform.Value, architecture.Value));
				if (frameworkVariant != null)
				{
					return DirectoryReference.Combine(_frameworkDirectory!, frameworkVariant.LibraryIdentifier);
				}
				logger.LogWarning("Variant for platform \"{Platform}\" with architecture {Architecture} not found in XCFramework {Name}.", platform.ToString(), architecture, Name);
			}
			return _frameworkDirectory;
		}

		/// <summary>
		/// Loads XCFramework variants description from Info.plist file inside XCFramework structure 
		/// <param name="logger">Logger for diagnostic output</param>
		/// </summary>
		List<XCFrameworkVariantEntry>? LoadXCFrameworkVariants(ILogger logger)
		{
			XmlDocument plistDoc = new();
			plistDoc.Load(FileReference.Combine(_frameworkDirectory!, "Info.plist").FullName);
			return LoadXCFrameworkVariants(plistDoc, logger);
		}

		/// <summary>
		/// Loads XCFramework variants description from Info.plist file inside the zipped XCFramework structure 
		/// <param name="logger">Logger for diagnostic output</param>
		/// </summary>
		List<XCFrameworkVariantEntry>? LoadXCFrameworkVariantsFromZipFile(ILogger logger)
		{
			using (ZipArchive archive =  System.IO.Compression.ZipFile.OpenRead(ZipFile!.FullName))
			{
				ZipArchiveEntry? entry  = archive.GetEntry($"{Name}.xcframework/Info.plist");
				if (entry == null)
				{
					logger.LogError("Failed find Info.plist in XCFramework {Name}", Name);
					return null;
				}
				else
				{
					Stream infoPlist = entry.Open();
					XmlDocument plistDoc = new();
					plistDoc.Load(infoPlist);
					return LoadXCFrameworkVariants(plistDoc, logger);
				}				
			}
		}

		/// <summary>
		/// Loads XCFramework variants description from Info.plist inside XCFramework structure loaded in a XmlDocument 
		/// <param name="plistDoc">XmlDocument containing Info.plist that defines the xcframework settings</param>
		/// <param name="logger">Logger for diagnostic output</param>
		/// </summary>
		List<XCFrameworkVariantEntry>? LoadXCFrameworkVariants(XmlDocument plistDoc, ILogger logger)
		{
			// Check the plist type
			XmlNode? cfBundlePackageType = plistDoc.SelectSingleNode("/plist/dict[key='CFBundlePackageType']/string[1]");
			if (cfBundlePackageType == null || cfBundlePackageType.NodeType != XmlNodeType.Element || cfBundlePackageType.InnerText != "XFWK")
			{
				logger.LogWarning("CFBundlePackageType is not set to XFWK in Info.plist for XCFramework {Name}", Name);
				return null;
			}

			// Load Framework variants data from dictionary nodes
			XmlNodeList? frameworkVariantDicts = plistDoc.SelectNodes("/plist/dict[key='AvailableLibraries']/array/dict");
			if (frameworkVariantDicts == null)
			{
				logger.LogWarning("Invalid Info.plist file for XCFramework {Name}. It will be used as a regular Framework", Name);
				return null;
			}

			List<XCFrameworkVariantEntry> variants = [];
			foreach (XmlNode variantDict in frameworkVariantDicts)
			{
				XCFrameworkVariantEntry? variant = XCFrameworkVariantEntry.Parse(variantDict, logger);
				if (variant == null)
				{
					logger.LogWarning("Failed to load variant from Info.plist file for XCFramework {Name}", Name);
				}
				else
				{
					logger.LogTrace("Found {LibraryIdentifier} variant in XCFramework {Name}", variant.LibraryIdentifier, Name);
					variants.Add(variant);
				}
			}
			return variants;
		}

		/// <summary>
		/// Represents a XCFramework variant description
		/// </summary>		
		private class XCFrameworkVariantEntry
		{
			/// <summary>
			/// Identifier of this framework variant. Is in the form platform-architectures-platformvariant.
			/// Some examples would be ios-arm64, ios-arm64_x86_64-simulator
			/// It also represents the relative path inside the XCFramefork where the Framework for this variant resides
			/// </summary>
			public readonly string LibraryIdentifier;

			/// <summary>
			/// Relative path where framework lives after applying LibraryIdentifier path
			/// </summary>
			public readonly string LibraryPath;

			/// <summary>
			/// List of supported architectures for this Framework variants
			/// </summary>
			public readonly List<string> SupportedArchitectures;

			/// <summary>
			/// Platform this Framework variant is intended for. Possible values are ios, macos, watchos, tvos
			/// </summary>
			public readonly string SupportedPlatform;

			/// <summary>
			/// Platform variant for this Framework variant. It can be empty or any other value representing a platform variane, like maccatalyst or simulator 
			/// </summary>
			public readonly string? SupportedPlatformVariant;

			/// <summary>
			/// Constructor
			/// </summary>
			/// <param name="libraryIdentifier"></param>
			/// <param name="libraryPath"></param>
			/// <param name="supportedArchitectures"></param>
			/// <param name="supportedPlatform"></param>
			/// <param name="supportedPlatformVariant"></param>
			XCFrameworkVariantEntry(string libraryIdentifier, string libraryPath, List<string> supportedArchitectures, string supportedPlatform, string? supportedPlatformVariant)
			{
				LibraryIdentifier = libraryIdentifier;
				LibraryPath = libraryPath;
				SupportedArchitectures = supportedArchitectures;
				SupportedPlatform = supportedPlatform;
				SupportedPlatformVariant = supportedPlatformVariant;
			}

			/// <summary>
			/// Returns wether this variant is a match for given platform and architecture 
			/// </summary>
			/// <param name="platform"></param>
			/// <param name="architecture"></param>
			public bool Matches(UnrealTargetPlatform platform, UnrealArch architecture)
			{
				if ((platform == UnrealTargetPlatform.IOS && SupportedPlatform == "ios") ||
				   (platform == UnrealTargetPlatform.Mac && SupportedPlatform == "macos") ||
				   (platform == UnrealTargetPlatform.TVOS && SupportedPlatform == "tvos"))
				{
					if (architecture == UnrealArch.IOSSimulator || architecture == UnrealArch.TVOSSimulator)
					{
						// When using -simulator we don't have the actual architecture. Assume arm64 as other parts of UBT already are doing
						return (SupportedPlatformVariant == "simulator") && SupportedArchitectures.Contains("arm64");
					}
					else
					{
						return (SupportedPlatformVariant == null) && SupportedArchitectures.Contains(architecture.AppleName);
					}
				}
				return false;
			}

			/// <summary>
			/// Creates a XCFrameworkVariantEntry by parsing the content from the XCFramework Info.plist file  
			/// </summary>
			/// <param name="dictNode">XmlNode loaded form Info.plist containing the representation of a &lt;dict&gt; that contains the variant description</param>
			/// <param name="logger">Logger for diagnostic output</param>
			public static XCFrameworkVariantEntry? Parse(XmlNode dictNode, ILogger logger)
			{
				// Entries from a <dict> in a plist file always contains a <key> node and a value node
				if ((dictNode.ChildNodes.Count % 2) != 0)
				{
					logger.LogDebug("Invalid dict in Info.plist file for XCFramework");
					return null;
				}

				string? libraryIdentifier = null;
				string? libraryPath = null;
				List<string>? supportedArchitectures = null;
				string? supportedPlatform = null;
				string? supportedPlatformVariant = null;

				for (int i = 0; i < dictNode.ChildNodes.Count; i += 2)
				{
					XmlNode? key = dictNode.ChildNodes[i];
					XmlNode? value = dictNode.ChildNodes[i + 1];

					if (value != null && key != null && key.Name == "key")
					{
						switch (key.InnerText)
						{
							case "LibraryIdentifier":
								libraryIdentifier = ParseString(value, logger);
								break;
							case "LibraryPath":
								libraryPath = ParseString(value, logger);
								break;
							case "SupportedPlatform":
								supportedPlatform = ParseString(value, logger);
								break;
							case "SupportedPlatformVariant":
								supportedPlatformVariant = ParseString(value, logger);
								break;
							case "SupportedArchitectures":
								supportedArchitectures = ParseListOfStrings(value, logger);
								break;
							default:
								break;
						}
					}
				}

				// All fields but SupportedPlatformVariant are allowed to be present in the framework variant descriprion
				if (libraryIdentifier == null || libraryPath == null || supportedArchitectures == null || supportedPlatform == null)
				{
					logger.LogDebug("Missing data in Info.plist file for XCFramework");
					return null;
				}
				return new XCFrameworkVariantEntry(libraryIdentifier, libraryPath, supportedArchitectures, supportedPlatform, supportedPlatformVariant);
			}

			/// <summary>
			/// Parses the content from a string value node in a plist file
			/// </summary>
			/// <param name="valueNode">XmlNode we expect to contain a &lt;string&gt; value</param>			
			/// <param name="logger">Logger for diagnostic output</param>
			static string? ParseString(XmlNode valueNode, ILogger logger)
			{
				if (valueNode.Name != "string")
				{
					logger.LogDebug("Unexpected tag \"{Tag}\" while expecting \"string\" in Info.plist file for XCFramework", valueNode.Name);
					return null;
				}
				return valueNode.InnerText;
			}

			/// <summary>
			/// Parses the content from an array value node in a plist file that has several string entries
			/// </summary>
			/// <param name="valueNode">XmlNode we expect to contain a &lt;array&gt; value with several &lt;string&gt; entries</param>			
			/// <param name="logger">Logger for diagnostic output</param>
			static List<string>? ParseListOfStrings(XmlNode valueNode, ILogger logger)
			{
				if (valueNode.Name != "array")
				{
					logger.LogDebug("Unexpected tag \"{Name}\" while expecting \"array\" in Info.plist file for XCFramework", valueNode.Name);
					return null;
				}

				List<string> listOfStrings = [];
				foreach (XmlNode childNode in valueNode.ChildNodes)
				{
					string? parsedString = ParseString(childNode, logger);
					if (parsedString != null)
					{
						listOfStrings.Add(parsedString);
					}
				}
				return listOfStrings;
			}
		}
	}
}
