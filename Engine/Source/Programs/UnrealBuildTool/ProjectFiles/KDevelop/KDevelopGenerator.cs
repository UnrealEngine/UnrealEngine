// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class KDevelopProjectFile : ProjectFile
	{
		public KDevelopProjectFile(FileReference initFilePath, DirectoryReference baseDir)
			: base(initFilePath, baseDir)
		{
		}
	}

	/// <summary>
	/// KDevelop project file generator implementation
	/// </summary>
	class KDevelopGenerator : ProjectFileGenerator
	{
		public KDevelopGenerator(FileReference? inOnlyGameProject, CSharpProjectCache csharpProjCache)
			: base(inOnlyGameProject, csharpProjCache)
		{
		}

		/// File extension for project files we'll be generating (e.g. ".vcxproj")
		public override string ProjectFileExtension => ".kdev4";

		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			bool success = true;
			return success;
		}

		/// <summary>
		/// Write the primare $ProjectName.kdev4 project file, the one that should be opened when loading the project
		/// into KDevelop
		/// </summary>
		/// <param name="fileContent">File content.</param>
		/// <param name="name">Name.</param>
		private static void WriteKDevPrimaryProjectSection(ref StringBuilder fileContent, string name)
		{
			fileContent.Append("[Project]\n");
			fileContent.Append("Manager=KDevCustomBuildSystem\n");
			fileContent.Append("Name=");
			fileContent.Append(name);
			fileContent.Append('\n');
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
		private static readonly string s_shellExecutable = "file://" + ResolveShellPath();

		private static string ResolveShellPath()
		{
			string? pathValue = Environment.GetEnvironmentVariable("PATH");
			if (pathValue != null)
			{
				foreach (string searchDirectory in pathValue.Split(Path.PathSeparator))
				{
					string candidate = Path.Combine(searchDirectory, "bash");
					if (File.Exists(candidate))
					{
						return candidate;
					}
				}
			}
			return "/bin/bash";
		}

		/// <summary>
		/// Write the Command Sub section for .kdev4/$ProjectName.kdev4 file
		/// </summary>
		/// <param name="fileContent">File content.</param>
		/// <param name="targetName">Target name.</param>
		/// <param name="configuration">Configuration.</param>
		/// <param name="buildConfigIndex">Build config index.</param>
		/// <param name="type">Type.</param>
		private void WriteCommandSubSection(ref StringBuilder fileContent, string targetName, UnrealTargetConfiguration configuration, int buildConfigIndex, int type)
		{
			string toolType = "";
			string executable = s_shellExecutable;
			string projectCmdArg = "";
			string buildCommand = GetLinuxScriptPath(BuildScriptKind.Build);
			string arguments = BuildScriptArguments.GetTargetArguments(targetName, UnrealTargetPlatform.Linux, configuration);

			// When generating for a specific .uproject, every build/clean command must pass
			// -project so UBT can find the project's target rules; without it a standalone
			// target fails with "Couldn't find target rules file for target". This used to be
			// gated on TargetName == GameProjectName, which never matched for a foreign project
			// generated against a source-built engine, so no command ever got -project.
			if (OnlyGameProject != null)
			{
				projectCmdArg = " -project=\"" + OnlyGameProject.FullName + "\"";

				if (targetName == (GameProjectName + "Editor"))
				{
					projectCmdArg = " -editorrecompile" + projectCmdArg;
				}

				if (type == 1)
				{
					// Configure regenerates the KDevelop project files for this .uproject.
					projectCmdArg = " -makefile -kdevelopfile " + projectCmdArg + " -game -engine ";
				}
			}
			else if (type == 1)
			{
				// Engine-only generation: Configure just regenerates the project files.
				buildCommand = "./GenerateProjectFiles.sh";
			}

			if (type == 0)
			{
				toolType = "Build";
			}
			else if (type == 1)
			{
				toolType = "Configure";
			}
			else if (type == 3)
			{
				toolType = "Clean";
				arguments += " " + BuildScriptArguments.GetFlagArguments(BuildScriptFlags.Clean);
			}

			fileContent.Append(String.Format("[CustomBuildSystem][BuildConfig{0}][Tool{1}]\n", buildConfigIndex, toolType));
			fileContent.Append(String.Format("Arguments={0} {1} {2}\n", buildCommand, projectCmdArg, arguments));
			fileContent.Append("Enabled=true\n");
			fileContent.Append("Environment=\n");
			fileContent.Append(String.Format("Executable={0}\n", executable));
			fileContent.Append(String.Format("Type={0}\n\n", type));

		}

		/// <summary>
		/// Gets a script of the Linux host
		/// </summary>
		/// <param name="kind">Kind of script</param>
		/// <returns>The path of the script relative to the root directory, with '/' separators</returns>
		private static string GetLinuxScriptPath(BuildScriptKind kind)
		{
			return Utils.CleanDirectorySeparators(BuildScriptResolver.GetScript(kind, UnrealTargetPlatform.Linux).MakeRelativeTo(Unreal.RootDirectory), '/');
		}

		/// <summary>
		/// Writes the Install and Prune tool entries for a build configuration. UnrealBuildTool
		/// does not use these, but KDevelop's custom build system expects every configuration to
		/// define all five tool types (Build=0, Configure=1, Install=2, Clean=3, Prune=4). If any
		/// are missing, KDevelop treats the configuration as incomplete and the build action
		/// reports "No command given for custom build tool". They are written disabled and empty.
		/// </summary>
		/// <param name="fileContent">File content.</param>
		/// <param name="buildConfigIndex">Build config index.</param>
		private static void WriteUnusedTools(ref StringBuilder fileContent, int buildConfigIndex)
		{
			fileContent.Append(String.Format("[CustomBuildSystem][BuildConfig{0}][ToolInstall]\n", buildConfigIndex));
			fileContent.Append("Arguments=\nEnabled=false\nEnvironment=\nExecutable=\nType=2\n\n");

			fileContent.Append(String.Format("[CustomBuildSystem][BuildConfig{0}][ToolPrune]\n", buildConfigIndex));
			fileContent.Append("Arguments=\nEnabled=false\nEnvironment=\nExecutable=\nType=4\n\n");
		}

		/// <summary>
		///  Write the Command section for a .kdev4/$ProjectName.kdev4 file.
		/// </summary>
		/// <param name="fileContent">File content.</param>
		private void WriteCommandSection(ref StringBuilder fileContent)
		{
			int buildConfigIndex = 1;

			string unrealRootPath = Unreal.RootDirectory.FullName;
			fileContent.Append("[CustomBuildSystem]\n");
			fileContent.Append("CurrentConfiguration=BuildConfig0\n\n"); //

			// The Basics to get up and running with the editor: a single out-of-the-box build
			// via UAT's BuildEditor, which produces the editor plus ShaderCompileWorker and
			// Lightmass in one step. This avoids depending on a generated Makefile (which
			// -KDevelopfile does not produce) and targets the supplied .uproject.
			string buildMeFirstProject = OnlyGameProject != null ? " -project=\"" + OnlyGameProject.FullName + "\"" : "";
			string runUatScript = GetLinuxScriptPath(BuildScriptKind.RunUAT);

			fileContent.Append(String.Format("[CustomBuildSystem][BuildConfig0]\nBuildDir=file://{0}\n", unrealRootPath));

			fileContent.Append("Title=BuildMeFirst\n\n");
			fileContent.Append("[CustomBuildSystem][BuildConfig0][ToolBuild]\n");
			fileContent.Append(String.Format("Arguments={0} BuildEditor{1}\n", runUatScript, buildMeFirstProject));
			fileContent.Append("Enabled=true\n");
			fileContent.Append("Environment=\n");
			fileContent.Append(String.Format("Executable={0}\n", s_shellExecutable));
			fileContent.Append("Type=0\n\n");

			fileContent.Append("[CustomBuildSystem][BuildConfig0][ToolClean]\n");
			fileContent.Append(String.Format("Arguments={0} BuildEditor{1} -clean\n", runUatScript, buildMeFirstProject));
			fileContent.Append("Enabled=true\n");
			fileContent.Append("Environment=\n");
			fileContent.Append(String.Format("Executable={0}\n", s_shellExecutable));
			fileContent.Append("Type=3\n\n");

			fileContent.Append("[CustomBuildSystem][BuildConfig0][ToolConfigure]\n");
			fileContent.Append("Arguments=./GenerateProjectFiles.sh\n");
			fileContent.Append("Enabled=true\n");
			fileContent.Append("Environment=\n");
			fileContent.Append(String.Format("Executable={0}\n", s_shellExecutable));
			fileContent.Append("Type=1\n\n");

			WriteUnusedTools(ref fileContent, 0);

			// Collect every (target, configuration) pair and sort by title so the generated file
			// is deterministic and readable. KDevelop sorts its own build-configuration dropdown by
			// group name regardless, so this does not control the displayed order; the usable-list
			// win comes from the -game target trimming above.
			List<(string Title, string TargetName, UnrealTargetConfiguration Configuration)> configs = [];

			// With -game (single-game generation) only emit configurations for that project's
			// own targets. Emitting one per engine target (1000+) makes KDevelop's build-
			// configuration dropdown - which it sorts by group name, not title, and which has
			// no search - effectively unusable. Without -game the full target list is emitted
			// (matching the other generators) for those who need it.
			List<ProjectTarget> targets = [.. GeneratedProjectFiles.SelectMany(project => project.ProjectTargets.OfType<ProjectTarget>()).Where(target => target.TargetFilePath != null && (!GeneratingGameProjectFiles || OnlyGameProject == null || target.TargetFilePath.IsUnderDirectory(OnlyGameProject.Directory)))];

			foreach (ProjectTargetMatrixEntry entry in ProjectTargetMatrix.Enumerate(ProjectTargetMatrixPolicy.CustomTargets, ProjectTargetMatrix.DevelopmentLastConfigurations, [UnrealTargetPlatform.Linux], targets))
			{
				string targetName = entry.Target.Name;

				// The Development configuration keeps the bare target name as its title.
				string title = entry.Configuration == UnrealTargetConfiguration.Development ? targetName : String.Format("{0}-Linux-{1}", targetName, entry.Configuration);
				configs.Add((title, targetName, entry.Configuration));
			}

			configs.Sort((first, second) => String.Compare(first.Title, second.Title, StringComparison.Ordinal));

			foreach ((string title, string targetName, UnrealTargetConfiguration configuration) in configs)
			{
				fileContent.Append(String.Format("[CustomBuildSystem][BuildConfig{0}]\nBuildDir=file://{1}\n", buildConfigIndex, unrealRootPath));
				fileContent.Append(String.Format("Title={0}\n\n", title));
				WriteCommandSubSection(ref fileContent, targetName, configuration, buildConfigIndex, 0);
				WriteCommandSubSection(ref fileContent, targetName, configuration, buildConfigIndex, 1);
				WriteCommandSubSection(ref fileContent, targetName, configuration, buildConfigIndex, 3);
				WriteUnusedTools(ref fileContent, buildConfigIndex);
				buildConfigIndex++;
			}
		}

		/// <summary>
		/// Converts a UBT-supplied include path into an absolute path rooted at the engine
		/// directory, matching the layout KDevelop expects in the project config.
		/// </summary>
		/// <param name="kdevelopProject">The project the path belongs to.</param>
		/// <param name="curPath">The include path as emitted by UBT (may be absolute or relative).</param>
		/// <returns>Absolute include path.</returns>
		private static string ResolveIncludePath(KDevelopProjectFile kdevelopProject, string curPath)
		{
			string fullProjectPath = ProjectFileGenerator.PrimaryProjectPath.FullName;

			// A path already outside the project tree is taken as-is.
			if (curPath.StartsWith('/') && !curPath.StartsWith(fullProjectPath, StringComparison.Ordinal))
			{
				return curPath;
			}

			string fullPath = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(kdevelopProject.ProjectFilePath.FullName)!, curPath));
			fullPath = Utils.MakePathRelativeTo(fullPath, fullProjectPath);
			fullPath = fullPath.TrimEnd('/');
			fullPath = Path.Combine(Unreal.RootDirectory.FullName, fullPath);
			return fullPath;
		}

		/// <summary>
		/// Writes the Custom Defines And Includes section to the developer .kdev4 file.
		/// This is the section the kdevdefinesandincludesmanager plugin reads so the
		/// clang-based parser can resolve engine headers and macros; the include and
		/// define lists used to be dumped into Includes.txt/Defines.txt files that
		/// KDevelop never read.
		/// </summary>
		/// <param name="fileContent">File content.</param>
		/// <param name="logger">Logger for output</param>
		private void WriteCustomDefinesAndIncludesSection(ref StringBuilder fileContent, ILogger logger)
		{
			List<string> includeDirectories = [];
			List<string> defineHolder = [];

			foreach (ProjectFile curProject in GeneratedProjectFiles)
			{
				KDevelopProjectFile? kdevelopProject = curProject as KDevelopProjectFile;
				if (kdevelopProject == null)
				{
					logger.LogInformation("KDevelopProject == null");
					continue;
				}

				foreach (string curPath in kdevelopProject.IntelliSenseIncludeSearchPaths)
				{
					includeDirectories.Add(ResolveIncludePath(kdevelopProject, curPath));
				}

				foreach (string curPath in kdevelopProject.IntelliSenseSystemIncludeSearchPaths)
				{
					includeDirectories.Add(ResolveIncludePath(kdevelopProject, curPath));
				}

				foreach (string curDefine in kdevelopProject.IntelliSensePreprocessorDefinitions)
				{
					SplitDefinitionAndValue(curDefine, out string key, out string value);
					// Valueless defines are written as "KEY=" so the line stays valid KConfig.
					defineHolder.Add(String.Format("{0}={1}", key, value));
				}
			}

			includeDirectories = [.. includeDirectories.Distinct()];
			defineHolder = [.. defineHolder.Distinct()];

			// Path=. applies these includes and defines to the whole project tree.
			fileContent.Append("[CustomDefinesAndIncludes][ProjectPath0]\n");
			fileContent.Append("Path=.\n\n");

			// Includes are stored as a 1-based numbered list under the Includes group.
			fileContent.Append("[CustomDefinesAndIncludes][ProjectPath0][Includes]\n");
			int includeIndex = 1;
			foreach (string curPath in includeDirectories)
			{
				fileContent.Append(String.Format("{0}={1}\n", includeIndex, curPath));
				includeIndex++;
			}
			fileContent.Append('\n');

			// Defines are stored as KEY=VALUE pairs under the Defines group.
			fileContent.Append("[CustomDefinesAndIncludes][ProjectPath0][Defines]\n");
			foreach (string def in defineHolder)
			{
				fileContent.Append(def);
				fileContent.Append('\n');
			}
			fileContent.Append('\n');
		}

		/// <summary>
		/// Splits the definition text into macro name and value (if any).
		/// </summary>
		/// <param name="definition">Definition text</param>
		/// <param name="key">Out: The definition name</param>
		/// <param name="value">Out: The definition value or null if it has none</param>
		/// <returns>Pair representing macro name and value.</returns>
		private static void SplitDefinitionAndValue(string definition, out string key, out string value)
		{
			int equalsIndex = definition.IndexOf('=', StringComparison.Ordinal);
			if (equalsIndex >= 0)
			{
				key = definition.Substring(0, equalsIndex);
				value = definition.Substring(equalsIndex + 1);
			}
			else
			{
				key = definition;
				value = "";
			}
		}

		/// <summary>
		/// Excludes list in one big ugly list.
		/// </summary>
		/// <param name="fileContent">File content.</param>
		private static void WriteExcludeSection(ref StringBuilder fileContent)
		{
			// Default excludes list with Engine/Intermediate, *PCH.h, and *.gch added to the exclude list.
			// Filters 30-32 exclude the non-source build-output folders (Binaries, Saved,
			// DerivedDataCache) at any depth so KDevelop's file manager does not descend into
			// them; without this the import walks the entire built workspace on the main thread
			// and KDevelop appears to hang. Source folders (including any with a .uproject) are
			// deliberately left in, matching what Visual Studio surfaces.
			fileContent.Append("[Filters]\nsize=33\n\n[Filters][0]\ninclusive=0\npattern=.*\ntargets=3\n\n" +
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
		private bool WriteKDevelopPro(ILogger logger)
		{
			// RAKE! Take one KDevelopProjectFileContent and pass
			// it through each function that writes out the sections.
			StringBuilder kdevelopFileContent = new();
			StringBuilder kdevelopPrimaryFileContent = new();

			// KDevelop opens a project by pointing it at a DIRECTORY and importing that
			// directory's whole source tree; it then looks for <Dir>/<Dir>.kdev4. Visual Studio
			// instead opens a .sln FILE that can reference a .uproject living elsewhere, so VS
			// writes its solution at the engine root and just points commands at the project.
			// That model is fatal for KDevelop: rooting at the engine workspace makes it import
			// the entire engine (and game) tree and hang. So when a game project is supplied,
			// write the KDevelop project INTO the .uproject's directory and root the import there.
			// The build commands and include paths still reference the engine by absolute path,
			// so building and header navigation keep working while the import stays small.
			DirectoryReference outputDirectory = OnlyGameProject?.Directory ?? PrimaryProjectPath;

			// The project file (and the matching developer file under .kdev4/) must be named
			// after the directory, otherwise KDevelop ignores it and re-imports the tree as a
			// fresh, unfiltered project. The displayed project name is kept consistent with that
			// directory rather than PrimaryProjectName (which is the engine workspace name).
			string kdevelopProjectName = outputDirectory.GetDirectoryName();
			string fileName = kdevelopProjectName + ".kdev4";

			WriteKDevPrimaryProjectSection(ref kdevelopPrimaryFileContent, kdevelopProjectName);

			// File filters are project-wide policy and must live in the shared project file
			// (the one KDevelop reads when opening the directory). The project-filter plugin
			// does not pick them up from the developer file, so if they go there the import is
			// never pruned and KDevelop walks/watches the entire built tree (millions of dirs).
			WriteExcludeSection(ref kdevelopPrimaryFileContent);

			// The developer file holds the build system and the defines/includes the clang
			// parser reads. Both go into .kdev4/$ProjectName.kdev4.
			WriteCommandSection(ref kdevelopFileContent);
			WriteCustomDefinesAndIncludesSection(ref kdevelopFileContent, logger);

			// Write the primary kdev file into the project directory (the .uproject's folder
			// for a game project, otherwise the engine root for an engine-only generation).
			string fullPrimaryProjectPath = Path.Combine(outputDirectory.FullName, ".kdev4/");

			if (!Directory.Exists(fullPrimaryProjectPath))
			{
				Directory.CreateDirectory(fullPrimaryProjectPath);
			}

			string fullKDevelopPrimaryFileName = Path.Combine(outputDirectory.FullName, fileName);
			string fullKDevelopFileName = Path.Combine(fullPrimaryProjectPath, fileName);

			return WriteFileIfChanged(fullKDevelopPrimaryFileName, kdevelopPrimaryFileContent.ToString(), logger) &&
			WriteFileIfChanged(fullKDevelopFileName, kdevelopFileContent.ToString(), logger);
		}

		/// ProjectFileGenerator interface
		//protected override bool WritePrimaryProjectFile( ProjectFile UBTProject )
		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			return WriteKDevelopPro(logger);
		}

		/// ProjectFileGenerator interface
		/// <summary>
		/// Allocates a generator-specific project file object
		/// </summary>
		/// <param name="initFilePath">Path to the project file</param>
		/// <param name="baseDir">The base directory for files within this project</param>
		/// <returns>The newly allocated project file object</returns>
		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir)
		{
			return new KDevelopProjectFile(initFilePath, baseDir);
		}

		/// ProjectFileGenerator interface
		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesDirectory, ILogger logger)
		{
		}
	}
}
