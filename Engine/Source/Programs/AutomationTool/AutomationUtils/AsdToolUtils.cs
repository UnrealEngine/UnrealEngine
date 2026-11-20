// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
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
		/// Identity of the application the SODB belongs to, such as its store artifact ID or project name.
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
		/// Creates an unpredictable publication directory, independent of the application and build version.
		/// Persist this once as a build product; all consumers must read it rather than regenerate it.
		/// </summary>
		public static AsdBuildInfo CreateWithRandomUploadPath(string artifactId, string buildVersion, string uploadRoot)
		{
			if (string.IsNullOrWhiteSpace(artifactId) || string.IsNullOrWhiteSpace(buildVersion))
			{
				throw new AutomationException("ASD publication identity requires a nonempty artifactId and buildVersion.");
			}
			if (!IsCanonicalKey(uploadRoot))
			{
				throw new AutomationException("ASD upload root must be a canonical relative S3 prefix, got '{0}'.", uploadRoot ?? "");
			}
			return new AsdBuildInfo
			{
				ArtifactId = artifactId,
				BuildVersion = buildVersion,
				UploadPath = uploadRoot + "/" + Convert.ToHexString(RandomNumberGenerator.GetBytes(32)).ToLowerInvariant(),
			};
		}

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

			if (!IsCanonicalKey(UploadPath))
			{
				throw new AutomationException("ASD build info {0} has an unsafe uploadPath '{1}'. Use URL-unreserved characters or literal '+' separated by '/'.", file.FullName, UploadPath);
			}
		}

		/// <summary>
		/// Whether a storage key uses URL-safe path characters. A literal '+' is safe in a path segment;
		/// percent escapes are excluded because HTTP layers may decode them before resolving the object key.
		/// </summary>
		internal static bool IsCanonicalKey(string key)
		{
			return IsCanonicalPath(key, bAllowEncodedPlus: false);
		}

		/// <summary>
		/// Whether a CDN-relative URL path is safe to append to a root. In addition to literal '+', allow
		/// the canonical uppercase %2B escape used to preserve '+' in a build-version path segment.
		/// </summary>
		internal static bool IsCanonicalCdnPath(string path)
		{
			return IsCanonicalPath(path, bAllowEncodedPlus: true);
		}

		static bool IsCanonicalPath(string path, bool bAllowEncodedPlus)
		{
			if (string.IsNullOrEmpty(path))
			{
				return false;
			}
			foreach (string segment in path.Split('/'))
			{
				if (segment.Length == 0 || segment == "." || segment == "..")
				{
					return false;
				}
				for (int index = 0; index < segment.Length; index++)
				{
					char character = segment[index];
					if (bAllowEncodedPlus && character == '%' && index + 2 < segment.Length
						&& segment[index + 1] == '2' && segment[index + 2] == 'B')
					{
						index += 2;
						continue;
					}

					if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
						|| (character >= '0' && character <= '9') || character == '-' || character == '_'
						|| character == '.' || character == '~' || character == '+'))
					{
						return false;
					}
				}
			}
			return true;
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
		/// Creates the CDN-relative manifest path corresponding to an S3 upload prefix.
		/// </summary>
		public static string GetCdnManifestPath(string uploadPath)
		{
			if (!AsdBuildInfo.IsCanonicalKey(uploadPath))
			{
				throw new AutomationException("Cannot create a CDN manifest path from unsafe ASD upload path '{0}'.", uploadPath ?? "");
			}

			string manifestPath = uploadPath.Replace("+", "%2B") + "/manifest.json";
			if (!AsdBuildInfo.IsCanonicalCdnPath(manifestPath))
			{
				throw new AutomationException("Generated ASD manifest path is not canonical: '{0}'.", manifestPath);
			}
			return manifestPath;
		}

		/// <summary>
		/// Compile profile file a project supplies for a cook platform.
		/// </summary>
		public static FileReference GetCompileProfileFile(FileReference projectFile, string cookPlatform)
		{
			return FileReference.Combine(projectFile.Directory, "Build", cookPlatform, "ASDCompileProfiles.json");
		}

		/// <summary>
		/// Default ASD compiler plugin store: the AutoSDK copy of
		/// //depot/CarefullyRedist/HostWin64/Win64/ASD/CompilerPlugins under UE_SDKS_ROOT. Build agents
		/// are expected to have it synced; elsewhere pass the store directory explicitly.
		/// </summary>
		public static DirectoryReference GetDefaultPluginDir()
		{
			const string syncHint = "Sync //depot/CarefullyRedist/HostWin64/Win64/ASD/CompilerPlugins/... or pass the store folder explicitly (-AsdPluginDir= on CompileASDPSDBs, PluginDir= on the CompileAsdPsdbs task).";
			string sdksRoot = Environment.GetEnvironmentVariable("UE_SDKS_ROOT");
			if (string.IsNullOrEmpty(sdksRoot) || !Path.IsPathFullyQualified(sdksRoot))
			{
				throw new AutomationException($"ASD compiler plugin store not found: UE_SDKS_ROOT is not set to an absolute path. {syncHint}");
			}

			DirectoryReference pluginDir = DirectoryReference.Combine(new DirectoryReference(sdksRoot), "HostWin64", "Win64", "ASD", "CompilerPlugins");
			if (!FileReference.Exists(FileReference.Combine(pluginDir, "ASDCompilerPlugins.json")))
			{
				throw new AutomationException($"ASD compiler plugin store not found: {pluginDir} has no ASDCompilerPlugins.json. {syncHint}");
			}
			return pluginDir;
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
		/// <param name="buildInfo">Publication identity generated once and retained with the SODB.</param>
		/// <param name="writeClientConfig">Write the manifest path from buildInfo into ASD.ini for builds that publish.
		/// Otherwise remove any existing ASD.ini so a reused workspace cannot ship a previous build's path.</param>
		/// <param name="distributionPointsUrl">HTTPS endpoint returning the ordered CDN roots, written into ASD.ini.
		/// Required when writeClientConfig is true.</param>
		/// <param name="shaderCodeDirOverride">Cooked shader bytecode directory, when not the conventional one.</param>
		/// <param name="outputDirOverride">SODB output directory, when not the conventional one.</param>
		/// <param name="projectStore">Explicit selected Zen cook marker, mutually exclusive with shaderCodeDirOverride.</param>
		public static async Task<AsdGenerateSodbResult> GenerateSodbAsync(
			FileReference projectFile,
			string cookPlatform,
			string exeFilename,
			AsdBuildInfo buildInfo,
			bool writeClientConfig,
			string distributionPointsUrl = null,
			DirectoryReference shaderCodeDirOverride = null,
			DirectoryReference outputDirOverride = null,
			FileReference projectStore = null)
		{
			if (projectFile == null)
			{
				throw new AutomationException("GenerateSodbAsync requires a project file.");
			}
			if (string.IsNullOrEmpty(cookPlatform))
			{
				throw new AutomationException("GenerateSodbAsync requires a cook platform.");
			}
			string manifestPath = writeClientConfig ? GetCdnManifestPath(buildInfo.UploadPath) : null;
			// Without an endpoint the runtime cannot find a CDN, so a published path alone ships a build without PSDBs.
			if (!string.IsNullOrEmpty(manifestPath) && !IsValidDistributionPointsUrl(distributionPointsUrl))
			{
				throw new AutomationException("GenerateSodbAsync requires an https distribution points URL with a manifest path, got '{0}'.", distributionPointsUrl ?? "");
			}

			AsdGenerateSodbResult result = new AsdGenerateSodbResult();

			DirectoryReference outputDir = outputDirOverride ?? GetSodbDir(projectFile);
			if (projectStore != null && shaderCodeDirOverride != null)
			{
				throw new AutomationException("GenerateSodbAsync requires exactly one shader input: ProjectStore or ShaderCodeDir.");
			}
			DirectoryReference shaderCodeDir = projectStore == null ? (shaderCodeDirOverride ?? GetShaderCodeDir(projectFile, cookPlatform)) : null;

			List<string> args = new List<string>
			{
				"generatesodb",
				$"-OutputDir=\"{outputDir}\"",
				$"-Name={projectFile.GetFileNameWithoutAnyExtensions()}",
				$"-ExeFilename={exeFilename}",
				"-DirectWrite",
				"-AllCompute",
				"-Clean",
				"-NoCompress",
			};

			if (projectStore != null)
			{
				// PreInit resolves project configuration before generatesodb initializes the selected cook.
				args.Add($"-Project=\"{projectFile}\"");
				args.Add($"-ProjectStore=\"{projectStore}\"");
			}
			else
			{
				args.Add($"-ShaderCodeDir=\"{shaderCodeDir}\"");
			}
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

			FileReference iniFile = GetIniFile(projectFile);
			if (!string.IsNullOrEmpty(manifestPath))
			{
				result.IniFile = iniFile;
				DirectoryReference.CreateDirectory(result.IniFile.Directory);

				// The manifest path is relative to every CDN root; the runtime resolves the roots from the endpoint.
				string iniText = "[ASD]\nPSDBManifestPath=\"" + manifestPath + "\"\nDistributionPointsUrl=\"" + distributionPointsUrl + "\"\n";
				await FileReference.WriteAllTextAsync(result.IniFile, iniText);
			}
			else if (FileReference.Exists(iniFile))
			{
				FileReference.Delete(iniFile);
			}

			FileReference buildInfoFile = AsdBuildInfo.GetFile(outputDir);
			await buildInfo.WriteAsync(buildInfoFile);
			result.OutputFiles.Add(buildInfoFile);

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
		/// <param name="traceFile">Insights trace to write, or null for no trace.</param>
		/// <param name="pluginDirOverride">ASD compiler plugin store directory, when not the AutoSDK one.</param>
		/// <param name="sodbDirOverride">SODB input directory, when not the conventional one.</param>
		/// <param name="outputDirOverride">PSDB output directory, when not the conventional one.</param>
		/// <param name="compileProfileFileOverride">Compile profile file, when not the conventional one.</param>
		/// <param name="existingManifest">Baseline used by setup to select groups and write the publication plan.</param>
		/// <param name="ddcFetchOnly">Fetch cached PSOs from DDC but never put compiled ones.</param>
		/// <param name="psdbDelivery">PSDB payload delivery (File or BPT), or null to use the baseline manifest's delivery, else File.</param>
		public static DirectoryReference CompilePsdbs(
			FileReference projectFile,
			string cookPlatform,
			string exeFilename,
			string buildVersion,
			string profile = null,
			FileReference traceFile = null,
			DirectoryReference pluginDirOverride = null,
			DirectoryReference sodbDirOverride = null,
			DirectoryReference outputDirOverride = null,
			FileReference compileProfileFileOverride = null,
			FileReference existingManifest = null,
			bool ddcFetchOnly = false,
			string psdbDelivery = null)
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
			if (!string.IsNullOrEmpty(psdbDelivery))
			{
				setupArgs.Add($"-PSDBDelivery={psdbDelivery}");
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

			if (ddcFetchOnly)
			{
				compileArgs.Add("-DDCFetchOnly");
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
		/// Downloads and validates the PSDB manifest published in S3, writing its bytes unchanged so the
		/// update upload can compare them against the manifest in S3. Reads the origin, not the CDN.
		/// Fails on download or validation errors. With allowMissing, a confirmed absent object is recorded
		/// as JSON null; use ReadDownloadedManifest to resolve the result before compiling or publishing.
		/// </summary>
		/// <param name="bucket">S3 bucket the manifest is published to.</param>
		/// <param name="uploadPath">S3 key prefix holding manifest.json.</param>
		/// <param name="region">AWS region of the bucket.</param>
		/// <param name="credentialsFile">AWS credentials file.</param>
		/// <param name="credentialsProfile">AWS credentials profile.</param>
		/// <param name="outputFile">Local file to write the manifest to.</param>
		/// <param name="allowMissing">Record JSON null when S3 returns NoSuchKey, allowing initial publication.</param>
		public static void DownloadManifest(
			string bucket,
			string uploadPath,
			string region,
			string credentialsFile,
			string credentialsProfile,
			FileReference outputFile,
			bool allowMissing = false)
		{
			if (string.IsNullOrEmpty(bucket) || string.IsNullOrEmpty(region) || string.IsNullOrEmpty(uploadPath))
			{
				throw new AutomationException("DownloadManifest requires a bucket, a region, and an upload path.");
			}
			if (string.IsNullOrEmpty(credentialsFile) || string.IsNullOrEmpty(credentialsProfile))
			{
				throw new AutomationException("DownloadManifest requires AWS credentials: a credentials file and a credentials profile.");
			}

			List<string> args = new List<string>
			{
				"downloadmanifest",
				$"-Bucket={bucket}",
				$"-UploadPath={uploadPath}",
				$"-Region={region}",
				$"-CredentialsFile=\"{credentialsFile}\"",
				$"-CredentialsProfile={credentialsProfile}",
				$"-OutputFile=\"{outputFile}\"",
			};
			if (allowMissing)
			{
				args.Add("-AllowMissing");
			}
			RunAsdTool(args);
			ReadDownloadedManifest(outputFile, allowMissing);
		}

		/// <summary>
		/// Resolves a persisted download result to its unchanged manifest file, or null for confirmed
		/// absence when allowMissing is true. A lost or invalid result always fails, including on node retries.
		/// </summary>
		public static FileReference ReadDownloadedManifest(FileReference outputFile, bool allowMissing = false)
		{
			try
			{
				using JsonDocument result = JsonDocument.Parse(FileReference.ReadAllText(outputFile));
				if (result.RootElement.ValueKind == JsonValueKind.Object)
				{
					return outputFile;
				}
				if (allowMissing && result.RootElement.ValueKind == JsonValueKind.Null)
				{
					return null;
				}
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is JsonException)
			{
				throw new AutomationException(ex, "Missing or invalid ASD manifest fetch result {0}. Rerun the manifest fetch node: {1}", outputFile, ex.Message);
			}
			throw new AutomationException("Unexpected ASD manifest fetch result in {0}. Rerun the manifest fetch node.", outputFile);
		}

		/// <summary>
		/// Whether a distribution points URL is an absolute https URL that can be written into a quoted ini value.
		/// </summary>
		static bool IsValidDistributionPointsUrl(string url)
		{
			return !string.IsNullOrEmpty(url)
				&& Uri.TryCreate(url, UriKind.Absolute, out Uri uri)
				&& uri.Scheme == Uri.UriSchemeHttps
				&& string.IsNullOrEmpty(uri.UserInfo)
				&& !url.Any(character => character == '"' || char.IsWhiteSpace(character) || char.IsControl(character));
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
