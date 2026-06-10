// Copyright Epic Games, Inc. All Rights Reserved.

#if __VPROJECT_AVAILABLE__

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class VProject : ProjectFile
	{
		public VProject(FileReference InitFilePath, DirectoryReference BaseDir)
			: base(InitFilePath, BaseDir)
		{
		}
	}  // VProject

	class VProjectFileGenerator : ProjectFileGenerator
	{
		public VProjectFileGenerator(FileReference? InOnlyGameProject, CSharpProjectCache CSharpProjCache)
			: base(InOnlyGameProject, CSharpProjCache)
		{
			bIncludeEngineSource = true; // So ProjectFileGenerator.AddProjectsForAllVersePackages does not bail
										 //bIncludeEnterpriseSource = true; // TODO
			bIncludeShaderSource = false;
			bIncludeConfigFiles = false;
			bIncludeTemplateFiles = false;
			bIncludeEnginePrograms = true;
		}

		public override string ProjectFileExtension => ".vproject";

		public override void CleanProjectFiles(DirectoryReference InPrimaryProjectDirectory, string InPrimaryProjectName, DirectoryReference InIntermediateProjectFilesPath, ILogger Logger)
		{
		}

		public override bool GenerateProjectFiles(PlatformProjectGeneratorCollection PlatformProjectGenerators, string[] Arguments, ILogger Logger)
		{
			// Force the -UseVerse flag on since we are specifically interested in Verse here
			return base.GenerateProjectFiles(PlatformProjectGenerators, Arguments.Concat(new string[] { "-UseVerse" }).ToArray(), Logger);
		}

		public override bool ShouldGenerateIntelliSenseData() => true;
		public override bool ShouldGenerateIntelliSenseCompileEnvironments() => false;
		public override bool ShouldTargetRulesTogglePlugins() => false;

		protected override void AddTargetForIntellisense(UEBuildTarget Target, IEnumerable<(UEBuildModuleCPP, CppCompileEnvironment)> Modules, ILogger Logger)
		{
			BuildTargets.Add(Target);
		}

		protected override ProjectFile AllocateProjectFile(FileReference InitFilePath, DirectoryReference BaseDir)
		{
			return new VProject(InitFilePath, BaseDir);
		}

		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			// Generate project files and VSCode workspaces
			GenerateVSCodeWorkspaces(Logger);
			return true;
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? UBTProject, PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			// No need to create a primary project file
			return true;
		}

		protected override void ConfigureProjectFileGeneration(string[] Arguments, ref bool IncludeAllPlatforms, ILogger Logger)
		{
			// Prep system - does a lot more than is needed for a .vproject
			base.ConfigureProjectFileGeneration(Arguments, ref IncludeAllPlatforms, Logger);
		}

		enum VersePackageRole
		{
			Source,
			External
		}

		class VersePackageInfo
		{
			public VersePackageInfo(string Name, string? VersePath, VerseScope Scope, uint? VerseVersion, DirectoryReference? VerseDirectory, DirectoryReference? VniDirectory)
			{
				this.Name = Name;
				this.VersePath = VersePath;
				this.Scope = Scope;
				this.VerseVersion = VerseVersion;
				this.VerseDirectory = VerseDirectory;
				this.VniDirectory = VniDirectory;
			}

			public string Name;
			public string? VersePath;
			public VerseScope Scope;
			public VersePackageRole Role = VersePackageRole.Source;
			public uint? VerseVersion;
			public DirectoryReference? VerseDirectory; // null if no Verse is actually present
			public DirectoryReference? VniDirectory; // null if native not allowed
			public HashSet<string> PublicVerseDependencies = new(); // Other modules that have Verse that this module depends on
			public HashSet<string> PrivateVerseDependencies = new(); // Other modules that have Verse that this module depends on
			public HashSet<ProjectFile> InProjects = new(); // Which projects this package occurs in
		};

		struct VersePluginInfo
		{
			public PluginInfo Info;
			public ProjectFile OwningProject;
		};

		private static VersePackageInfo AddModuleRecursively(UEBuildModule Module, ProjectFile Project, Dictionary<string, VersePackageInfo> AllVersePackages)
		{
			string MountPointName = UHTExecution.GetVerseMountPointForModule(Module);
			string ModulePackageName = $"{MountPointName}/{Module.Name}";
			if (!AllVersePackages.TryGetValue(ModulePackageName, out VersePackageInfo? Info))
			{
				UEBuildModuleCPP? ModuleCPP = Module as UEBuildModuleCPP;
				if (Module.bHasVerse)
				{
					if (ModuleCPP == null || ModuleCPP!.GeneratedCodeDirectory == null)
					{
						throw new BuildException("Module '{0}' has Verse but no C++. Remove stale folder '{1}'?", Module.Name, Module.VerseDirectory!.FullName);
					}
					if (Module.Rules.VersePath == null)
					{
						throw new BuildException("Module '{0}' has associated Verse code but does not specify a VersePath in its Build.cs file.", Module.Name);
					}
				}

				Info = new VersePackageInfo(
					ModulePackageName,
					Module.Rules.VersePath,
					Module.Rules.VerseScope,
					null,
					Module.VerseDirectory,
					ModuleCPP?.GeneratedCodeDirectoryVNI);
				AllVersePackages.Add(Info.Name, Info);

				if (Module.PublicDependencyModules != null)
				{
					foreach (UEBuildModule PublicDependency in Module.PublicDependencyModules)
					{
						VersePackageInfo DependencyInfo = AddModuleRecursively(PublicDependency, Project, AllVersePackages);
						if (DependencyInfo.VerseDirectory != null)
						{
							Info.PublicVerseDependencies.Add(DependencyInfo.Name);
						}
						Info.PublicVerseDependencies.UnionWith(DependencyInfo.PublicVerseDependencies);
					}
				}

				if (Module.PrivateDependencyModules != null)
				{
					foreach (UEBuildModule PrivateDependency in Module.PrivateDependencyModules)
					{
						VersePackageInfo DependencyInfo = AddModuleRecursively(PrivateDependency, Project, AllVersePackages);
						if (DependencyInfo.VerseDirectory != null)
						{
							Info.PrivateVerseDependencies.Add(DependencyInfo.Name);
						}
						Info.PrivateVerseDependencies.UnionWith(DependencyInfo.PublicVerseDependencies); // This is correct, private inherits public
					}
				}
			}

			Info.InProjects.Add(Project);

			return Info;
		}

		private static VersePackageInfo AddPluginRecursively(VersePluginInfo Plugin, Dictionary<string, VersePluginInfo> AllPlugins, Dictionary<string, VersePackageInfo> AllVersePackages, ILogger Logger)
		{
			if (!AllVersePackages.TryGetValue(Plugin.Info.Name, out VersePackageInfo? Info))
			{
				DirectoryReference? VerseDirectory = null;
				if (Plugin.Info.Descriptor.bCanContainVerse)
				{
					DirectoryReference CandidateVerseDirectory = DirectoryReference.Combine(Plugin.Info.Directory, "Content");
					if (UEBuildModuleCPP.IsValidVerseDirectory(CandidateVerseDirectory))
					{
						VerseDirectory = CandidateVerseDirectory;
					}
				}

				Info = new VersePackageInfo(Plugin.Info.Name, Plugin.Info.Descriptor.VersePath, Plugin.Info.Descriptor.VerseScope, Plugin.Info.Descriptor.VerseVersion, VerseDirectory, null);
				AllVersePackages.Add(Info.Name, Info);

				if (VerseDirectory != null && Plugin.Info.Descriptor.VersePath == null)
				{
					Logger.LogError("{PluginFile}: Plugin has associated Verse code but does not specify a VersePath in its .uplugin file.", Plugin.Info.File);
				}

				if (Plugin.Info.Descriptor.Plugins != null)
				{
					foreach (PluginReferenceDescriptor PublicDependency in Plugin.Info.Descriptor.Plugins)
					{
						if (AllPlugins.TryGetValue(PublicDependency.Name, out VersePluginInfo DependencyPlugin))
						{
							VersePackageInfo DependencyInfo = AddPluginRecursively(DependencyPlugin, AllPlugins, AllVersePackages, Logger);
							if (DependencyInfo.VerseDirectory != null)
							{
								Info.PublicVerseDependencies.Add(DependencyInfo.Name);
							}
							Info.PublicVerseDependencies.UnionWith(DependencyInfo.PublicVerseDependencies);
						}
					}
				}

				bool bAnyModuleHasVerse = false;
				bool bAnyModuleIsUnknown = false;
				if (Plugin.Info.Descriptor.Modules != null)
				{
					foreach (ModuleDescriptor DependencyModule in Plugin.Info.Descriptor.Modules)
					{
						string ModulePackageName = $"{Plugin.Info.Name}/{DependencyModule.Name}";
						if (AllVersePackages.TryGetValue(ModulePackageName, out VersePackageInfo? DependencyInfo))
						{
							if (DependencyInfo.VerseDirectory != null)
							{
								Info.PublicVerseDependencies.Add(DependencyInfo.Name);
							}
							Info.PublicVerseDependencies.UnionWith(DependencyInfo.PublicVerseDependencies);
							bAnyModuleHasVerse |= (DependencyInfo.VerseDirectory != null);
						}
						else
						{
							bAnyModuleIsUnknown = true;
						}
					}
				}

				// Report warning if a plugin has no Verse but says it might
				// Suppress warning if any module was not found since in that case we can't really tell for sure
				if (VerseDirectory == null && !bAnyModuleHasVerse && !bAnyModuleIsUnknown && Plugin.Info.Descriptor.bCanContainVerse)
				{
					Logger.LogWarning("{PluginFile}: Plugin specifies \"CanContainVerse\": true, but contains no Verse code.", Plugin.Info.File);
				}

				// Report an error if a plugin says it can't contain Verse, but still enables asset reflection and
				// claims it can have content. This is because a plugin that has asset reflection enabled presumably
				// wants to have an asset manifest generated for it, which is still Verse code, and thus incompatible
				// with the checks around the compiler toolchain that only check if a plugin can ever contain Verse.
				// Rather than putting checks everywhere in the compiler toolchain, we should just catch this plugin
				// mis-configuration earlier.
				if (Plugin.Info.Descriptor.bEnableVerseAssetReflection ?? false)
				{
					if (!Plugin.Info.Descriptor.bCanContainContent)
					{
						Logger.LogWarning("{PluginFile}: Plugin specifies that it cannot contain content, but still enables Verse asset reflection; these settings are incompatible.", Plugin.Info.File);
					}
					if (!Plugin.Info.Descriptor.bCanContainVerse)
					{
						Logger.LogError("{PluginFile}: Plugin specifies that it cannot contain Verse, but it still enables Verse asset reflection; these settings are incompatible.", Plugin.Info.File);
					}
				}
			}

			Info.InProjects.Add(Plugin.OwningProject);

			return Info;
		}

		private static VersePackageInfo AddProject(ProjectFile Project, Dictionary<string, VersePackageInfo> AllVersePackages)
		{
			string ProjectPackageName = Project.ProjectFilePath.GetFileNameWithoutExtension();
			if (!AllVersePackages.TryGetValue(ProjectPackageName, out VersePackageInfo? Info))
			{
				// UE projects must not contain verse code per current convention, so just create a dummy entry for the project for now
				Info = new VersePackageInfo(ProjectPackageName, null, VerseScope.PublicUser, null, null, null);
				Info.InProjects.Add(Project);
				AllVersePackages.Add(Info.Name, Info);
			}

			return Info;
		}

		private ProjectFile? GetProjectFileForTarget(UEBuildTarget ProjectTarget)
		{
			return AllProjectFiles.Find(x => x.BaseDir == ProjectTarget.ProjectDirectory);
		}

		private static bool GenerateVSCodeWorkspace(List<VersePackageInfo> SortedVersePackages, ProjectFile? ProjectFile, ILogger Logger)
		{
			string ProjectName = "All";
			if (ProjectFile != null)
			{
				ProjectName = ProjectFile.ProjectFilePath.GetFileNameWithoutExtension();
			}
			else
			{
				DirectoryReference RootDirectory = Unreal.RootDirectory;

				// We also add the Verse test scripts to the resulting .code-workspace and .vproject files.
				string VerseTestsDirectoryPath = RootDirectory + "/Engine/Programs/VerseTestScriptCmd/Tests";
				if (Directory.Exists(VerseTestsDirectoryPath))
				{
					VersePackageInfo VerseTestsPackage = new("Verse tests", null, VerseScope.InternalAPI, null, new DirectoryReference(VerseTestsDirectoryPath), null)
					{
						VersePath = "/Verse.org/VerseTests"
					};
					SortedVersePackages.Add(VerseTestsPackage);

				}
			}
			bool bAnyPackagesFound = false;

			// Generate and write vproject file
			FileReference VProjectPath = FileReference.Combine(IntermediateProjectFilesPath, "Verse", ProjectName, ProjectName + ".vproject");
			{
				// Generate vproject JSON
				StringWriter Writer = new();
				EpicGames.Core.JsonWriter OutJSON = new(Writer);
				OutJSON.WriteObjectStart();
				{
					OutJSON.WriteArrayStart("packages");
					{
						foreach (VersePackageInfo Package in SortedVersePackages)
						{
							if (ProjectFile == null || Package.InProjects.Contains(ProjectFile))
							{
								bAnyPackagesFound = true;

								OutJSON.WriteObjectStart();
								{
									OutJSON.WriteObjectStart("desc");
									{
										OutJSON.WriteValue("name", Package.Name);
										OutJSON.WriteValue("dirPath", Package.VerseDirectory!.FullName);
										if (Package.Role != VersePackageRole.Source)
										{
											OutJSON.WriteValue("role", Package.Role.ToString());
										}
										OutJSON.WriteObjectStart("settings");
										{
											if (Package.VersePath != null)
											{
												OutJSON.WriteValue("versePath", Package.VersePath);
											}
											if (Package.Scope != VerseScope.PublicUser)
											{
												OutJSON.WriteValue("verseScope", Package.Scope.ToString());
											}
											if (Package.VerseVersion.HasValue)
											{
												OutJSON.WriteValue("verseVersion", Package.VerseVersion.Value);
											}
											OutJSON.WriteArrayStart("dependencyPackages");
											{
												List<string> AllDependencies = Package.PublicVerseDependencies.Union(Package.PrivateVerseDependencies).ToList();
												foreach (string Dependency in AllDependencies)
												{
													OutJSON.WriteValue(Dependency);
												}
											}
											OutJSON.WriteArrayEnd();

											OutJSON.WriteValue("allowExperimental", true);

											if (Package.VniDirectory != null)
											{
												OutJSON.WriteValue("vniDestDir", Package.VniDirectory.FullName);
											}
										}
										OutJSON.WriteObjectEnd();
									}
									OutJSON.WriteObjectEnd();

									OutJSON.WriteValue("readOnly", false);
								}
								OutJSON.WriteObjectEnd();
							}
						}
					}
					OutJSON.WriteArrayEnd();
				}
				OutJSON.WriteObjectEnd();

				// Write vproject to disk
				if (bAnyPackagesFound)
				{
					ProjectFileGenerator.WriteFileIfChanged(VProjectPath.FullName, Writer.ToString(), Logger, new UTF8Encoding());
				}
			}

			// Generate and write VSCode workspace
			if (bAnyPackagesFound)
			{
				// Generate JSON
				StringWriter Writer = new();
				EpicGames.Core.JsonWriter OutJSON = new(Writer);
				OutJSON.WriteObjectStart();
				{
					// Folders
					OutJSON.WriteArrayStart("folders");
					{
						// Write a folder for each Verse package
						foreach (VersePackageInfo Package in SortedVersePackages)
						{
							if (ProjectFile == null || Package.InProjects.Contains(ProjectFile))
							{
								OutJSON.WriteObjectStart();
								{
									OutJSON.WriteValue("name", Package.Name);
									OutJSON.WriteValue("path", Package.VerseDirectory!.FullName);
								}
								OutJSON.WriteObjectEnd();
							}
						}

						// Write folder with vproject for LSP to find
						OutJSON.WriteObjectStart();
						{
							OutJSON.WriteValue("name", "vproject");
							OutJSON.WriteValue("path", VProjectPath.Directory.FullName);
						}
						OutJSON.WriteObjectEnd();
					}
					OutJSON.WriteArrayEnd();

					// Debug settings
					OutJSON.WriteObjectStart("launch");
					{
						OutJSON.WriteValue("version", "0.2.0");
						OutJSON.WriteArrayStart("configurations");
						{
							OutJSON.WriteObjectStart();
							{
								OutJSON.WriteValue("name", "Verse Debug");
								OutJSON.WriteValue("type", "verse");
								OutJSON.WriteValue("request", "attach");
								OutJSON.WriteValue("debugServer", 1961);
							}
							OutJSON.WriteObjectEnd();
						}
						OutJSON.WriteArrayEnd();
					}
					OutJSON.WriteObjectEnd();

					// Exclude non-Verse related UE files from the .code-workspace.
					OutJSON.WriteObjectStart("settings");
					{
						OutJSON.WriteObjectStart("files.exclude");
						{
							OutJSON.WriteValue("**/*.uasset", "true");
							OutJSON.WriteValue("**/*.umap", "true");
							OutJSON.WriteValue("**/*.png", "true");
						}
						OutJSON.WriteObjectEnd();
					}
					OutJSON.WriteObjectEnd();
				}
				OutJSON.WriteObjectEnd();

				// Write to disk
				DirectoryReference ProjectDirectory = ProjectFile != null ? ProjectFile.BaseDir : PrimaryProjectPath;
				string VSCodeWorkspacePath = FileReference.Combine(ProjectDirectory, ProjectName + "-Verse.code-workspace").FullName;
				ProjectFileGenerator.WriteFileIfChanged(VSCodeWorkspacePath, Writer.ToString(), Logger, new UTF8Encoding());
			}

			return bAnyPackagesFound;
		}

		private void GenerateVSCodeWorkspaces(ILogger Logger)
		{
			// When we arrive here, ProjectFileGenerator.GenerateIntelliSenseData()
			// has already collected a database of targets, plugins and modules for us, so all we need to do is harvest it

			// Gather all static Verse packages
			Dictionary<string, VersePackageInfo> AllVersePackages = new();
			foreach (UEBuildTarget Target in BuildTargets.OrderBy(x => x.TargetName))
			{
				ProjectFile? Project = GetProjectFileForTarget(Target);
				if (Project != null)
				{
					foreach (UEBuildBinary Binary in Target.Binaries)
					{
						foreach (UEBuildModule Module in Binary.Modules)
						{
							AddModuleRecursively(Module, Project, AllVersePackages);
						}
					}
				}
			}

			// Gather flat list of all plugins known to all projects
			Dictionary<string, VersePluginInfo> AllPlugins = new();
			foreach (ProjectFile ProjectFile in GeneratedProjectFiles)
			{
				if (ProjectFile.BaseDir != null)
				{
					foreach (PluginInfo Info in Plugins.ReadPluginsFromDirectory(ProjectFile.BaseDir, "Plugins", PluginType.Project))
					{
						AllPlugins[Info.Name] = new VersePluginInfo { Info = Info, OwningProject = ProjectFile };
					}
				}
			}

			// Then, recursively resolve plugin/module dependencies
			foreach (KeyValuePair<string, VersePluginInfo> Plugin in AllPlugins)
			{
				VersePackageInfo ProjectInfo = AddProject(Plugin.Value.OwningProject, AllVersePackages);
				VersePackageInfo PluginInfo = AddPluginRecursively(Plugin.Value, AllPlugins, AllVersePackages, Logger);
				if (PluginInfo.VerseDirectory != null)
				{
					ProjectInfo.PublicVerseDependencies.Add(PluginInfo.Name);
				}
				ProjectInfo.PublicVerseDependencies.UnionWith(PluginInfo.PublicVerseDependencies);
			}

			// Filter out non-Verse modules, and sort alphabetically
			List<VersePackageInfo> SortedVersePackages = AllVersePackages.Values.Where(x => x.VerseDirectory != null).OrderBy(x => x.Name).ToList();

			// Generate and write workspaces for each project
			foreach (ProjectFile ProjectFile in GeneratedProjectFiles)
			{
				GenerateVSCodeWorkspace(SortedVersePackages, ProjectFile, Logger);
			}

			// Generate and write primary vproject
			GenerateVSCodeWorkspace(SortedVersePackages, null, Logger);
		}

		private readonly ConcurrentBag<UEBuildTarget> BuildTargets = new();

	}  // VProjectFileGenerator
}

#endif // #if __VPROJECT_AVAILABLE__
