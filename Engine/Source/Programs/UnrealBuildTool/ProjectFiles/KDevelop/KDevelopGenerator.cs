// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class KDevelopProjectFile : ProjectFile
	{
		public KDevelopProjectFile(FileReference InitFilePath, DirectoryReference BaseDir)
			: base(InitFilePath, BaseDir)
		{
		}
	}

	/// <summary>
	/// KDevelop project file generator implementation
	/// </summary>
	class KDevelopGenerator : ProjectFileGenerator
	{
		public KDevelopGenerator(FileReference? InOnlyGameProject, CSharpProjectCache CSharpProjCache)
			: base(InOnlyGameProject, CSharpProjCache)
		{
		}

		/// File extension for project files we'll be generating (e.g. ".vcxproj")
		public override string ProjectFileExtension => ".kdev4";

		protected override bool WritePrimaryProjectFile(ProjectFile? UBTProject, PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			bool bSuccess = true;
			return bSuccess;
		}

		/// <summary>
		/// Write the primare $ProjectName.kdev4 project file, the one that should be opened when loading the project
		/// into KDevelop
		/// </summary>
		/// <param name="FileContent">File content.</param>
		/// <param name="Name">Name.</param>
		private static void WriteKDevPrimaryProjectSection(ref StringBuilder FileContent, string Name)
		{
			FileContent.Append("[Project]\n");
			FileContent.Append("Manager=KDevCustomBuildSystem\n");
			FileContent.Append("Name=");
			FileContent.Append(Name);
			FileContent.Append('\n');
		}

		/// <summary>
		/// The bash shell used to run the build tools, as a file:// URL. KDevelop's custom build
		/// system stores the tool Executable as a URL (like BuildDir) and runs it directly without
		/// searching PATH, so it must be an absolute path expressed as a URL. A bare "bash" - or
		/// even a plain absolute path like "/usr/bin/bash" - is read as an invalid relative URL,
		/// producing an empty command and the "No command given for custom build tool" error.
		/// /usr/bin/env does not help either: it needs PATH to find bash, which KDevelop's stripped
		/// build environment does not provide. So resolve bash's real location on this machine (via
		/// PATH at generation time) and emit it as file://abs_path, with /bin/bash as a fallback.
		/// </summary>
		private static readonly string ShellExecutable = "file://" + ResolveShellPath();

		private static string ResolveShellPath()
		{
			string? PathValue = Environment.GetEnvironmentVariable("PATH");
			if (PathValue != null)
			{
				foreach (string SearchDirectory in PathValue.Split(Path.PathSeparator))
				{
					string Candidate = Path.Combine(SearchDirectory, "bash");
					if (File.Exists(Candidate))
					{
						return Candidate;
					}
				}
			}
			return "/bin/bash";
		}

		/// <summary>
		/// Write the Command Sub section for .kdev4/$ProjectName.kdev4 file
		/// </summary>
		/// <param name="FileContent">File content.</param>
		/// <param name="TargetName">Target name.</param>
		/// <param name="ConfName">Conf name.</param>
		/// <param name="BuildConfigIndex">Build config index.</param>
		/// <param name="Type">Type.</param>
		private void WriteCommandSubSection(ref StringBuilder FileContent, string TargetName, string ConfName, int BuildConfigIndex, int Type)
		{
			string ToolType = "";
			string Executable = ShellExecutable;
			string ProjectCmdArg = "";
			string BuildCommand = "Engine/Build/BatchFiles/Linux/Build.sh";

			// When generating for a specific .uproject, every build/clean command must pass
			// -project so UBT can find the project's target rules; without it a standalone
			// target fails with "Couldn't find target rules file for target". This used to be
			// gated on TargetName == GameProjectName, which never matched for a foreign project
			// generated against a source-built engine, so no command ever got -project.
			if (OnlyGameProject != null)
			{
				ProjectCmdArg = " -project=\"" + OnlyGameProject.FullName + "\"";

				if (TargetName == (GameProjectName + "Editor"))
				{
					ProjectCmdArg = " -editorrecompile" + ProjectCmdArg;
				}

				if (Type == 1)
				{
					// Configure regenerates the KDevelop project files for this .uproject.
					ProjectCmdArg = " -makefile -kdevelopfile " + ProjectCmdArg + " -game -engine ";
				}
			}
			else if (Type == 1)
			{
				// Engine-only generation: Configure just regenerates the project files.
				BuildCommand = "./GenerateProjectFiles.sh";
			}

			if (Type == 0)
			{
				ToolType = "Build";
			}
			else if (Type == 1)
			{
				ToolType = "Configure";
			}
			else if (Type == 3)
			{
				ToolType = "Clean";
				ConfName += " -clean";
			}

			FileContent.Append(String.Format("[CustomBuildSystem][BuildConfig{0}][Tool{1}]\n", BuildConfigIndex, ToolType));
			FileContent.Append(String.Format("Arguments={0} {1} {2} Linux {3}\n", BuildCommand, ProjectCmdArg, TargetName, ConfName));
			FileContent.Append("Enabled=true\n");
			FileContent.Append("Environment=\n");
			FileContent.Append(String.Format("Executable={0}\n", Executable));
			FileContent.Append(String.Format("Type={0}\n\n", Type));

		}

		/// <summary>
		/// Writes the Install and Prune tool entries for a build configuration. UnrealBuildTool
		/// does not use these, but KDevelop's custom build system expects every configuration to
		/// define all five tool types (Build=0, Configure=1, Install=2, Clean=3, Prune=4). If any
		/// are missing, KDevelop treats the configuration as incomplete and the build action
		/// reports "No command given for custom build tool". They are written disabled and empty.
		/// </summary>
		/// <param name="FileContent">File content.</param>
		/// <param name="BuildConfigIndex">Build config index.</param>
		private static void WriteUnusedTools(ref StringBuilder FileContent, int BuildConfigIndex)
		{
			FileContent.Append(String.Format("[CustomBuildSystem][BuildConfig{0}][ToolInstall]\n", BuildConfigIndex));
			FileContent.Append("Arguments=\nEnabled=false\nEnvironment=\nExecutable=\nType=2\n\n");

			FileContent.Append(String.Format("[CustomBuildSystem][BuildConfig{0}][ToolPrune]\n", BuildConfigIndex));
			FileContent.Append("Arguments=\nEnabled=false\nEnvironment=\nExecutable=\nType=4\n\n");
		}

		/// <summary>
		///  Write the Command section for a .kdev4/$ProjectName.kdev4 file.
		/// </summary>
		/// <param name="FileContent">File content.</param>
		private void WriteCommandSection(ref StringBuilder FileContent)
		{
			int BuildConfigIndex = 1;

			string UnrealRootPath = Unreal.RootDirectory.FullName;
			FileContent.Append("[CustomBuildSystem]\n");
			FileContent.Append("CurrentConfiguration=BuildConfig0\n\n"); //

			// The Basics to get up and running with the editor: a single out-of-the-box build
			// via UAT's BuildEditor, which produces the editor plus ShaderCompileWorker and
			// Lightmass in one step. This avoids depending on a generated Makefile (which
			// -KDevelopfile does not produce) and targets the supplied .uproject.
			string BuildMeFirstProject = OnlyGameProject != null ? " -project=\"" + OnlyGameProject.FullName + "\"" : "";

			FileContent.Append(String.Format("[CustomBuildSystem][BuildConfig0]\nBuildDir=file://{0}\n", UnrealRootPath));

			FileContent.Append("Title=BuildMeFirst\n\n");
			FileContent.Append("[CustomBuildSystem][BuildConfig0][ToolBuild]\n");
			FileContent.Append(String.Format("Arguments=Engine/Build/BatchFiles/RunUAT.sh BuildEditor{0}\n", BuildMeFirstProject));
			FileContent.Append("Enabled=true\n");
			FileContent.Append("Environment=\n");
			FileContent.Append(String.Format("Executable={0}\n", ShellExecutable));
			FileContent.Append("Type=0\n\n");

			FileContent.Append("[CustomBuildSystem][BuildConfig0][ToolClean]\n");
			FileContent.Append(String.Format("Arguments=Engine/Build/BatchFiles/RunUAT.sh BuildEditor{0} -clean\n", BuildMeFirstProject));
			FileContent.Append("Enabled=true\n");
			FileContent.Append("Environment=\n");
			FileContent.Append(String.Format("Executable={0}\n", ShellExecutable));
			FileContent.Append("Type=3\n\n");

			FileContent.Append("[CustomBuildSystem][BuildConfig0][ToolConfigure]\n");
			FileContent.Append("Arguments=./GenerateProjectFiles.sh\n");
			FileContent.Append("Enabled=true\n");
			FileContent.Append("Environment=\n");
			FileContent.Append(String.Format("Executable={0}\n", ShellExecutable));
			FileContent.Append("Type=1\n\n");

			WriteUnusedTools(ref FileContent, 0);

			// Collect every (target, configuration) pair and sort by title so the generated file
			// is deterministic and readable. KDevelop sorts its own build-configuration dropdown by
			// group name regardless, so this does not control the displayed order; the usable-list
			// win comes from the -game target trimming above.
			List<(string Title, string TargetName, string ConfName)> Configs = new List<(string, string, string)>();

			foreach (ProjectFile Project in GeneratedProjectFiles)
			{
				foreach (ProjectTarget TargetFile in Project.ProjectTargets.OfType<ProjectTarget>())
				{
					if (TargetFile.TargetFilePath == null)
					{
						continue;
					}

					// With -game (single-game generation) only emit configurations for that project's
					// own targets. Emitting one per engine target (1000+) makes KDevelop's build-
					// configuration dropdown - which it sorts by group name, not title, and which has
					// no search - effectively unusable. Without -game the full target list is emitted
					// (matching the other generators) for those who need it.
					if (bGeneratingGameProjectFiles && OnlyGameProject != null && !TargetFile.TargetFilePath.IsUnderDirectory(OnlyGameProject.Directory))
					{
						continue;
					}

					string TargetName = TargetFile.TargetFilePath.GetFileNameWithoutAnyExtensions();

					foreach (UnrealTargetConfiguration CurConfiguration in (UnrealTargetConfiguration[])Enum.GetValues(typeof(UnrealTargetConfiguration)))
					{
						if (CurConfiguration != UnrealTargetConfiguration.Unknown && CurConfiguration != UnrealTargetConfiguration.Development)
						{
							if (InstalledPlatformInfo.IsValidConfiguration(CurConfiguration, EProjectType.Code))
							{
								string ConfName = Enum.GetName(typeof(UnrealTargetConfiguration), CurConfiguration)!;
								Configs.Add((String.Format("{0}-Linux-{1}", TargetName, ConfName), TargetName, ConfName));
							}
						}
					}

					// The Development configuration keeps the bare target name as its title.
					Configs.Add((TargetName, TargetName, "Development"));
				}
			}

			Configs.Sort((First, Second) => String.Compare(First.Title, Second.Title, StringComparison.Ordinal));

			foreach ((string Title, string TargetName, string ConfName) in Configs)
			{
				FileContent.Append(String.Format("[CustomBuildSystem][BuildConfig{0}]\nBuildDir=file://{1}\n", BuildConfigIndex, UnrealRootPath));
				FileContent.Append(String.Format("Title={0}\n\n", Title));
				WriteCommandSubSection(ref FileContent, TargetName, ConfName, BuildConfigIndex, 0);
				WriteCommandSubSection(ref FileContent, TargetName, ConfName, BuildConfigIndex, 1);
				WriteCommandSubSection(ref FileContent, TargetName, ConfName, BuildConfigIndex, 3);
				WriteUnusedTools(ref FileContent, BuildConfigIndex);
				BuildConfigIndex++;
			}
		}

		/// <summary>
		/// Converts a UBT-supplied include path into an absolute path rooted at the engine
		/// directory, matching the layout KDevelop expects in the project config.
		/// </summary>
		/// <param name="KDevelopProject">The project the path belongs to.</param>
		/// <param name="CurPath">The include path as emitted by UBT (may be absolute or relative).</param>
		/// <returns>Absolute include path.</returns>
		private static string ResolveIncludePath(KDevelopProjectFile KDevelopProject, string CurPath)
		{
			string FullProjectPath = ProjectFileGenerator.PrimaryProjectPath.FullName;

			// A path already outside the project tree is taken as-is.
			if (CurPath.StartsWith('/') && !CurPath.StartsWith(FullProjectPath, StringComparison.Ordinal))
			{
				return CurPath;
			}

			string FullPath = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(KDevelopProject.ProjectFilePath.FullName)!, CurPath));
			FullPath = Utils.MakePathRelativeTo(FullPath, FullProjectPath);
			FullPath = FullPath.TrimEnd('/');
			FullPath = Path.Combine(Unreal.RootDirectory.FullName, FullPath);
			return FullPath;
		}

		/// <summary>
		/// Writes the Custom Defines And Includes section to the developer .kdev4 file.
		/// This is the section the kdevdefinesandincludesmanager plugin reads so the
		/// clang-based parser can resolve engine headers and macros; the include and
		/// define lists used to be dumped into Includes.txt/Defines.txt files that
		/// KDevelop never read.
		/// </summary>
		/// <param name="FileContent">File content.</param>
		/// <param name="Logger">Logger for output</param>
		private void WriteCustomDefinesAndIncludesSection(ref StringBuilder FileContent, ILogger Logger)
		{
			List<string> IncludeDirectories = new List<string>();
			List<string> DefineHolder = new List<string>();

			foreach (ProjectFile CurProject in GeneratedProjectFiles)
			{
				KDevelopProjectFile? KDevelopProject = CurProject as KDevelopProjectFile;
				if (KDevelopProject == null)
				{
					Logger.LogInformation("KDevelopProject == null");
					continue;
				}

				foreach (string CurPath in KDevelopProject.IntelliSenseIncludeSearchPaths)
				{
					IncludeDirectories.Add(ResolveIncludePath(KDevelopProject, CurPath));
				}

				foreach (string CurPath in KDevelopProject.IntelliSenseSystemIncludeSearchPaths)
				{
					IncludeDirectories.Add(ResolveIncludePath(KDevelopProject, CurPath));
				}

				foreach (string CurDefine in KDevelopProject.IntelliSensePreprocessorDefinitions)
				{
					SplitDefinitionAndValue(CurDefine, out string Key, out string Value);
					// Valueless defines are written as "KEY=" so the line stays valid KConfig.
					DefineHolder.Add(String.Format("{0}={1}", Key, Value));
				}
			}

			IncludeDirectories = IncludeDirectories.Distinct().ToList();
			DefineHolder = DefineHolder.Distinct().ToList();

			// Path=. applies these includes and defines to the whole project tree.
			FileContent.Append("[CustomDefinesAndIncludes][ProjectPath0]\n");
			FileContent.Append("Path=.\n\n");

			// Includes are stored as a 1-based numbered list under the Includes group.
			FileContent.Append("[CustomDefinesAndIncludes][ProjectPath0][Includes]\n");
			int IncludeIndex = 1;
			foreach (string CurPath in IncludeDirectories)
			{
				FileContent.Append(String.Format("{0}={1}\n", IncludeIndex, CurPath));
				IncludeIndex++;
			}
			FileContent.Append('\n');

			// Defines are stored as KEY=VALUE pairs under the Defines group.
			FileContent.Append("[CustomDefinesAndIncludes][ProjectPath0][Defines]\n");
			foreach (string Def in DefineHolder)
			{
				FileContent.Append(Def);
				FileContent.Append('\n');
			}
			FileContent.Append('\n');
		}

		/// <summary>
		/// Splits the definition text into macro name and value (if any).
		/// </summary>
		/// <param name="Definition">Definition text</param>
		/// <param name="Key">Out: The definition name</param>
		/// <param name="Value">Out: The definition value or null if it has none</param>
		/// <returns>Pair representing macro name and value.</returns>
		private static void SplitDefinitionAndValue(string Definition, out string Key, out string Value)
		{
			int EqualsIndex = Definition.IndexOf('=', StringComparison.Ordinal);
			if (EqualsIndex >= 0)
			{
				Key = Definition.Substring(0, EqualsIndex);
				Value = Definition.Substring(EqualsIndex + 1);
			}
			else
			{
				Key = Definition;
				Value = "";
			}
		}

		/// <summary>
		/// Excludes list in one big ugly list.
		/// </summary>
		/// <param name="FileContent">File content.</param>
		private static void WriteExcludeSection(ref StringBuilder FileContent)
		{
			// Default excludes list with Engine/Intermediate, *PCH.h, and *.gch added to the exclude list.
			// Filters 30-32 exclude the non-source build-output folders (Binaries, Saved,
			// DerivedDataCache) at any depth so KDevelop's file manager does not descend into
			// them; without this the import walks the entire built workspace on the main thread
			// and KDevelop appears to hang. Source folders (including any with a .uproject) are
			// deliberately left in, matching what Visual Studio surfaces.
			FileContent.Append("[Filters]\nsize=33\n\n[Filters][0]\ninclusive=0\npattern=.*\ntargets=3\n\n" +
				"[Filters][1]\ninclusive=0\npattern=.git\ntargets=2\n\n[Filters][10]\ninclusive=0\npattern=*.o\ntargets=1\n\n" +
				"[Filters][11]\ninclusive=0\npattern=*.a\ntargets=1\n\n[Filters][12]\ninclusive=0\npattern=*.so\ntargets=1\n\n" +
				"[Filters][13]\ninclusive=0\npattern=*.so.*\ntargets=1\n\n[Filters][14]\ninclusive=0\npattern=moc_*.cpp\ntargets=1\n\n" +
				"[Filters][15]\ninclusive=0\npattern=*.moc\ntargets=1\n\n[Filters][16]\ninclusive=0\npattern=ui_*.h\ntargets=1\n\n" +
				"[Filters][17]\ninclusive=0\npattern=qrc_*.cpp\ntargets=1\n\n[Filters][18]\ninclusive=0\npattern=*~\ntargets=1\n\n" +
				"[Filters][19]\ninclusive=0\npattern=*.orig\ntargets=1\n\n[Filters][2]\ninclusive=0\npattern=CVS\ntargets=2\n\n" +
				"[Filters][20]\ninclusive=0\npattern=.*.kate-swp\ntargets=1\n\n[Filters][21]\ninclusive=0\npattern=.*.swp\ntargets=1\n\n" +
				"[Filters][22]\ninclusive=0\npattern=*.pyc\ntargets=1\n\n[Filters][23]\ninclusive=0\npattern=*.pyo\ntargets=1\n\n" +
				"[Filters][24]\ninclusive=0\npattern=Engine/Intermediate\ntargets=2\n\n[Filters][25]\ninclusive=0\npattern=*PCH.h\ntargets=1\n\n" +
				"[Filters][26]\ninclusive=0\npattern=*.gch\ntargets=1\n\n[Filters][27]\ninclusive=0\npattern=*.generated.h\ntargets=1\n\n" +
				"[Filters][28]\ninclusive=0\npattern=Intermediate\ntargets=2\n\n[Filters][3]\ninclusive=0\npattern=.svn\ntargets=2\n\n" +
				"[Filters][4]\ninclusive=0\npattern=_svn\ntargets=2\n\n[Filters][5]\ninclusive=0\npattern=SCCS\ntargets=2\n\n" +
				"[Filters][6]\ninclusive=0\npattern=_darcs\ntargets=2\n\n[Filters][7]\ninclusive=0\npattern=.hg\ntargets=2\n\n" +
				"[Filters][8]\ninclusive=0\npattern=.bzr\ntargets=2\n\n[Filters][9]\ninclusive=0\npattern=__pycache__\ntargets=2\n\n" +
				"[Filters][29]\ninclusive=0\npattern=Engine/Source/ThirdParty\ntargets=2\n\n" +
				"[Filters][30]\ninclusive=0\npattern=Binaries\ntargets=2\n\n[Filters][31]\ninclusive=0\npattern=Saved\ntargets=2\n\n" +
				"[Filters][32]\ninclusive=0\npattern=DerivedDataCache\ntargets=2\n\n");

		}

		/// Simple Place to call all the Write*Section functions.
		private bool WriteKDevelopPro(ILogger Logger)
		{
			// RAKE! Take one KDevelopProjectFileContent and pass
			// it through each function that writes out the sections.
			StringBuilder KDevelopFileContent = new StringBuilder();
			StringBuilder KDevelopPrimaryFileContent = new StringBuilder();

			// KDevelop opens a project by pointing it at a DIRECTORY and importing that
			// directory's whole source tree; it then looks for <Dir>/<Dir>.kdev4. Visual Studio
			// instead opens a .sln FILE that can reference a .uproject living elsewhere, so VS
			// writes its solution at the engine root and just points commands at the project.
			// That model is fatal for KDevelop: rooting at the engine workspace makes it import
			// the entire engine (and game) tree and hang. So when a game project is supplied,
			// write the KDevelop project INTO the .uproject's directory and root the import there.
			// The build commands and include paths still reference the engine by absolute path,
			// so building and header navigation keep working while the import stays small.
			DirectoryReference OutputDirectory = OnlyGameProject?.Directory ?? PrimaryProjectPath;

			// The project file (and the matching developer file under .kdev4/) must be named
			// after the directory, otherwise KDevelop ignores it and re-imports the tree as a
			// fresh, unfiltered project. The displayed project name is kept consistent with that
			// directory rather than PrimaryProjectName (which is the engine workspace name).
			string KDevelopProjectName = OutputDirectory.GetDirectoryName();
			string FileName = KDevelopProjectName + ".kdev4";

			WriteKDevPrimaryProjectSection(ref KDevelopPrimaryFileContent, KDevelopProjectName);

			// File filters are project-wide policy and must live in the shared project file
			// (the one KDevelop reads when opening the directory). The project-filter plugin
			// does not pick them up from the developer file, so if they go there the import is
			// never pruned and KDevelop walks/watches the entire built tree (millions of dirs).
			WriteExcludeSection(ref KDevelopPrimaryFileContent);

			// The developer file holds the build system and the defines/includes the clang
			// parser reads. Both go into .kdev4/$ProjectName.kdev4.
			WriteCommandSection(ref KDevelopFileContent);
			WriteCustomDefinesAndIncludesSection(ref KDevelopFileContent, Logger);

			// Write the primary kdev file into the project directory (the .uproject's folder
			// for a game project, otherwise the engine root for an engine-only generation).
			string FullPrimaryProjectPath = Path.Combine(OutputDirectory.FullName, ".kdev4/");

			if (!Directory.Exists(FullPrimaryProjectPath))
			{
				Directory.CreateDirectory(FullPrimaryProjectPath);
			}

			string FullKDevelopPrimaryFileName = Path.Combine(OutputDirectory.FullName, FileName);
			string FullKDevelopFileName = Path.Combine(FullPrimaryProjectPath, FileName);

			return WriteFileIfChanged(FullKDevelopPrimaryFileName, KDevelopPrimaryFileContent.ToString(), Logger) &&
			WriteFileIfChanged(FullKDevelopFileName, KDevelopFileContent.ToString(), Logger);
		}

		/// ProjectFileGenerator interface
		//protected override bool WritePrimaryProjectFile( ProjectFile UBTProject )
		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			return WriteKDevelopPro(Logger);
		}

		/// ProjectFileGenerator interface
		/// <summary>
		/// Allocates a generator-specific project file object
		/// </summary>
		/// <param name="InitFilePath">Path to the project file</param>
		/// <param name="BaseDir">The base directory for files within this project</param>
		/// <returns>The newly allocated project file object</returns>
		protected override ProjectFile AllocateProjectFile(FileReference InitFilePath, DirectoryReference BaseDir)
		{
			return new KDevelopProjectFile(InitFilePath, BaseDir);
		}

		/// ProjectFileGenerator interface
		public override void CleanProjectFiles(DirectoryReference InPrimaryProjectDirectory, string InPrimaryProjectName, DirectoryReference InIntermediateProjectFilesDirectory, ILogger Logger)
		{
		}
	}
}
