// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Collections.Concurrent;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class VProject : ProjectFile
	{
		public VProject(FileReference initFilePath, DirectoryReference baseDir)
			: base(initFilePath, baseDir)
		{
		}
	}  // VProject

	class VProjectFileGenerator : ProjectFileGenerator
	{
		public VProjectFileGenerator(FileReference? inOnlyGameProject, CSharpProjectCache csharpProjCache)
			: base(inOnlyGameProject, csharpProjCache)
		{
			IncludeEngineSource = true; // So ProjectFileGenerator.AddProjectsForAllVersePackages does not bail
										 //bIncludeEnterpriseSource = true; // TODO
			IncludeShaderSource = false;
			IncludeConfigFiles = false;
			IncludeTemplateFiles = false;
			IncludeEnginePrograms = true;
		}

		public override string ProjectFileExtension => ".vproject";

		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesPath, ILogger logger)
		{
		}

		public override Task<bool> GenerateProjectFilesAsync(PlatformProjectGeneratorCollection platformProjectGenerators, string[] arguments, ILogger logger)
		{
			// Force the -UseVerse flag on since we are specifically interested in Verse here
			return base.GenerateProjectFilesAsync(platformProjectGenerators, [.. arguments, "-UseVerse"], logger);
		}

		public override bool ShouldGenerateIntelliSenseData() => true;
		public override bool ShouldGenerateIntelliSenseCompileEnvironments() => false;
		public override bool ShouldTargetRulesTogglePlugins() => false;
		/// <inheritdoc/>
		public override bool CanRunConcurrently => true;

		protected override void AddTargetForIntellisense(UEBuildTarget target, IEnumerable<(UEBuildModuleCPP, CppCompileEnvironment)> modules, ILogger logger)
		{
			_buildTargets.Add(target);
		}

		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir)
		{
			return new VProject(initFilePath, baseDir);
		}

		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			// Generate project files and VSCode workspaces
			GenerateVSCodeWorkspaces(logger);
			return true;
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			// No need to create a primary project file
			return true;
		}

		protected override void ConfigureProjectFileGeneration(string[] arguments, ref bool includeAllPlatforms, ILogger logger)
		{
			// Prep system - does a lot more than is needed for a .vproject
			base.ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, logger);

			// Verse workspaces use no C# projects, and writing the shared rules projects would race with the other generators
			IncludeDotNetPrograms = false;
		}

		enum VersePackageRole
		{
			Source,
			External
		}

		class VersePackageInfo
		{
			public VersePackageInfo(string name, string? versePath, VerseScope scope, uint? verseVersion, DirectoryReference? verseDirectory, DirectoryReference? vniDirectory)
			{
				Name = name;
				VersePath = versePath;
				Scope = scope;
				VerseVersion = verseVersion;
				VerseDirectory = verseDirectory;
				VniDirectory = vniDirectory;
			}

			public string Name;
			public string? VersePath;
			public VerseScope Scope;
			public VersePackageRole Role = VersePackageRole.Source;
			public uint? VerseVersion;
			public DirectoryReference? VerseDirectory; // null if no Verse is actually present
			public DirectoryReference? VniDirectory; // null if native not allowed
			public HashSet<string> PublicVerseDependencies = []; // Other modules that have Verse that this module depends on
			public HashSet<string> PrivateVerseDependencies = []; // Other modules that have Verse that this module depends on
			public HashSet<ProjectFile> InProjects = []; // Which projects this package occurs in
		};

		struct VersePluginInfo
		{
			public PluginInfo Info;
			public ProjectFile OwningProject;
		};

		private static VersePackageInfo AddModuleRecursively(UEBuildModule module, ProjectFile project, Dictionary<string, VersePackageInfo> allVersePackages)
		{
			string mountPointName = UHTExecution.GetVerseMountPointForModule(module);
			string modulePackageName = $"{mountPointName}/{module.Name}";
			if (!allVersePackages.TryGetValue(modulePackageName, out VersePackageInfo? info))
			{
				UEBuildModuleCPP? moduleCPP = module as UEBuildModuleCPP;
				if (module.HasVerse)
				{
					if (moduleCPP == null || moduleCPP!.GeneratedCodeDirectory == null)
					{
						throw new BuildException("Module '{0}' has Verse but no C++. Remove stale folder '{1}'?", module.Name, module.VerseDirectory!.FullName);
					}
					if (module.Rules.VersePath == null)
					{
						throw new BuildException("Module '{0}' has associated Verse code but does not specify a VersePath in its Build.cs file.", module.Name);
					}
				}

				info = new VersePackageInfo(
					modulePackageName,
					module.Rules.VersePath,
					module.Rules.VerseScope,
					null,
					module.VerseDirectory,
					moduleCPP?.GeneratedCodeDirectoryVNI);
				allVersePackages.Add(info.Name, info);

				if (module.PublicDependencyModules != null)
				{
					foreach (UEBuildModule publicDependency in module.PublicDependencyModules)
					{
						VersePackageInfo dependencyInfo = AddModuleRecursively(publicDependency, project, allVersePackages);
						if (dependencyInfo.VerseDirectory != null)
						{
							info.PublicVerseDependencies.Add(dependencyInfo.Name);
						}
						info.PublicVerseDependencies.UnionWith(dependencyInfo.PublicVerseDependencies);
					}
				}

				if (module.PrivateDependencyModules != null)
				{
					foreach (UEBuildModule privateDependency in module.PrivateDependencyModules)
					{
						VersePackageInfo dependencyInfo = AddModuleRecursively(privateDependency, project, allVersePackages);
						if (dependencyInfo.VerseDirectory != null)
						{
							info.PrivateVerseDependencies.Add(dependencyInfo.Name);
						}
						info.PrivateVerseDependencies.UnionWith(dependencyInfo.PublicVerseDependencies); // This is correct, private inherits public
					}
				}
			}

			info.InProjects.Add(project);

			return info;
		}

		private static VersePackageInfo AddPluginRecursively(VersePluginInfo plugin, Dictionary<string, VersePluginInfo> allPlugins, Dictionary<string, VersePackageInfo> allVersePackages, ILogger logger)
		{
			if (!allVersePackages.TryGetValue(plugin.Info.Name, out VersePackageInfo? info))
			{
				DirectoryReference? verseDirectory = null;
				if (plugin.Info.Descriptor.CanContainVerse)
				{
					DirectoryReference candidateVerseDirectory = DirectoryReference.Combine(plugin.Info.Directory, "Content");
					if (UEBuildModuleCPP.IsValidVerseDirectory(candidateVerseDirectory))
					{
						verseDirectory = candidateVerseDirectory;
					}
				}

				info = new VersePackageInfo(plugin.Info.Name, plugin.Info.Descriptor.VersePath, plugin.Info.Descriptor.VerseScope, plugin.Info.Descriptor.VerseVersion, verseDirectory, null);
				allVersePackages.Add(info.Name, info);

				if (verseDirectory != null && plugin.Info.Descriptor.VersePath == null)
				{
					logger.LogError("{PluginFile}: Plugin has associated Verse code but does not specify a VersePath in its .uplugin file.", plugin.Info.File);
				}

				if (plugin.Info.Descriptor.Plugins != null)
				{
					foreach (PluginReferenceDescriptor publicDependency in plugin.Info.Descriptor.Plugins)
					{
						if (allPlugins.TryGetValue(publicDependency.Name, out VersePluginInfo dependencyPlugin))
						{
							VersePackageInfo dependencyInfo = AddPluginRecursively(dependencyPlugin, allPlugins, allVersePackages, logger);
							if (dependencyInfo.VerseDirectory != null)
							{
								info.PublicVerseDependencies.Add(dependencyInfo.Name);
							}
							info.PublicVerseDependencies.UnionWith(dependencyInfo.PublicVerseDependencies);
						}
					}
				}

				bool anyModuleHasVerse = false;
				bool anyModuleIsUnknown = false;
				if (plugin.Info.Descriptor.Modules != null)
				{
					foreach (ModuleDescriptor dependencyModule in plugin.Info.Descriptor.Modules)
					{
						string modulePackageName = $"{plugin.Info.Name}/{dependencyModule.Name}";
						if (allVersePackages.TryGetValue(modulePackageName, out VersePackageInfo? dependencyInfo))
						{
							if (dependencyInfo.VerseDirectory != null)
							{
								info.PublicVerseDependencies.Add(dependencyInfo.Name);
							}
							info.PublicVerseDependencies.UnionWith(dependencyInfo.PublicVerseDependencies);
							anyModuleHasVerse |= (dependencyInfo.VerseDirectory != null);
						}
						else
						{
							anyModuleIsUnknown = true;
						}
					}
				}

				// Report warning if a plugin has no Verse but says it might
				// Suppress warning if any module was not found since in that case we can't really tell for sure
				if (verseDirectory == null && !anyModuleHasVerse && !anyModuleIsUnknown && plugin.Info.Descriptor.CanContainVerse)
				{
					logger.LogWarning("{PluginFile}: Plugin specifies \"CanContainVerse\": true, but contains no Verse code.", plugin.Info.File);
				}

				// Report an error if a plugin says it can't contain Verse, but still enables asset reflection and
				// claims it can have content. This is because a plugin that has asset reflection enabled presumably
				// wants to have an asset manifest generated for it, which is still Verse code, and thus incompatible
				// with the checks around the compiler toolchain that only check if a plugin can ever contain Verse.
				// Rather than putting checks everywhere in the compiler toolchain, we should just catch this plugin
				// mis-configuration earlier.
				if (plugin.Info.Descriptor.EnableVerseAssetReflection ?? false)
				{
					if (!plugin.Info.Descriptor.CanContainContent)
					{
						logger.LogWarning("{PluginFile}: Plugin specifies that it cannot contain content, but still enables Verse asset reflection; these settings are incompatible.", plugin.Info.File);
					}
					if (!plugin.Info.Descriptor.CanContainVerse)
					{
						logger.LogError("{PluginFile}: Plugin specifies that it cannot contain Verse, but it still enables Verse asset reflection; these settings are incompatible.", plugin.Info.File);
					}
				}
			}

			info.InProjects.Add(plugin.OwningProject);

			return info;
		}

		private static VersePackageInfo AddProject(ProjectFile project, Dictionary<string, VersePackageInfo> allVersePackages)
		{
			// The project's Content folder is a Verse package when it holds .verse files, the way a plugin's is. The editor names
			// that package after the project's content root, Game, and gives it the .uproject's name as Verse path and public
			// name; here that name keys it, so that several projects can share one workspace and the project files of one
			// project (its targets) share one entry. A project file without a .uproject, the engine's or a program's, has no content.
			FileReference? uproject = project.BaseDir != null ? DirectoryReference.EnumerateFiles(project.BaseDir, "*.uproject", SearchOption.TopDirectoryOnly).FirstOrDefault() : null;
			string projectPackageName = uproject?.GetFileNameWithoutExtension() ?? project.ProjectFilePath.GetFileNameWithoutExtension();
			if (!allVersePackages.TryGetValue(projectPackageName, out VersePackageInfo? info))
			{
				DirectoryReference? verseDirectory = null;
				if (uproject != null)
				{
					DirectoryReference contentDirectory = DirectoryReference.Combine(uproject.Directory, "Content");
					if (UEBuildModuleCPP.IsValidVerseDirectory(contentDirectory))
					{
						verseDirectory = contentDirectory;
					}
				}
				info = new VersePackageInfo(projectPackageName, verseDirectory != null ? $"/{projectPackageName}" : null, VerseScope.InternalUser, null, verseDirectory, null);
				allVersePackages.Add(info.Name, info);
			}
			info.InProjects.Add(project);

			return info;
		}

		private ProjectFile? GetProjectFileForTarget(UEBuildTarget projectTarget)
		{
			return AllProjectFiles.Find(x => x.BaseDir == projectTarget.ProjectDirectory);
		}

		private static bool GenerateVSCodeWorkspace(List<VersePackageInfo> sortedVersePackages, ProjectFile? projectFile, ILogger logger)
		{
			string projectName = "All";
			if (projectFile != null)
			{
				projectName = projectFile.ProjectFilePath.GetFileNameWithoutExtension();
			}
			else
			{
				DirectoryReference rootDirectory = Unreal.RootDirectory;

				// We also add the Verse test scripts to the resulting .code-workspace and .vproject files.
				string verseTestsDirectoryPath = rootDirectory + "/Engine/Source/Programs/VerseTestScriptCmd/Tests";
				if (Directory.Exists(verseTestsDirectoryPath))
				{
					VersePackageInfo verseTestsPackage = new("Verse tests", null, VerseScope.InternalAPI, null, new DirectoryReference(verseTestsDirectoryPath), null)
					{
						VersePath = "/Verse.org/VerseTests"
					};
					sortedVersePackages.Add(verseTestsPackage);

				}
			}
			bool anyPackagesFound = false;

			// Generate and write vproject file
			FileReference vprojectPath = FileReference.Combine(IntermediateProjectFilesPath, "Verse", projectName, projectName + ".vproject");
			{
				// Generate vproject JSON
				StringWriter writer = new();
				using EpicGames.Core.JsonWriter outJSON = new(writer);
				outJSON.WriteObjectStart();
				{
					outJSON.WriteArrayStart("packages");
					{
						foreach (VersePackageInfo package in sortedVersePackages)
						{
							if (projectFile == null || package.InProjects.Contains(projectFile))
							{
								anyPackagesFound = true;

								outJSON.WriteObjectStart();
								{
									outJSON.WriteObjectStart("desc");
									{
										outJSON.WriteValue("name", package.Name);
										outJSON.WriteValue("dirPath", package.VerseDirectory!.FullName);
										if (package.Role != VersePackageRole.Source)
										{
											outJSON.WriteValue("role", package.Role.ToString());
										}
										outJSON.WriteObjectStart("settings");
										{
											if (package.VersePath != null)
											{
												outJSON.WriteValue("versePath", package.VersePath);
											}
											if (package.Scope != VerseScope.PublicUser)
											{
												outJSON.WriteValue("verseScope", package.Scope.ToString());
											}
											if (package.VerseVersion.HasValue)
											{
												outJSON.WriteValue("verseVersion", package.VerseVersion.Value);
											}
											outJSON.WriteArrayStart("dependencyPackages");
											{
												List<string> allDependencies = [.. package.PublicVerseDependencies.Union(package.PrivateVerseDependencies)];
												foreach (string dependency in allDependencies)
												{
													outJSON.WriteValue(dependency);
												}
											}
											outJSON.WriteArrayEnd();

											outJSON.WriteValue("allowExperimental", true);

											if (package.VniDirectory != null)
											{
												outJSON.WriteValue("vniDestDir", package.VniDirectory.FullName);
											}
										}
										outJSON.WriteObjectEnd();
									}
									outJSON.WriteObjectEnd();

									outJSON.WriteValue("readOnly", false);
								}
								outJSON.WriteObjectEnd();
							}
						}
					}
					outJSON.WriteArrayEnd();
				}
				outJSON.WriteObjectEnd();

				// Write vproject to disk
				if (anyPackagesFound)
				{
					ProjectFileGenerator.WriteFileIfChanged(vprojectPath.FullName, writer.ToString(), logger);
				}
			}

			// Generate and write VSCode workspace
			if (anyPackagesFound)
			{
				// Generate JSON
				StringWriter writer = new();
				using EpicGames.Core.JsonWriter outJSON = new(writer);
				outJSON.WriteObjectStart();
				{
					// Folders
					outJSON.WriteArrayStart("folders");
					{
						// Write a folder for each Verse package
						foreach (VersePackageInfo package in sortedVersePackages)
						{
							if (projectFile == null || package.InProjects.Contains(projectFile))
							{
								outJSON.WriteObjectStart();
								{
									outJSON.WriteValue("name", package.Name);
									outJSON.WriteValue("path", package.VerseDirectory!.FullName);
								}
								outJSON.WriteObjectEnd();
							}
						}

						// Write folder with vproject for LSP to find
						outJSON.WriteObjectStart();
						{
							outJSON.WriteValue("name", "vproject");
							outJSON.WriteValue("path", vprojectPath.Directory.FullName);
						}
						outJSON.WriteObjectEnd();
					}
					outJSON.WriteArrayEnd();

					// Exclude non-Verse related UE files from the .code-workspace.
					outJSON.WriteObjectStart("settings");
					{
						outJSON.WriteObjectStart("files.exclude");
						{
							outJSON.WriteValue("**/*.uasset", "true");
							outJSON.WriteValue("**/*.umap", "true");
							outJSON.WriteValue("**/*.png", "true");
						}
						outJSON.WriteObjectEnd();
					}
					outJSON.WriteObjectEnd();
				}
				outJSON.WriteObjectEnd();

				// Write to disk
				DirectoryReference projectDirectory = projectFile != null ? projectFile.BaseDir : PrimaryProjectPath;
				string vsCodeWorkspacePath = FileReference.Combine(projectDirectory, projectName + "-Verse.code-workspace").FullName;
				ProjectFileGenerator.WriteFileIfChanged(vsCodeWorkspacePath, writer.ToString(), logger);
			}

			return anyPackagesFound;
		}

		private void GenerateVSCodeWorkspaces(ILogger logger)
		{
			// When we arrive here, ProjectFileGenerator.GenerateIntelliSenseData()
			// has already collected a database of targets, plugins and modules for us, so all we need to do is harvest it

			// Gather all static Verse packages
			Dictionary<string, VersePackageInfo> allVersePackages = [];
			foreach (UEBuildTarget target in _buildTargets.OrderBy(x => x.TargetName))
			{
				ProjectFile? project = GetProjectFileForTarget(target);
				if (project != null)
				{
					foreach (UEBuildBinary binary in target.Binaries)
					{
						foreach (UEBuildModule module in binary.Modules)
						{
							AddModuleRecursively(module, project, allVersePackages);
						}
					}
				}
			}

			// Gather flat list of all plugins known to all projects
			Dictionary<string, VersePluginInfo> allPlugins = [];
			foreach (ProjectFile projectFile in GeneratedProjectFiles)
			{
				if (projectFile.BaseDir != null)
				{
					foreach (PluginInfo info in Plugins.ReadPluginsFromDirectory(projectFile.BaseDir, "Plugins", PluginType.Project))
					{
						allPlugins[info.Name] = new VersePluginInfo { Info = info, OwningProject = projectFile };
					}
				}
			}

			// Then, recursively resolve plugin/module dependencies
			foreach (KeyValuePair<string, VersePluginInfo> plugin in allPlugins)
			{
				VersePackageInfo projectInfo = AddProject(plugin.Value.OwningProject, allVersePackages);
				VersePackageInfo pluginInfo = AddPluginRecursively(plugin.Value, allPlugins, allVersePackages, logger);
				if (pluginInfo.VerseDirectory != null)
				{
					projectInfo.PublicVerseDependencies.Add(pluginInfo.Name);
				}
				projectInfo.PublicVerseDependencies.UnionWith(pluginInfo.PublicVerseDependencies);
			}

			// Filter out non-Verse modules, and sort alphabetically
			List<VersePackageInfo> sortedVersePackages = [.. allVersePackages.Values.Where(x => x.VerseDirectory != null).OrderBy(x => x.Name)];

			// Generate and write workspaces for each project
			foreach (ProjectFile projectFile in GeneratedProjectFiles)
			{
				GenerateVSCodeWorkspace(sortedVersePackages, projectFile, logger);
			}

			// Generate and write primary vproject
			GenerateVSCodeWorkspace(sortedVersePackages, null, logger);
		}

		private readonly ConcurrentBag<UEBuildTarget> _buildTargets = [];

	}  // VProjectFileGenerator
}
