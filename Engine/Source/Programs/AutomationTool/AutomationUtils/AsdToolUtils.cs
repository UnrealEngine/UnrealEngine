// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Core;
using UnrealBuildBase;

namespace AutomationTool
{
	/// <summary>
	/// Files written by a generatesodb run, so callers can register them as build products.
	/// </summary>
	public class AsdGenerateSodbResult
	{
		/// <summary>
		/// ASD.ini carrying the PSDB manifest URL, or null when no manifest URL was supplied. Kept
		/// separate from OutputFiles because it lives outside the SODB directory, so it must reach
		/// build products without entering a tag consumed against that directory.
		/// </summary>
		public FileReference IniFile { get; set; }

		/// <summary>
		/// Every file written to the SODB directory by the run.
		/// </summary>
		public List<FileReference> OutputFiles { get; set; } = new List<FileReference>();
	}

	/// <summary>
	/// Runs the Advanced Shader Delivery tool and derives the paths it reads and writes.
	///
	/// All ASD paths follow fixed conventions relative to a project's .uproject, so callers pass the
	/// project (and cook platform where the path is platform specific) rather than restating paths.
	/// Kept free of BuildGraph types so C# BuildGraph scripts can call it without executing tasks.
	/// </summary>
	public static class AsdToolUtils
	{
		/// <summary>
		/// Directory a generatesodb run writes to for a project.
		/// </summary>
		public static DirectoryReference GetSodbDir(FileReference projectFile)
		{
			return DirectoryReference.Combine(projectFile.Directory, "Saved", "ASD", "SODB");
		}

		/// <summary>
		/// Directory the compiled PSDBs and their manifest are written to for a project.
		/// </summary>
		public static DirectoryReference GetPsdbDir(FileReference projectFile)
		{
			return DirectoryReference.Combine(projectFile.Directory, "Saved", "ASD", "PSDB");
		}

		/// <summary>
		/// Cooked shader bytecode directory the cooker writes for a project and cook platform.
		/// </summary>
		public static DirectoryReference GetShaderCodeDir(FileReference projectFile, string cookPlatform)
		{
			return DirectoryReference.Combine(projectFile.Directory, "Saved", "Cooked", cookPlatform, projectFile.GetFileNameWithoutAnyExtensions(), "Metadata", "ShaderLibrarySource");
		}

		/// <summary>
		/// ASD.ini path for a project. Staging picks this up and registers it as Config/ASD.ini, so it
		/// must match the location CopyBuildToStagingDirectory looks in.
		/// </summary>
		public static FileReference GetIniFile(FileReference projectFile)
		{
			return FileReference.Combine(projectFile.Directory, "Intermediate", "ASD", "ASD.ini");
		}

		/// <summary>
		/// Compile profile file a project supplies for a cook platform.
		/// </summary>
		public static FileReference GetCompileProfileFile(FileReference projectFile, string cookPlatform)
		{
			return FileReference.Combine(projectFile.Directory, "Build", cookPlatform, "ASDCompileProfiles.json");
		}

		/// <summary>
		/// Default directory holding the IHV D3D12 compiler plugins.
		/// </summary>
		public static DirectoryReference GetDefaultPluginDir()
		{
			return DirectoryReference.Combine(Unreal.RootDirectory, "Engine", "Restricted", "NotForLicensees", "Binaries", "ThirdParty", "Windows", "D3D12CompilerPlugins");
		}

		/// <summary>
		/// Locates the prebuilt ASDTool executable.
		/// </summary>
		public static FileReference GetAsdToolExe()
		{
			FileReference asdToolExe = FileReference.Combine(Unreal.RootDirectory, "Engine", "Binaries", "Win64", "ASDTool.exe");
			if (!FileReference.Exists(asdToolExe))
			{
				throw new AutomationException("ASDTool not found at {0}", asdToolExe.FullName);
			}
			return asdToolExe;
		}

