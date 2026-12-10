// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

#pragma warning disable IDE1006, SA1305 // Rules classes are used by Build.cs and Target.cs files, so their names can't change

namespace UnrealBuildTool
{
	/// <summary>
	/// ModuleRules extension for low level tests.
	/// </summary>
	public class TestModuleRules : ModuleRules
	{
		private static readonly XNamespace s_buildGraphNamespace = XNamespace.Get("http://www.epicgames.com/BuildGraph");
		private static readonly XNamespace s_schemaInstance = XNamespace.Get("http://www.w3.org/2001/XMLSchema-instance");
		private static readonly XNamespace s_schemaLocation = XNamespace.Get("http://www.epicgames.com/BuildGraph ../../Build/Graph/Schema.xsd");
		private static readonly List<string> s_restrictedFoldersNonPlatform =
		[
			RestrictedFolder.LimitedAccess.ToString(),
			RestrictedFolder.NotForLicensees.ToString(),
			RestrictedFolder.NoRedist.ToString(),
			RestrictedFolder.EpicInternal.ToString(),
			RestrictedFolder.CarefullyRedist.ToString()
		];

		/// <summary>
		/// Check if running in test mode.
		/// </summary>
		[SuppressMessage("Usage", "CA2211:Non-constant fields should not be visible", Justification = "Rules API used by Build.cs and Target.cs files")]
		public static bool InTestMode = Environment.GetCommandLineArgs().Contains("-Mode=Test", StringComparer.OrdinalIgnoreCase);

		/// <summary>
		/// Associated tested module of this test module.
		/// </summary>
		public ModuleRules? TestedModule { get; private set; }

		/// <summary>
		/// Test metadata, used with BuildGraph only.
		/// </summary>
		[SuppressMessage("Usage", "CA2211:Non-constant fields should not be visible", Justification = "Rules API assigned by Build.cs files and read by TestMode through reflection")]
		protected static Metadata TestMetadata = new();

#pragma warning disable CA2227 // Collection properties should be read only - preserve user-facing API
		/// <summary>
		/// Additional directories to be included for compilation for implicit tests.
		/// </summary>
		public List<DirectoryReference> ImplicitAdditionalDirectories { get; set; } = [];
#pragma warning restore CA2227

		/// <summary>
		/// Constructs a TestModuleRules object as its own test module.
		/// </summary>
		/// <param name="Target"></param>
		public TestModuleRules(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupCommonProperties(Target);
		}

		/// <summary>
		/// Constructs a TestModuleRules object as its own test module with a pre-defined module set.
		/// </summary>
		/// <param name="TestedModule">The launch module rules of the test executable</param>
		/// <param name="SelectedModuleNames">The list of module names to construct the test module from</param>
		public TestModuleRules(ModuleRules TestedModule, List<string> SelectedModuleNames) : base(TestedModule.Target)
		{
			this.TestedModule = TestedModule;

			Name = TestedModule.Name + "Tests";
			if (!String.IsNullOrEmpty(TestedModule.ShortName))
			{
				ShortName = TestedModule.ShortName + "Tests";
			}

			File = TestedModule.File;
			Directory = DirectoryReference.Combine(TestedModule.Directory, "Tests");

			Context = TestedModule.Context;

			_directoriesForModuleSubClasses = new Dictionary<Type, DirectoryReference>
			{
				{ typeof(TestModuleRules), Directory }
			};

			PrivateDependencyModuleNames.AddRange(SelectedModuleNames);

			SetupCommonProperties(Target);
		}

		/// <summary>
		/// Constructs a TestModuleRules object as its own test module.
		/// Sets common properties if using Catch2.
		/// </summary>
		public TestModuleRules(ReadOnlyTargetRules Target, bool InUsesCatch2) : base(Target)
		{
			if (InUsesCatch2)
			{
				SetupCommonProperties(Target);
			}
		}

