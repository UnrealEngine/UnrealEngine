// Copyright Epic Games, Inc. All Rights Reserved.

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

		protected override void ConfigureProjectFileGeneration(string[] Arguments, ref bool IncludeAllPlatforms, ILogger Logger)
		{
			bIncludeEnginePrograms = false;
			bGeneratingGameProjectFiles = true;
			
			base.ConfigureProjectFileGeneration(Arguments, ref IncludeAllPlatforms, Logger);
		}
		
		public override void CleanProjectFiles(DirectoryReference InPrimaryProjectDirectory, string InPrimaryProjectName, DirectoryReference InIntermediateProjectFilesDirectory, ILogger Logger)
		{
			string projectDir = Path.Combine(InPrimaryProjectDirectory.FullName, $"{InPrimaryProjectName}.gradle");
			
			UEDeployAndroid.DeleteDirectory(projectDir, Logger);
			try
			{
				Directory.Delete(projectDir);
			}
			catch (DirectoryNotFoundException)
			{
			}
		}

		protected override ProjectFile AllocateProjectFile(FileReference InitFilePath, DirectoryReference BaseDir)
		{
			return new AndroidStudioProjectFile(InitFilePath, BaseDir);
		}

		protected override bool WriteProjectFiles(PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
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
				WriteFileIfChanged(Path.Combine(projectDir, "gradle.properties"), gradlePropertiesContent, Logger);
			}

			return true;
		}

		protected override bool WritePrimaryProjectFile(ProjectFile? UBTProject, PlatformProjectGeneratorCollection PlatformProjectGenerators, ILogger Logger)
		{
			return true;
		}
	}
}