		/// <summary>
		/// Generates the SODB from cooked shader bytecode, and writes the ini and build info files the
		/// runtime and the upload step need.
		/// </summary>
		/// <param name="projectFile">Project the SODB is generated for.</param>
		/// <param name="cookPlatform">Cook platform whose cooked output feeds the SODB.</param>
		/// <param name="exeFilename">Exe filename string baked into the SODB.</param>
		/// <param name="manifestUrl">PSDB manifest URL to write into ASD.ini. No ini is written when empty.</param>
		/// <param name="artifactId">Project identity written into ASDBuild.json.</param>
		/// <param name="buildVersion">Build version written into ASDBuild.json.</param>
		/// <param name="uploadPath">S3 key prefix written into ASDBuild.json.</param>
		/// <param name="shaderCodeDirOverride">Cooked shader bytecode directory, when not the conventional one.</param>
		/// <param name="outputDirOverride">SODB output directory, when not the conventional one.</param>
		public static async Task<AsdGenerateSodbResult> GenerateSodbAsync(
			FileReference projectFile,
			string cookPlatform,
			string exeFilename,
			string manifestUrl = null,
			string artifactId = null,
			string buildVersion = null,
			string uploadPath = null,
			DirectoryReference shaderCodeDirOverride = null,
			DirectoryReference outputDirOverride = null)
		{
			if (projectFile == null)
			{
				throw new AutomationException("GenerateSODB requires a project file.");
			}
			if (string.IsNullOrEmpty(cookPlatform))
			{
				throw new AutomationException("GenerateSODB requires a cook platform.");
			}

			AsdGenerateSodbResult result = new AsdGenerateSodbResult();

			DirectoryReference outputDir = outputDirOverride ?? GetSodbDir(projectFile);
			DirectoryReference shaderCodeDir = shaderCodeDirOverride ?? GetShaderCodeDir(projectFile, cookPlatform);

			List<string> args = new List<string>
			{
				"generatesodb",
				$"-ShaderCodeDir=\"{shaderCodeDir}\"",
				$"-OutputDir=\"{outputDir}\"",
				$"-Name={projectFile.GetFileNameWithoutAnyExtensions()}",
				$"-ExeFilename={exeFilename}",
				"-DirectWrite",
				"-AllCompute",
				"-Clean",
				"-NoCompress",
			};

			RunAsdTool(args);

			// Capture the tool's own output before writing any files of our own into the directory,
			// so the emptiness check cannot be satisfied by ASDBuild.json.
			if (DirectoryReference.Exists(outputDir))
			{
				result.OutputFiles = DirectoryReference.EnumerateFiles(outputDir, "*", SearchOption.AllDirectories).ToList();
			}

			// Fail here rather than letting an empty tag flow downstream: setupcompilejobs would
			// otherwise fail on the compile agent, pointing at the wrong node.
			if (result.OutputFiles.Count == 0)
			{
				throw new AutomationException("generatesodb produced no files in {0}.", outputDir.FullName);
			}

			if (!string.IsNullOrEmpty(manifestUrl))
			{
				result.IniFile = GetIniFile(projectFile);
				DirectoryReference.CreateDirectory(result.IniFile.Directory);

				string iniText = "[ASD]\nPSDBManifestUrl=\"" + manifestUrl + "\"\n";
				await FileReference.WriteAllTextAsync(result.IniFile, iniText);
			}

			if (!string.IsNullOrEmpty(artifactId) && !string.IsNullOrEmpty(buildVersion) && !string.IsNullOrEmpty(uploadPath))
			{
				FileReference buildInfoFile = FileReference.Combine(outputDir, "ASDBuild.json");

				JsonObject buildInfo = new JsonObject();
				buildInfo.AddOrSetFieldValue("schemaVersion", 1);
				buildInfo.AddOrSetFieldValue("projectName", artifactId);
				buildInfo.AddOrSetFieldValue("buildVersion", buildVersion);
				buildInfo.AddOrSetFieldValue("uploadPath", uploadPath);
				await FileReference.WriteAllTextAsync(buildInfoFile, buildInfo.ToJsonString());

				result.OutputFiles.Add(buildInfoFile);
			}

			return result;
		}