		/// <summary>
		/// Constructs a TestModuleRules object with an associated tested module.
		/// </summary>
		public TestModuleRules(ModuleRules TestedModule) : base(TestedModule.Target)
		{
			this.TestedModule = TestedModule;

			Name = TestedModule.Name + "Tests";
			if (!String.IsNullOrEmpty(TestedModule.ShortName))
			{
				ShortName = TestedModule.ShortName + "Tests";
			}

			File = TestedModule.File;
			Directory = DirectoryReference.Combine(TestedModule.Directory, "Tests");

			Context = TestedModule.Context;

			PrivateDependencyModuleNames.AddRange(TestedModule.PrivateDependencyModuleNames);
			PublicDependencyModuleNames.AddRange(TestedModule.PublicDependencyModuleNames);

			PrivateIncludePathModuleNames.AddRange(TestedModule.PrivateIncludePathModuleNames);
			PublicIncludePathModuleNames.AddRange(TestedModule.PublicIncludePathModuleNames);

			PublicIncludePaths.AddRange(TestedModule.PublicIncludePaths);
			PrivateIncludePaths.AddRange(TestedModule.PrivateIncludePaths);

			_directoriesForModuleSubClasses = new Dictionary<Type, DirectoryReference>
			{
				{ typeof(TestModuleRules), Directory }
			};

			// Tests can refer to tested module's Public and Private paths
			string modulePublicDir = Path.Combine(TestedModule.ModuleDirectory, "Public");
			if (System.IO.Directory.Exists(modulePublicDir))
			{
				PublicIncludePaths.Add(modulePublicDir);
			}

			string modulePrivateDir = Path.Combine(TestedModule.ModuleDirectory, "Private");
			if (System.IO.Directory.Exists(modulePrivateDir))
			{
				PrivateIncludePaths.Add(modulePrivateDir);
			}

			string moduleTestsDir = Path.Combine(TestedModule.ModuleDirectory, "Tests");
			if (System.IO.Directory.Exists(moduleTestsDir))
			{
				PrivateIncludePaths.Add(moduleTestsDir);
			}

			// The tests of a module tests target link the tested module instead of compiling it in, and get their main from the runner
			if (Target.InnerTestTargetRules?.ModuleTestsTarget == true)
			{
				PrivateDependencyModuleNames.Add(TestedModule.Name);
				ConditionalAddModuleDirectory(DirectoryReference.Combine(Unreal.EngineSourceDirectory, "Developer", "LowLevelTestsMain"));
			}

			TestedModule.PrepareModuleForImplicitTests(this);
			foreach (DirectoryReference additionalDir in ImplicitAdditionalDirectories)
			{
				ConditionalAddModuleDirectory(additionalDir);
			}

			SetupCommonProperties(Target);
		}

		private void SetupCommonProperties(ReadOnlyTargetRules target)
		{
			bIsTestModuleOverride = true;

			PCHUsage = PCHUsageMode.NoPCHs;
			PrecompileForTargets = PrecompileTargetsType.None;

			if (target.Configuration == UnrealTargetConfiguration.Debug && target.Platform == UnrealTargetPlatform.Linux)
			{
				OptimizeCode = CodeOptimization.Never;
			}

			bAllowConfidentialPlatformDefines = true;
			bLegalToDistributeObjectCode = true;

			// Required false for catch.hpp
			bUseUnity = false;

			// Disable exception handling so that tests can assert for exceptions
			bEnableObjCExceptions = false;
			bEnableExceptions = false;

			SetResourcesFolder("Resources");

			if (!PublicDependencyModuleNames.Contains("Catch2"))
			{
				PublicDependencyModuleNames.Add("Catch2");
			}

			if (!PrivateDependencyModuleNames.Contains("LowLevelTestsRunner"))
			{
				PrivateDependencyModuleNames.Add("LowLevelTestsRunner");
			}

			if (target.Platform == UnrealTargetPlatform.IOS || target.Platform == UnrealTargetPlatform.TVOS)
			{
				// Fix missing frameworks from ApplicationCore

				// Needed for CADisplayLink
				PublicFrameworks.Add("QuartzCore");

				// Needed for MTLCreateSystemDefaultDevice
				PublicWeakFrameworks.Add("Metal");
			}
		}

