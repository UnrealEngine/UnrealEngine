// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	class AndroidStudioProjectFile : ProjectFile
	{
		public AndroidStudioProjectFile(FileReference initFilePath, DirectoryReference baseDir)
			: base(initFilePath, baseDir)
		{
		}
	}
	
	class AndroidStudioFileGenerator : ProjectFileGenerator
	{
		public override string ProjectFileExtension => ".gradle";

		public AndroidStudioFileGenerator(FileReference? inOnlyGameProject, CSharpProjectCache csharpProjCache)
			: base(inOnlyGameProject, csharpProjCache)
		{
		}

		public override bool ShouldGenerateIntelliSenseData() => false;

		protected override void ConfigureProjectFileGeneration(string[] arguments, ref bool includeAllPlatforms, ILogger logger)
		{
			IncludeEnginePrograms = false;
			GeneratingGameProjectFiles = true;
			
			base.ConfigureProjectFileGeneration(arguments, ref includeAllPlatforms, logger);
		}
		
		public override void CleanProjectFiles(DirectoryReference inPrimaryProjectDirectory, string inPrimaryProjectName, DirectoryReference inIntermediateProjectFilesDirectory, ILogger logger)
		{
			string projectDir = Path.Combine(inPrimaryProjectDirectory.FullName, $"{inPrimaryProjectName}.gradle");
			
			UEDeployAndroid.DeleteDirectory(projectDir, logger);
			try
			{
				Directory.Delete(projectDir);
			}
			catch (DirectoryNotFoundException)
			{
			}
		}

		protected override ProjectFile AllocateProjectFile(FileReference initFilePath, DirectoryReference baseDir)
		{
			return new AndroidStudioProjectFile(initFilePath, baseDir);
		}

		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			TargetRules clientTargetRules = (DefaultProject!.ProjectTargets.FirstOrDefault(project => project.TargetRules!.Type == TargetType.Client) ?? DefaultProject!.ProjectTargets.First(project => project.TargetRules!.Type == TargetType.Game)).TargetRules!;
			UnrealArchitectures architectures = VCProjectFileGenerator.GetAndroidProjectArchitectures(OnlyGameProject);
			UnrealArch architecture = architectures.Architectures.First();

			string projectDir = Path.Combine(PrimaryProjectPath.FullName, $"{PrimaryProjectName}.gradle");
			string lldbSymbolsLibsDir = Path.Combine(PrimaryProjectPath.FullName, "Intermediate", "Android", "LLDBSymbolsLibs");
			
			Dictionary<string, string> replacements = new()
			{
				{"${PY_VISUALIZER_PATH}", Path.Combine(Unreal.EngineDirectory.FullName, "Extras", "LLDBDataFormatters", "UEDataFormatters_2ByteChars.py")},
				{"${IDEA_RUN_CONFIGURATION_SYMBOL_PATHS}", $"\n      <symbol_dirs symbol_path=\"{Path.Combine(lldbSymbolsLibsDir, architecture.ToString())}\" />"}
			};
			
			UEDeployAndroid.CopyFileDirectory(Path.Combine(Unreal.EngineDirectory.FullName, "Build", "Android", "Java", "gradle"), projectDir, replacements, [".idea", "runConfigurations", "app"]);
			UEDeployAndroid.CopyFileDirectory(Path.Combine(Unreal.EngineDirectory.FullName, "Build", "AndroidStudio"), projectDir, replacements);
			{
				string gradlePropertiesContent = $"org.gradle.jvmargs=-XX:MaxHeapSize=4096m -Xmx9216m\nENGINELOCATION={Unreal.EngineDirectory.FullName.Replace('\\', '/')}\nPROJECT_NAME={PrimaryProjectName}\nTARGET_NAME={clientTargetRules.Name}\nCONFIGURATION={clientTargetRules.Configuration}\nUNREAL_ARCH={architecture}\n";
				WriteFileIfChanged(Path.Combine(projectDir, "gradle.properties"), gradlePropertiesContent, logger);
			}

			return true;
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? ubtProject, PlatformProjectGeneratorCollection platformProjectGenerators, ILogger logger)
		{
			return true;
		}
	}
}