		/// <summary>
		/// Sets up the compile jobs for a SODB and compiles the PSDBs, writing them and their manifest to
		/// the project's PSDB directory.
		/// </summary>
		/// <param name="projectFile">Project the PSDBs are compiled for.</param>
		/// <param name="cookPlatform">Cook platform the compile profiles belong to.</param>
		/// <param name="exeFilename">Exe filename string the SODB was generated with.</param>
		/// <param name="buildVersion">Source build identity recorded in the PSDBs.</param>
		/// <param name="profile">Single compile profile to run, or null for every profile.</param>
		/// <param name="writeEmptyPsdb">Whether to emit a PSDB even when a job produces no entries.</param>
		/// <param name="traceFile">Insights trace to write, or null for no trace.</param>
		/// <param name="pluginDirOverride">IHV compiler plugin directory, when not the default one.</param>
		/// <param name="sodbDirOverride">SODB input directory, when not the conventional one.</param>
		/// <param name="outputDirOverride">PSDB output directory, when not the conventional one.</param>
		/// <param name="compileProfileFileOverride">Compile profile file, when not the conventional one.</param>
		public static DirectoryReference CompilePsdbs(
			FileReference projectFile,
			string cookPlatform,
			string exeFilename,
			string buildVersion,
			string profile = null,
			bool writeEmptyPsdb = false,
			FileReference traceFile = null,
			DirectoryReference pluginDirOverride = null,
			DirectoryReference sodbDirOverride = null,
			DirectoryReference outputDirOverride = null,
			FileReference compileProfileFileOverride = null)
		{
			if (projectFile == null)
			{
				throw new AutomationException("CompilePsdbs requires a project file.");
			}
			if (string.IsNullOrEmpty(cookPlatform))
			{
				throw new AutomationException("CompilePsdbs requires a cook platform.");
			}

			DirectoryReference sodbDir = sodbDirOverride ?? GetSodbDir(projectFile);
			DirectoryReference outputDir = outputDirOverride ?? GetPsdbDir(projectFile);
			DirectoryReference pluginDir = pluginDirOverride ?? GetDefaultPluginDir();
			FileReference profileFile = compileProfileFileOverride ?? GetCompileProfileFile(projectFile, cookPlatform);

			FileReference jobListFile = FileReference.Combine(outputDir, "compile_jobs.json");
			FileReference manifestFile = FileReference.Combine(outputDir, "manifest.json");

			List<string> setupArgs = new List<string>
			{
				"setupcompilejobs",
				$"-SODBPath=\"{sodbDir}\"",
				$"-OutputDir=\"{outputDir}\"",
				$"-PluginDir=\"{pluginDir}\"",
				$"-CompileProfileFile=\"{profileFile}\"",
				$"-Name={projectFile.GetFileNameWithoutAnyExtensions()}",
				$"-ExeFilename={exeFilename}",
			};
			if (!string.IsNullOrEmpty(profile))
			{
				setupArgs.Add($"-Profile={profile}");
			}

			RunAsdTool(setupArgs);

			List<string> compileArgs = new List<string>
			{
				"compilepsdbs",
				$"-JobListFile=\"{jobListFile}\"",
				$"-ManifestPath=\"{manifestFile}\"",
				$"-SourceBuild={buildVersion}",
				"-UBA",
				"-DDCCache",
				"-ExclusiveRemoteShaderCompiling",
			};
			if (writeEmptyPsdb)
			{
				compileArgs.Add("-WriteEmptyPSDB");
			}
			if (CommandUtils.IsBuildMachine)
			{
				compileArgs.Add("-buildmachine");
			}
			if (traceFile != null)
			{
				compileArgs.Add($"-tracefile=\"{traceFile}\"");
				compileArgs.Add("-trace=default,cpu,counters,log");
			}

			RunAsdTool(compileArgs);

			return outputDir;
		}

		/// <summary>
		/// Uploads the compiled PSDBs and their manifest to S3.
		/// </summary>
		/// <param name="projectFile">Project whose PSDBs are uploaded.</param>
		/// <param name="bucket">Destination S3 bucket.</param>
		/// <param name="uploadPath">Destination S3 key prefix.</param>
		/// <param name="region">AWS region of the bucket.</param>
		/// <param name="credentialsFile">AWS credentials file.</param>
		/// <param name="credentialsProfile">AWS credentials profile.</param>
		/// <param name="inputDirOverride">PSDB input directory, when not the conventional one.</param>
		public static void UploadPsdbs(
			FileReference projectFile,
			string bucket,
			string uploadPath,
			string region,
			string credentialsFile,
			string credentialsProfile,
			DirectoryReference inputDirOverride = null)
		{
			if (projectFile == null)
			{
				throw new AutomationException("UploadPsdbs requires a project file.");
			}
			if (string.IsNullOrEmpty(bucket) || string.IsNullOrEmpty(region) || string.IsNullOrEmpty(uploadPath))
			{
				throw new AutomationException("UploadPsdbs requires a bucket, a region, and an upload path.");
			}
			if (string.IsNullOrEmpty(credentialsFile) || string.IsNullOrEmpty(credentialsProfile))
			{
				throw new AutomationException("UploadPsdbs requires AWS credentials: a credentials file and a credentials profile.");
			}

			DirectoryReference inputDir = inputDirOverride ?? GetPsdbDir(projectFile);

			List<string> args = new List<string>
			{
				"uploadpsdbs",
				$"-InputDir=\"{inputDir}\"",
				$"-Bucket={bucket}",
				$"-UploadPath={uploadPath}",
				$"-Region={region}",
				$"-CredentialsFile=\"{credentialsFile}\"",
				$"-CredentialsProfile={credentialsProfile}",
			};

			RunAsdTool(args);
		}

		/// <summary>
		/// Runs ASDTool with the given arguments, failing the build on a non-zero exit code.
		/// </summary>
		static void RunAsdTool(List<string> args)
		{
			FileReference asdToolExe = GetAsdToolExe();

			IProcessResult result = CommandUtils.Run(asdToolExe.FullName, string.Join(" ", args), Options: CommandUtils.ERunOptions.Default);
			if (result.ExitCode != 0)
			{
				throw new AutomationException("ASDTool {0} terminated with an exit code indicating an error ({1})", args[0], result.ExitCode);
			}
		}
	}
}