		/// <summary>
		/// Set test-specific resources folder relative to module directory.
		/// This will be copied to the binaries path during deployment.
		/// </summary>
		protected void SetResourcesFolder(string ResourcesRelativeFolder)
		{
			AdditionalPropertiesForReceipt.RemoveAll(prop => prop.Name == "ResourcesFolder");

			foreach (DirectoryReference directory in GetAllModuleDirectories())
			{
				string testResourcesDir = Path.Combine(directory.FullName, ResourcesRelativeFolder);
				if (System.IO.Directory.Exists(testResourcesDir))
				{
					AdditionalPropertiesForReceipt.Add("ResourcesFolder", testResourcesDir);
				}
			}
		}

#pragma warning disable 8602
#pragma warning disable 8604

		/// <summary>
		/// Deprecated, test metadata now generated explicitly using -Mode-Test with -GenerateMetadata.
		/// </summary>
		/// <param name="TestMetadata"></param>
		[Obsolete("Use RunUBT -Mode=Test -GenerateMetadata instead")]
		protected void UpdateBuildGraphPropertiesFile(Metadata TestMetadata)
		{
		}

#pragma warning disable IDE0051 // Remove unused private member - used via reflection, see TestMode.cs
		/// <summary>
		/// Generates or updates metadata file for LowLevelTests.xml containing test flags: name, short name, target name, relative binaries path, supported platforms etc.
		/// Called by RunUBT.bat -Mode=Test -GenerateMetadata
		/// </summary>
		private static void UpdateBuildGraphMetadata(Metadata testMetadata, string moduleDirectory, string moduleName, ILogger log)
#pragma warning restore IDE0051
		{
			string baseFolder = GetBaseFolder(moduleDirectory);

			bool moduleInRestrictedPath = IsRestrictedPath(moduleDirectory);

			// All relevant properties
			string testTargetName = moduleName ?? "Launch";
			string testBinariesPath = TryGetBinariesPath(moduleDirectory);

			// Do not save full paths
			if (Path.IsPathRooted(testBinariesPath))
			{
				testBinariesPath = Path.GetRelativePath(Unreal.RootDirectory.FullName, testBinariesPath);
			}

			// Platform-specific configurations
			string generatedPropertiesPlatformFile;

			string nonPublicPathPlatform;

			Dictionary<string, XDocument> saveAtEnd = [];

			// Generate peroperty file for each supported platform
			foreach (UnrealTargetPlatform validPlatform in testMetadata.SupportedPlatforms)
			{
				bool isRestrictedPlatformName = IsPlatformRestricted(validPlatform);
				if (isRestrictedPlatformName)
				{
					nonPublicPathPlatform = Path.Combine(baseFolder, "Restricted", "NotForLicensees", "Platforms", validPlatform.ToString(), "Build", "LowLevelTests", $"{testMetadata.TestName}.xml");
				}
				else
				{
					nonPublicPathPlatform = Path.Combine(baseFolder, "Restricted", "NotForLicensees", "Build", "LowLevelTests", $"{testMetadata.TestName}.xml");
				}

				if (moduleInRestrictedPath)
				{
					generatedPropertiesPlatformFile = nonPublicPathPlatform;
				}
				else
				{
					if (isRestrictedPlatformName)
					{
						generatedPropertiesPlatformFile = Path.Combine(baseFolder, "Platforms", validPlatform.ToString(), "Build", "LowLevelTests", $"{testMetadata.TestName}.xml");
					}
					else
					{
						generatedPropertiesPlatformFile = Path.Combine(baseFolder, "Build", "LowLevelTests", $"{testMetadata.TestName}.xml");
					}
				}

				if (!System.IO.File.Exists(generatedPropertiesPlatformFile))
				{
					string? dirGenPropsPlatforms = Path.GetDirectoryName(generatedPropertiesPlatformFile);
					if (dirGenPropsPlatforms != null && !System.IO.Directory.Exists(dirGenPropsPlatforms))
					{
						System.IO.Directory.CreateDirectory(dirGenPropsPlatforms);
					}
					using (FileStream fileStream = System.IO.File.Create(generatedPropertiesPlatformFile))
					{
						new XDocument(new XElement(s_buildGraphNamespace + "BuildGraph", new XAttribute(XNamespace.Xmlns + "xsi", s_schemaInstance), new XAttribute(s_schemaInstance + "schemaLocation", s_schemaLocation))).Save(fileStream);
					}
				}

				MakeFileWriteable(generatedPropertiesPlatformFile);
				XElement root;
				if (!saveAtEnd.TryGetValue(generatedPropertiesPlatformFile, out XDocument? platformDocument))
				{
					XDocument xInitPlatformFile = XDocument.Load(generatedPropertiesPlatformFile);
					// Any manually edited elements to keep
					List<XElement> keepElements = [.. xInitPlatformFile.Root!.Elements().Where(e => e.Attribute("Name").Value == $"{testMetadata.TestName}AfterSteps")];
					xInitPlatformFile.Root!.Elements().Remove();
					foreach (XElement element in keepElements)
					{
						xInitPlatformFile.Root!.Add(element);
					}

					platformDocument = xInitPlatformFile;
					saveAtEnd.Add(generatedPropertiesPlatformFile, platformDocument);
				}

				root = platformDocument.Root!;

				// Optional metadata, use Expand and set any non-default metadata
				Dictionary<string, string> expandArguments = [];

				if (!isRestrictedPlatformName)
				{
					InsertOrUpdateTestOption(root, $"Run{testMetadata.TestName}Tests", $"Run {testMetadata.TestShortName} Tests", "");
					InsertOrUpdateTestProperty(root, $"TestNames", testMetadata.TestName, true);
				}

				if (testMetadata.Deactivated)
				{
					expandArguments.Add("Deactivated", Convert.ToString(testMetadata.Deactivated));
				}
				expandArguments.Add("TestName", Convert.ToString(testMetadata.TestName));
				expandArguments.Add("ShortName", Convert.ToString(testMetadata.TestShortName));
				if (testMetadata.StagesWithProjectFile)
				{
					expandArguments.Add("StagesWithProjectFile", Convert.ToString(testMetadata.StagesWithProjectFile));
				}
				expandArguments.Add("TargetName", Convert.ToString(testTargetName));
				expandArguments.Add("BinaryRelativePath", Convert.ToString(testBinariesPath));
				string reportTypeValue =
					(validPlatform == UnrealTargetPlatform.IOS || validPlatform == UnrealTargetPlatform.TVOS || validPlatform == UnrealTargetPlatform.Android) ? "console" : testMetadata.ReportType;
				expandArguments.Add("ReportType", Convert.ToString(reportTypeValue));
				if (!String.IsNullOrEmpty(testMetadata.GauntletArgs))
				{
					expandArguments.Add("GauntletArgs", Convert.ToString(testMetadata.InitialExtraArgs) + Convert.ToString(testMetadata.GauntletArgs));
				}
				if(testMetadata.PlatformGauntletArgs.TryGetValue(validPlatform, out string? platformGauntletArgs))
				{
					expandArguments.Add("PlatformGauntletArgs", platformGauntletArgs);
				}
				if (testMetadata.ModularLinkingPlatforms.Contains(validPlatform))
				{
					expandArguments.Add("ModularLinking", Convert.ToString(true));
				}
				if (!String.IsNullOrEmpty(testMetadata.ExtraArgs))
				{
					expandArguments.Add("ExtraArgs", Convert.ToString(testMetadata.ExtraArgs));
				}
				if (testMetadata.HasAfterSteps)
				{
					expandArguments.Add("HasAfterSteps", Convert.ToString(testMetadata.HasAfterSteps));
				}
				if (!testMetadata.UsesCatch2)
				{
					expandArguments.Add("UsesCatch2", Convert.ToString(testMetadata.UsesCatch2));
				}
				string tagsValue = testMetadata.PlatformTags.GetValueOrDefault(validPlatform, String.Empty);
				if (!String.IsNullOrEmpty(tagsValue))
				{
					expandArguments.Add("Tags", tagsValue);
					
				}

				string extraCompilationArgsValue = testMetadata.PlatformCompilationExtraArgs.GetValueOrDefault(validPlatform, String.Empty);
				if (!String.IsNullOrEmpty (extraCompilationArgsValue))
				{
					expandArguments.Add("ExtraCompilationArgs", extraCompilationArgsValue);
				}

				// By default all test supported platforms have run supported, generally only a few don't (e.g. iOS)
				bool runUnsupportedPlatform = testMetadata.PlatformsRunUnsupported.Contains(validPlatform);
				if (runUnsupportedPlatform)
				{
					expandArguments.Add("RunUnsupported", "True");
				}

				string runContainerizedValue = testMetadata.PlatformRunContainerized.ContainsKey(validPlatform) ? "True" : "False";
				if (runContainerizedValue == "True")
				{
					expandArguments.Add("RunContainerized", runContainerizedValue);
				}

				AppendOrUpdateRunAllTestsNode(root, "DeployAndTest", validPlatform.ToString(), expandArguments);

				if (isRestrictedPlatformName)
				{
					// Create a General.xml file and add a TestPlatform* option
					string restrictedPlatformFolderPath = Path.GetDirectoryName(generatedPropertiesPlatformFile)!;
					string restrictedPlatformGeneral = Path.Combine(restrictedPlatformFolderPath, "General.xml");
					if (!System.IO.File.Exists(restrictedPlatformGeneral))
					{
						using (FileStream fileStream = System.IO.File.Create(restrictedPlatformGeneral))
						{
							log.LogInformation("Saving general metadata to {File}", restrictedPlatformGeneral);
							XDocument generalProps = new(new XElement(s_buildGraphNamespace + "BuildGraph", new XAttribute(XNamespace.Xmlns + "xsi", s_schemaInstance), new XAttribute(s_schemaInstance + "schemaLocation", s_schemaLocation)));
							InsertOrUpdateTestOption(generalProps.Root, $"TestPlatform{validPlatform}", $"Run tests on {validPlatform}", false.ToString());
							generalProps.Save(fileStream);
						}
					}
				}
			}

			foreach (KeyValuePair<string, XDocument> kvp in saveAtEnd)
			{
				log.LogInformation("Saving metadata to {File}", kvp.Key);
				kvp.Value.Save(kvp.Key);
			}
		}

