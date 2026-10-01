// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Text.Json.Serialization;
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
	/// Build identity a generatesodb run records next to the SODB (ASDBuild.json). A standalone PSDB compile job only
	/// has the SODB artifact, and needs this to publish to the same location the producing build's ASD.ini points at.
	/// </summary>
	public class AsdBuildInfo
	{
		/// <summary>
		/// Schema version written by this code. Readers reject any other version.
		/// </summary>
		public const int CurrentSchemaVersion = 1;

		/// <summary>
		/// File name inside the SODB directory.
		/// </summary>
		public const string FileName = "ASDBuild.json";

		static readonly JsonSerializerOptions s_jsonOptions = new JsonSerializerOptions
		{
			PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
			WriteIndented = true,
		};

		/// <summary>
		/// Schema version of the file.
		/// </summary>
		[JsonRequired]
		public int SchemaVersion { get; set; } = CurrentSchemaVersion;

		/// <summary>
		/// Identity of the application the SODB belongs to (the store artifact ID for Fortnite, the project name otherwise).
		/// </summary>
		[JsonRequired]
		public string ArtifactId { get; set; }

		/// <summary>
		/// Build version the PSDBs are compiled for, recorded as their source build.
		/// </summary>
		[JsonRequired]
		public string BuildVersion { get; set; }

		/// <summary>
		/// S3 key prefix the PSDBs and their manifest are published under.
		/// </summary>
		[JsonRequired]
		public string UploadPath { get; set; }

		/// <summary>
		/// Location of the build info file in a SODB directory.
		/// </summary>
		public static FileReference GetFile(DirectoryReference sodbDir)
		{
			return FileReference.Combine(sodbDir, FileName);
		}

		/// <summary>
		/// Validates and writes the build info.
		/// </summary>
		public async Task WriteAsync(FileReference file)
		{
			Validate(file);
			await FileReference.WriteAllTextAsync(file, JsonSerializer.Serialize(this, s_jsonOptions));
		}

		/// <summary>
		/// Reads and validates build info, throwing if the file is missing, malformed or of another schema version.
		/// </summary>
		public static AsdBuildInfo Read(FileReference file)
		{
			AsdBuildInfo buildInfo;
			try
			{
				buildInfo = JsonSerializer.Deserialize<AsdBuildInfo>(FileReference.ReadAllText(file), s_jsonOptions);
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is JsonException)
			{
				throw new AutomationException(ex, "Missing or invalid ASD build info {0}: {1}", file.FullName, ex.Message);
			}

			if (buildInfo == null)
			{
				throw new AutomationException("ASD build info {0} is empty.", file.FullName);
			}

			buildInfo.Validate(file);
			return buildInfo;
		}

		void Validate(FileReference file)
		{
			if (SchemaVersion != CurrentSchemaVersion)
			{
				throw new AutomationException("ASD build info {0} has schemaVersion {1}; expected {2}.", file.FullName, SchemaVersion, CurrentSchemaVersion);
			}
			if (string.IsNullOrWhiteSpace(ArtifactId) || string.IsNullOrWhiteSpace(BuildVersion))
			{
				throw new AutomationException("ASD build info {0} requires a nonempty artifactId and buildVersion.", file.FullName);
			}
			if (string.IsNullOrEmpty(UploadPath))
			{
				throw new AutomationException("ASD build info {0} requires a nonempty uploadPath.", file.FullName);
			}

			// Reject ambiguous URL/key spellings rather than silently publishing under a different prefix.
			// URL-unreserved characters need no escaping and cannot introduce queries or encoded traversal.
			foreach (string segment in UploadPath.Split('/'))
			{
				if (segment.Length == 0 || segment == "." || segment == "..")
				{
					throw new AutomationException("ASD build info {0} has a non-normalized uploadPath '{1}'.", file.FullName, UploadPath);
				}
				foreach (char character in segment)
				{
					if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
						|| (character >= '0' && character <= '9') || character == '-' || character == '_'
						|| character == '.' || character == '~'))
					{
						throw new AutomationException("ASD build info {0} has an unsafe uploadPath '{1}'. Use URL-unreserved characters separated by '/'.", file.FullName, UploadPath);
					}
				}
			}
		}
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
				throw new AutomationException("GenerateSodbAsync requires a project file.");
			}
			if (string.IsNullOrEmpty(cookPlatform))
			{
				throw new AutomationException("GenerateSodbAsync requires a cook platform.");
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
				FileReference buildInfoFile = AsdBuildInfo.GetFile(outputDir);

				AsdBuildInfo buildInfo = new AsdBuildInfo
				{
					ArtifactId = artifactId,
					BuildVersion = buildVersion,
					UploadPath = uploadPath,
				};
				await buildInfo.WriteAsync(buildInfoFile);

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
		/// <param name="writeEmptyPsdb">Whether each compiled group also produces an empty.psdb seed.</param>
		/// <param name="traceFile">Insights trace to write, or null for no trace.</param>
		/// <param name="pluginDirOverride">IHV compiler plugin directory, when not the default one.</param>
		/// <param name="sodbDirOverride">SODB input directory, when not the conventional one.</param>
		/// <param name="outputDirOverride">PSDB output directory, when not the conventional one.</param>
		/// <param name="compileProfileFileOverride">Compile profile file, when not the conventional one.</param>
		/// <param name="existingManifest">Baseline used by setup to select groups and write the publication plan.</param>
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
			FileReference compileProfileFileOverride = null,
			FileReference existingManifest = null)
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
			if (existingManifest != null)
			{
				setupArgs.Add($"-ExistingManifest=\"{existingManifest}\"");
			}

			if (writeEmptyPsdb)
			{
				setupArgs.Add("-WriteEmptyPSDB");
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
		/// <param name="existingManifest">Exact baseline used by setup; upload applies the publication plan against it.</param>
		public static void UploadPsdbs(
			FileReference projectFile,
			string bucket,
			string uploadPath,
			string region,
			string credentialsFile,
			string credentialsProfile,
			DirectoryReference inputDirOverride = null,
			FileReference existingManifest = null)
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
			FileReference publishPlanFile = FileReference.Combine(inputDir, "publish_plan.json");

			List<string> args = new List<string>
			{
				"uploadpsdbs",
				$"-InputDir=\"{inputDir}\"",
				$"-PublishPlan=\"{publishPlanFile}\"",
				$"-Bucket={bucket}",
				$"-UploadPath={uploadPath}",
				$"-Region={region}",
				$"-CredentialsFile=\"{credentialsFile}\"",
				$"-CredentialsProfile={credentialsProfile}",
			};
			if (existingManifest != null)
			{
				args.Add($"-ExistingManifest=\"{existingManifest}\"");
			}

			RunAsdTool(args);
		}

		/// <summary>
		/// Downloads and validates a published PSDB manifest, writing its bytes unchanged so the update
		/// upload can compare them against the manifest in S3.
		/// </summary>
		/// <param name="manifestUrl">Public URL of the published manifest.</param>
		/// <param name="outputFile">Local file to write the manifest to.</param>
		/// <param name="allowMissing">Succeed without writing outputFile when nothing is published at the URL.</param>
		/// <returns>Whether a manifest was downloaded to outputFile.</returns>
		public static bool DownloadManifest(string manifestUrl, FileReference outputFile, bool allowMissing = false)
		{
			if (string.IsNullOrEmpty(manifestUrl))
			{
				throw new AutomationException("DownloadManifest requires a manifest URL.");
			}

			List<string> args = new List<string>
			{
				"downloadmanifest",
				$"-ManifestUrl=\"{manifestUrl}\"",
				$"-OutputFile=\"{outputFile}\"",
			};
			if (allowMissing)
			{
				args.Add("-AllowMissing");
			}

			RunAsdTool(args);
			return FileReference.Exists(outputFile);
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