		private static string GetBaseFolder(string moduleDirectory)
		{
			string relativeModulePath = Path.GetRelativePath(Unreal.RootDirectory.FullName, moduleDirectory);
			string[] breadCrumbs = relativeModulePath.Split(['\\', '/'], StringSplitOptions.RemoveEmptyEntries);
			if (breadCrumbs.Length > 0)
			{
				return Path.Combine(Unreal.RootDirectory.FullName, breadCrumbs[0]);
			}
			return Unreal.EngineDirectory.FullName;
		}

		private static bool IsPlatformRestricted(UnrealTargetPlatform platform)
		{
			return RestrictedFolder.GetNames().Contains(platform.ToString());
		}

		private static bool IsRestrictedPath(string moduleDirectory)
		{
			return moduleDirectory.Split(['/', '\\']).Intersect(s_restrictedFoldersNonPlatform).Any();
		}

		private static string TryGetBinariesPath(string moduleDirectory)
		{
			int sourceFolderIndex = moduleDirectory.IndexOf("Source", StringComparison.Ordinal);
			if (sourceFolderIndex < 0)
			{
				int pluginFolderIndex = moduleDirectory.IndexOf("Plugins", StringComparison.Ordinal);
				if (pluginFolderIndex >= 0)
				{
					return String.Concat(moduleDirectory.AsSpan(0, pluginFolderIndex), "Binaries");
				}
				throw new Exception("Could not detect source folder path for module from directory " + moduleDirectory);
			}
			return String.Concat(moduleDirectory.AsSpan(0, sourceFolderIndex), "Binaries");
		}

		private static void AppendOrUpdateRunAllTestsNode(XElement root, string macroName, string platform, Dictionary<string, string> expandArguments)
		{
			XElement? extendNode = root.Elements().Where(element => element.Name.LocalName == "Extend").FirstOrDefault();
			if (extendNode == null)
			{
				extendNode = new XElement(s_buildGraphNamespace + "Extend");
				extendNode.SetAttributeValue("Name", "RunAllTests");
				root.Add(extendNode);
			}
			
			XElement? expandNode = extendNode.Elements().Where(element => element.Attribute("Name").Value == macroName && element.Attribute("Platform").Value == platform).FirstOrDefault();
			if (expandNode == null)
			{
				expandNode = new XElement(s_buildGraphNamespace + "Expand");
				expandNode.SetAttributeValue("Name", macroName);
				expandNode.SetAttributeValue("Platform", platform);
				extendNode.Add(expandNode);
			}
			foreach (KeyValuePair<string, string> argumentAndValue in expandArguments)
			{
				expandNode!.SetAttributeValue(argumentAndValue.Key, argumentAndValue.Value);
			}
		}

		private static void InsertOrUpdateTestOption(XElement root, string optionName, string description, string defaultValue)
		{
			XElement? optionElementWithName = root.Elements(s_buildGraphNamespace + "Option")
				.Where(prop => prop.Attribute("Name").Value == optionName).FirstOrDefault();
			if (optionElementWithName == null)
			{
				XElement elementInsert = new(s_buildGraphNamespace + "Option");
				elementInsert.SetAttributeValue("Name", optionName);
				elementInsert.SetAttributeValue("DefaultValue", defaultValue);
				elementInsert.SetAttributeValue("Description", description);
				root.Add(elementInsert);
			}
			else
			{
				optionElementWithName.SetAttributeValue("Description", description);
				optionElementWithName.SetAttributeValue("DefaultValue", defaultValue);
			}
		}

		private static void InsertOrUpdateTestProperty(XElement root, string propertyName, string propertyValue, bool append)
		{
			XElement? propertyElementWithName = root.Elements(s_buildGraphNamespace + "Property")
				.Where(prop => prop.Attribute("Name").Value == propertyName).FirstOrDefault();
			if (propertyElementWithName == null)
			{
				XElement elementInsert = new(s_buildGraphNamespace + "Property");
				elementInsert.SetAttributeValue("Name", propertyName);
				elementInsert.SetAttributeValue("Value", !append ? propertyValue : $"$({propertyName});{propertyValue}");
				root.Add(elementInsert);
			}
			else
			{
				propertyElementWithName.SetAttributeValue("Value", !append ? propertyValue : $"$({propertyName});{propertyValue}");
			}
		}

#pragma warning restore 8604
#pragma warning restore 8602

		private static void MakeFileWriteable(string inFilePath)
		{
			System.IO.File.SetAttributes(inFilePath, System.IO.File.GetAttributes(inFilePath) & ~FileAttributes.ReadOnly);
		}

#pragma warning disable CA1034 // Nested types should not be visible - preserve API of APIs exposed to Rules files
#pragma warning disable 8618
		/// <summary>
		/// Test metadata class.
		/// </summary>
#pragma warning disable CA1724 // Type names should not match namespaces
		public class Metadata
#pragma warning restore CA1724
		{
			/// <summary>
			/// Test long name.
			/// </summary>
			public string TestName { get; set; }

			/// <summary>
			/// Test short name used for display in build system.
			/// </summary>
			public string TestShortName { get; set; }

			// Default to JSON test data output
			private string _reportTypePrivate = "testdata";
			/// <summary>
			/// Type of Catch2 report, defaults to console.
			/// </summary>
			public string ReportType
			{
				get => _reportTypePrivate;
				set => _reportTypePrivate = value;
			}

			/// <summary>
			/// Does this test use project files for staging additional files
			/// and cause the build to use BuildCookRun instead of a Compile step
			/// </summary>
			public bool StagesWithProjectFile { get; set; }

			/// <summary>
			/// Is this test deactivated?
			/// </summary>
			public bool Deactivated { get; set; }

			/// <summary>
			/// Deprecated, use GauntletArgs or ExtraArgs instead to help indicate arguments to launch the test under.
			/// </summary>
			public string InitialExtraArgs
			{
				get;
				[Obsolete("Deprecated in UE5.3 - use GauntletArgs or ExtraArgs")]
				set;
			}

			/// <summary>
			/// Any initial Gauntlet args to be passed to the test executable
			/// </summary>
			public string GauntletArgs { get; set; }

			/// <summary>
			/// Any extra args to be passed to the test executable as --extra-args
			/// </summary>
			public string ExtraArgs { get; set; }

			/// <summary>
			/// Whether there's a step that gets executed after the tests have finished.
			/// Typically used for cleanup of resources.
			/// </summary>
			public bool HasAfterSteps { get; set; }

			private bool _usesCatch2Private = true;
			/// <summary>
			/// Test built with a frakework other than Catch2
			/// </summary>
			public bool UsesCatch2
			{
				get => _usesCatch2Private;
				set => _usesCatch2Private = value;
			}
			

			/// <summary>
			/// Whether to compile with modular linking. Translates to extra -Modular compilation argument.
			/// </summary>
			public HashSet<UnrealTargetPlatform> ModularLinkingPlatforms { get; } = [];

#pragma warning disable CA2227 // Collection properties should be read only - can't break user API
			/// <summary>
			/// Set of supported platforms.
			/// </summary>
			public HashSet<UnrealTargetPlatform> SupportedPlatforms
			{
				get;
				[Obsolete("Deprecated in UE5.8. Modify the existing collection")]
				set;
			} = [UnrealTargetPlatform.Win64];

			/// <summary>
			/// Per-platform tags.
			/// </summary>
			public Dictionary<UnrealTargetPlatform, string> PlatformTags
			{
				get;
				[Obsolete("Deprecated in UE5.8. Modify the existing collection")]
				set;
			} = [];

			/// <summary>
			/// Per-platform gauntlet args.
			/// </summary>
			public Dictionary<UnrealTargetPlatform, string> PlatformGauntletArgs
			{
				get;
				[Obsolete("Deprecated in UE5.8. Modify the existing collection")]
				set;
			} = [];

			/// <summary>
			/// Per-platform extra compilation arguments.
			/// </summary>
			public Dictionary<UnrealTargetPlatform, string> PlatformCompilationExtraArgs
			{
				get;
				[Obsolete("Deprecated in UE5.8. Modify the existing collection")]
				set;
			} = [];

			/// <summary>
			/// List of platforms that cannot run tests.
			/// </summary>
			public List<UnrealTargetPlatform> PlatformsRunUnsupported
			{
				get;
				[Obsolete("Deprecated in UE5.8. Modify the existing collection")]
				set;
			} = [UnrealTargetPlatform.Android, UnrealTargetPlatform.IOS, UnrealTargetPlatform.TVOS, UnrealTargetPlatform.VisionOS];

			/// <summary>
			/// Whether or not the test is run inside a Docker container for a given platform.
			/// </summary>
			public Dictionary<UnrealTargetPlatform, bool> PlatformRunContainerized
			{
				get;
				[Obsolete("Deprecated in UE5.8. Modify the existing collection")]
				set;
			} = [];
#pragma warning restore CA2227
		}
#pragma warning restore 8618
#pragma warning restore CA1034
	}
}