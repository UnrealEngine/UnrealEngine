// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using AutomationUtils;
using EpicGames.Core;
using EpicGames.ProjectStore;
using EpicGames.Serialization;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Linq;
using System.Reflection;
using System.Diagnostics;
using System.IO;
using UnrealBuildBase;
using System.Text.RegularExpressions;
using UnrealBuildTool;
using EpicGames.Horde;
using System.Reflection.Metadata;

class BuildInfo
{
	public string BuildVariant = null;
	public string Platform = null;
}

public static class EnumExtensions
{
	public static EnumDescription ConvertEnumWithDescription<T>() where T : struct, IConvertible
	{
		if (!typeof(T).IsEnum)
		{
			throw new ArgumentException("Type T must be an Enum");
		}

		var enumType = typeof(T).Name;
		var valueDescriptions = Enum.GetValues(typeof(T))
			.Cast<Enum>()
			.ToDictionary(Convert.ToInt32, GetEnumDescription);
		var descriptionValues = Enum.GetValues(typeof(T))
			.Cast<Enum>()
			.Select(x => GetEnumDescription(x)).ToList();

		return new EnumDescription
		{
			Type = enumType,
			ValueDescriptions = valueDescriptions,
			Descriptions = descriptionValues
		};
	}

	public static string GetEnumDescription(Enum value)
	{
		if (value == null)
		{
			return String.Empty;
		}

		FieldInfo fi = value.GetType().GetField(value.ToString());
		DescriptionAttribute[] attributes = (DescriptionAttribute[])fi.GetCustomAttributes(typeof(DescriptionAttribute), false);

		return attributes.Length > 0 ? attributes[0].Description : string.Empty;
	}
}

public class EnumDescription
{
	public string Type { get; set; }
	public IDictionary<int, string> ValueDescriptions { get; set; }
	public IList<string> Descriptions { get; set; }
}

class BuildAcquire : BuildCommand, IProjectParamsHelpers
{
	public enum BuildVariant
	{
		[Description("Development")]
		Development,
		[Description("Debug")]
		Debug,
		[Description("Test")]
		Test,
		[Description("Shipping")]
		Shipping
	}

	public enum BuildTypeEnum
	{
		[Description("staged-build")]
		Staged,
		[Description("packaged-build")]
		Packaged,
		[Description("oplog")]
		Snapshot,
		Unspecified
	}

	public BuildAcquire()
	{
		CloudStorageQueryBuilder query = new CloudStorageQueryBuilder();
		query.Equals("BuildGroup", 1);
		CbObject obj = query.Done();
	}

	public override void ExecuteBuild()
	{
		Initialize();

		var Params = new ProjectParams
			(
				Command: this,
				RawProjectPath: ProjectPath
			);

		Params.Validate();

		// the banners let the Project Launcher track the progress of each action
		if (DownloadBuild)
		{
			Logger.LogInformation("********** DOWNLOAD COMMAND STARTED **********");
			DownloadBuilds(Params);
			Logger.LogInformation("********** DOWNLOAD COMMAND COMPLETED **********");
		}

		if (DownloadSnapshot)
		{
			Logger.LogInformation("********** IMPORT SNAPSHOT COMMAND STARTED **********");
			ImportSnapshot(Params);
			Logger.LogInformation("********** IMPORT SNAPSHOT COMMAND COMPLETED **********");
		}

		if (SyncUGS)
		{
			Logger.LogInformation("********** UGS SYNC COMMAND STARTED **********");
			if (!DryRun)
			{
				if (!IsEditorRunning(Params))
				{
					CommandUtils.Run(UGSExePath.ToString(), $"sync {Changelist}");
				}
				else
				{
					throw new AutomationException("The editor is running, cannot sync using UGS. Close the editor and try again");
				}
			}
			Logger.LogInformation("********** UGS SYNC COMMAND COMPLETED **********");
		}
	}

	private void Initialize()
	{
		ProjectPath = ParseProjectParam();
		if (ProjectPath == null)
		{
			throw new AutomationException("No project file specified. Use -project=<project>.");
		}

		if (!Enum.TryParse(ParseOptionalStringParam("BuildConfigType"), out BuildConfigType))
		{
			BuildConfigType = BuildVariant.Development;
		}

		DryRun = ParseParam("DryRun");
		SyncUGS = ParseParam("SyncUGS");
		ClosestSnapshot = ParseParam("ClosestSnapshot");
		DownloadSnapshot = (BuildType == BuildTypeEnum.Snapshot) || ClosestSnapshot;
		DownloadClient = ParseParam("DownloadClient");
		DownloadServer = ParseParam("DownloadServer");
		DownloadGame = ParseParam("DownloadGame");
		BuildPlatform = ParseParamValue("BuildPlatform");
		BuildParts = ParseParamValue("BuildParts")?.Split('+', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries) ?? [];
		SkipContentInStaged = ParseParam("SkipContentInStaged");
		DownloadBuild = DownloadClient || DownloadServer || DownloadGame || (!String.IsNullOrEmpty(BuildPlatform) && !DownloadSnapshot && BuildType != BuildTypeEnum.Unspecified);

		Stream = ParseParamValue("Stream");
		if (Stream == null)
		{
			throw new AutomationException("No stream specified, cannot continue. Use -Stream=<Stream>");
		}

		Changelist = ParseParamValue("CL");
		if (Changelist == null)
		{
			throw new AutomationException("No CL number specified. Use -CL=<changelist>");
		}

		IsPreflight = ParseParam("Preflight");
		Buildgroup = ParseParamValue("Buildgroup", null);

		if (!DownloadBuild && !SyncUGS && !DownloadSnapshot)
		{
			throw new AutomationException("No action to perform specified on the commandline.");
		}

		UGSExePath = FileReference.Combine(new DirectoryReference(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData)), "UnrealGameSync", "Latest", "ugs.exe");
		if (SyncUGS)
		{
			if (!FileReference.Exists(UGSExePath))
			{
				throw new AutomationException("UGS not found at {}, cannot continue", UGSExePath.ToString());
			}
		}

		ZenExePath = new FileReference(Path.Combine(Unreal.EngineDirectory.FullName, "Binaries", HostPlatform.Current.HostEditorPlatform.ToString(), String.Format("zen{0}", RuntimePlatform.ExeExtension)));
		if (DownloadSnapshot)
		{
			if (!FileReference.Exists(ZenExePath))
			{
				throw new AutomationException("Zen executable not found at {}, cannot continue", ZenExePath.ToString());
			}
		}

		CloudStorageService = CommandUtils.ServiceScope.ServiceProvider.GetService<ICloudStorage>();
		if (CloudStorageService == null)
		{
			throw new NotImplementedException("Cannot retrieve cloud storage from service provider, unable to continue");
		}

		CloudStorageService.Reconfigure(options =>
		{
			options.ReadFromIni(ProjectPath);
			options.EchoZenCliToStdout = true;
		});

		CloudStorageService.LoginAsync(unattended: true);
	}

	private List<FindBuildResponse> FilterBuilds(in List<FindBuildResponse> foundBuilds, string CookPlatform)
	{
		List<FindBuildResponse> Builds = foundBuilds
				.Where(build => !build.Name.Contains("-zen-", StringComparison.OrdinalIgnoreCase))
				.Where(build => CookPlatform.Equals(build.Metadata.Find("cookPlatform").AsString(), StringComparison.OrdinalIgnoreCase)).ToList();

		// -BuildParts keeps only the builds whose metadata lists those parts
		if (BuildParts.Length > 0)
		{
			Builds = Builds.Where(build => CloudArtifactBuildParts.HasAll(build.Metadata, BuildParts)).ToList();
		}

		return Builds;
	}

	// Finds the build an entry names: an artifact name, a cook platform, or a one-configuration name ("Win64-Staged-Client-Test") matching a multi-configuration artifact; EntryParts gets the configuration parts to download.
	private FindBuildResponse FindNamedBuild(List<FindBuildResponse> FoundBuilds, string Entry, out List<string> EntryParts)
	{
		EntryParts = new List<string>();

		FindBuildResponse NamedBuild = FoundBuilds.FirstOrDefault(Build => Build.Name.Equals(Entry, StringComparison.OrdinalIgnoreCase));
		if (NamedBuild != null)
		{
			// Downloads the build parts of the configurations in the name ("...-Development+Test+Shipping")
			int NameConfigurationIndex = Entry.LastIndexOf('-');
			if (NameConfigurationIndex > 0)
			{
				IReadOnlyList<string> NamedBuildParts = CloudArtifactBuildParts.Get(NamedBuild.Metadata);
				string[] NamedConfigurations = NamedBuild.Metadata.FindIgnoreCase("configuration").AsString().Split('+');
				EntryParts.AddRange(Entry.Substring(NameConfigurationIndex + 1).Split('+')
					.Where(Part => NamedConfigurations.Contains(Part, StringComparer.OrdinalIgnoreCase))
					.Select(Part => NamedBuildParts.FirstOrDefault(Name => Name.Equals(Part, StringComparison.OrdinalIgnoreCase)))
					.Where(Part => Part != null));
			}
			return NamedBuild;
		}

		FindBuildResponse PlatformBuild = FilterBuilds(FoundBuilds, CookPlatform: Entry).FirstOrDefault();
		if (PlatformBuild != null)
		{
			return PlatformBuild;
		}

		int ConfigurationIndex = Entry.LastIndexOf('-');
		if (ConfigurationIndex > 0)
		{
			string NamePrefix = Entry.Substring(0, ConfigurationIndex + 1);
			string Configuration = Entry.Substring(ConfigurationIndex + 1);
			FindBuildResponse CombinedBuild = FoundBuilds.FirstOrDefault(Build => Build.Name.StartsWith(NamePrefix, StringComparison.OrdinalIgnoreCase)
				&& Build.Name.Substring(NamePrefix.Length).Split('+').Contains(Configuration, StringComparer.OrdinalIgnoreCase)
				&& CloudArtifactBuildParts.HasAll(Build.Metadata, [Configuration, .. BuildParts]));
			if (CombinedBuild != null)
			{
				Logger.LogInformation("No build is named {Entry}; using {Name}, which has a {Configuration} build part", Entry, CombinedBuild.Name, Configuration);
				EntryParts.Add(Configuration);
				return CombinedBuild;
			}
		}

		throw new AutomationException("No build at CL {0} is named {1}, or has the cook platform {1}{2}", Changelist, Entry, BuildParts.Length > 0 ? $" and the build parts {String.Join(", ", BuildParts)}" : "");
	}

	// Build parts to download: default plus -BuildParts and the entry's parts, or null (default part only) when the build lists no parts
	private List<string> GetBuildPartsToDownload(FindBuildResponse Build, List<string> EntryParts)
	{
		IReadOnlyList<string> BuildPartNames = CloudArtifactBuildParts.Get(Build.Metadata);
		List<string> RequestedParts = BuildParts.Concat(EntryParts ?? new List<string>()).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
		if (BuildPartNames.Count == 0)
		{
			return null;
		}
		if (RequestedParts.Count == 0)
		{
			string[] Configurations = Build.Metadata.FindIgnoreCase("configuration").AsString().Split('+', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
			// With no -BuildParts, every configuration part is downloaded
			List<string> ConfigurationParts = BuildPartNames.Where(Part => Configurations.Contains(Part, StringComparer.OrdinalIgnoreCase)).ToList();
			return ConfigurationParts.Count > 0 ? new List<string> { "default" }.Concat(ConfigurationParts).ToList() : null;
		}

		List<string> MissingParts = RequestedParts.Where(Part => !BuildPartNames.Contains(Part, StringComparer.OrdinalIgnoreCase)).ToList();
		if (MissingParts.Count > 0)
		{
			Logger.LogWarning("{Name} has no build parts {MissingParts}; downloading the others", Build.Name, String.Join(", ", MissingParts));
		}
		return new List<string> { "default" }.Concat(BuildPartNames.Where(Part => RequestedParts.Contains(Part, StringComparer.OrdinalIgnoreCase))).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
	}

	// Splits a '+' separated list of entries, keeping build names that contain '+' whole
	private static string[] SplitEntries(string Value, List<FindBuildResponse> FoundBuilds)
	{
		if (Value == null)
		{
			return null;
		}
		string[] Tokens = Value.Split('+');
		List<string> Entries = new List<string>();
		for (int Index = 0; Index < Tokens.Length;)
		{
			int Count = Enumerable.Range(1, Tokens.Length - Index).Reverse()
				.FirstOrDefault(Length => FoundBuilds.Any(Build => Build.Name.Equals(String.Join("+", Tokens, Index, Length), StringComparison.OrdinalIgnoreCase)), 1);
			Entries.Add(String.Join("+", Tokens, Index, Count));
			Index += Count;
		}
		return Entries.ToArray();
	}

	// Adds an entry's configuration parts to its build's list; several entries can name one build
	private static void AddEntryBuildParts(Dictionary<string, List<string>> EntryBuildParts, FindBuildResponse Build, List<string> EntryParts)
	{
		string BuildId = Build.BuildId.ToString();
		if (!EntryBuildParts.TryGetValue(BuildId, out List<string> Parts))
		{
			Parts = new List<string>();
			EntryBuildParts[BuildId] = Parts;
		}
		Parts.AddRange(EntryParts.Where(Part => !Parts.Contains(Part, StringComparer.OrdinalIgnoreCase)));
	}

	private void DownloadBuilds(ProjectParams Params)
	{
		string BuildTypeDesc = EnumExtensions.GetEnumDescription(BuildType);
		if (String.IsNullOrEmpty(BuildTypeDesc))
		{
			throw new AutomationException("Build type description is uncrecognized");
		}

		CloudStorageQueryBuilder query = new CloudStorageQueryBuilder();
		query.Equals("type", BuildTypeDesc);
		query.Equals("commit", Changelist);
		query.Equals("isPreflight", IsPreflight ? "true" : "false");
		if (!string.IsNullOrEmpty(Buildgroup))
		{
			query.Equals("buildgroup", Buildgroup);
		}

		string OverlayParam = ParseOptionalStringParam("Overlay");

		CbObject obj = query.Done();

		string SanitizedStream = StringId.Sanitize(Stream).ToString().Replace(".", "-", StringComparison.Ordinal);

		List<FindBuildResponse> foundBuilds = CloudStorageService.FindBuilds(ProjectPath.GetFileNameWithoutExtension(), BuildTypeDesc, SanitizedStream, obj).ToList();
		string[] BuildPlatforms = SplitEntries(BuildPlatform, foundBuilds);
		string[] Overlay = SplitEntries(OverlayParam, foundBuilds);
        List<FindBuildResponse> BuildsToDownload = new();
		List<FindBuildResponse> OverlayBuilds = new();
		// Configuration parts found for -BuildPlatform and -Overlay entries, by build id
		Dictionary<string, List<string>> EntryBuildParts = new();

		if (foundBuilds.Count > 0)
		{
			if (BuildPlatforms?.Length > 0)
			{
				foreach (string BuildPlatformEntry in BuildPlatforms)
				{
					FindBuildResponse NamedBuild = FindNamedBuild(foundBuilds, BuildPlatformEntry, out List<string> EntryParts);
					BuildsToDownload.Add(NamedBuild);
					AddEntryBuildParts(EntryBuildParts, NamedBuild, EntryParts);
				}
			}
			else
			{
				var ServerPlatformStrings = Params.ServerTargetPlatformInstances.Select(platform => platform.GetCookPlatform(true, false)).ToList();
				var ClientPlatformStrings = Params.ClientTargetPlatformInstances.Select(platform => platform.GetCookPlatform(false, true)).ToList();
				var GamePlatformStrings = Params.ClientTargetPlatformInstances.Select(platform => platform.GetCookPlatform(false, false)).ToList();

				if (DownloadServer)
				{
					ServerPlatformStrings.ForEach(platform => BuildsToDownload.AddRange(FilterBuilds(foundBuilds, CookPlatform: platform)));
				}

				if (DownloadClient)
				{
					ClientPlatformStrings.ForEach(platform => BuildsToDownload.AddRange(FilterBuilds(foundBuilds, CookPlatform: platform)));
				}

				if (DownloadGame)
				{
					GamePlatformStrings.ForEach(platform => BuildsToDownload.AddRange(FilterBuilds(foundBuilds, CookPlatform: platform)));
				}
			}

			BuildsToDownload = BuildsToDownload.DistinctBy(Build => Build.Name).ToList();

			if (Overlay?.Length > 0)
			{
				foreach (string OverlayBuild in Overlay)
				{
					FindBuildResponse NamedBuild = FindNamedBuild(foundBuilds, OverlayBuild, out List<string> EntryParts);
					OverlayBuilds.Add(NamedBuild);
					AddEntryBuildParts(EntryBuildParts, NamedBuild, EntryParts);
				}
			}
		}

		if (DryRun)
		{
			Logger.LogInformation("Will be performing a dry run");
		}

		if (BuildsToDownload.Count == 0)
		{
			Logger.LogWarning("No builds found at CL {} matching the parameters", Changelist);
			return;
		}

        foreach (FindBuildResponse Build in BuildsToDownload)
        {
            Logger.LogInformation("Build to download {Name}:{BuildId}", Build.Name, Build.BuildId);
        }

        foreach (FindBuildResponse Build in BuildsToDownload)
        {
			DirectoryReference BaseDir;
			//DirectoryReference FinalDownloadDir = DirectoryReference.Combine(new DirectoryReference(Params.BaseStageDirectory), Build.Metadata.Find("cookPlatform").AsString());
			if (BuildType == BuildTypeEnum.Snapshot)
			{
				BaseDir = new DirectoryReference(Path.Combine(Params.RawProjectPath.Directory.FullName, "Saved", "Cooked"));
			}
			else
			{
				BaseDir = new DirectoryReference(Params.BaseStageDirectory);
			}

			DirectoryReference FinalDownloadDir = DirectoryReference.Combine(BaseDir, Build.Metadata.Find("cookPlatform").AsString());
            
			Logger.LogInformation("Downloading {Name}:{BuildId} to {FinalDownloadDir}", Build.Name, Build.BuildId, FinalDownloadDir);

			if (!DryRun)
			{
				List<string> ExcludeFiles = null;
				if(SkipContentInStaged)
				{
					ExcludeFiles =
					[
						"*.pak",
						"*.utoc",
						"*.ucas",
						"*.uregs"
					];
				}

				CloudStorageService.DownloadBuildEx(Build.BucketId, Build.BuildId, FinalDownloadDir, downloadOptions: new CloudBuildDownloadOptions
				{
					AssumeHttp2 = true,
					BoostWorkers = true,
					IncludedBuildParts = GetBuildPartsToDownload(Build, EntryBuildParts.GetValueOrDefault(Build.BuildId.ToString()))
				},
				includeFiles: null, excludeFiles: ExcludeFiles);

				foreach (FindBuildResponse OverlayBuild in OverlayBuilds)
				{
					CloudStorageService.DownloadBuild(OverlayBuild.BucketId, OverlayBuild.BuildId, FinalDownloadDir, downloadOptions: new CloudBuildDownloadOptions
					{
						AssumeHttp2 = true,
						BoostWorkers = true,
						Append = true,
						IncludedBuildParts = GetBuildPartsToDownload(OverlayBuild, EntryBuildParts.GetValueOrDefault(OverlayBuild.BuildId.ToString()))
					});
				}
			}
        }
    }

	private struct CloudStorageConfig
	{
		public string Host = "";
		public string BuildsNamespace = "";
		public string OAuthProviderIdentifier = "";

		public CloudStorageConfig()
		{
		}
	}

	private List<string> GetCookPlatforms(ProjectParams Params)
	{
		var PlatformsSet = new HashSet<string>();

		if (!Params.NoClient)
		{
			foreach (var ClientPlatform in Params.ClientTargetPlatforms)
			{
				var PlatformDescriptor = Params.GetCookedDataPlatformForClientTarget(ClientPlatform);
				string CookPlatform = Platform.Platforms[PlatformDescriptor].GetCookPlatform(false, Params.Client);
				PlatformsSet.Add(CookPlatform);
			}
		}

		if (Params.DedicatedServer)
		{
			foreach (var ServerPlatform in Params.ServerTargetPlatforms)
			{
				var PlatformDescriptor = Params.GetCookedDataPlatformForServerTarget(ServerPlatform);
				string CookPlatform = Platform.Platforms[PlatformDescriptor].GetCookPlatform(true, false);
				PlatformsSet.Add(CookPlatform);
			}
		}

		if (!String.IsNullOrEmpty(BuildPlatform))
		{
			PlatformsSet.AddRange(BuildPlatform.Split('+'));
		}

		return PlatformsSet.ToList();
	}

	private void ImportSnapshot(ProjectParams Params)
	{

		ConfigHierarchy HostPlatformConfig = Params.EngineConfigs[HostPlatform.Current.HostEditorPlatform];
		if (!HostPlatformConfig.TryGetValueGeneric("StorageServers", "Cloud", out CloudStorageConfig cloudConfig))
		{
			throw new AutomationException("Failed to read config values for storage servers");
		}

		UnrealCloudDDCBuildIndex Index = new UnrealCloudDDCBuildIndex(cloudConfig.Host.Split(";")[0], cloudConfig.BuildsNamespace, cloudConfig.OAuthProviderIdentifier, (string app, string commandLine) => CommandUtils.Run(app, commandLine));
		DirectoryReference CookOutputDir;
		if (String.IsNullOrEmpty(Params.CookOutputDir))
		{
			CookOutputDir = new DirectoryReference(Path.Combine(Params.RawProjectPath.Directory.FullName, "Saved", "Cooked", "{Platform}"));
		}
		else
		{
			CookOutputDir = new DirectoryReference(Params.CookOutputDir);
		}

		foreach (string CookPlatform in GetCookPlatforms(Params))
		{
			string Platform;
			string Runtime;

			if (CookPlatform.EndsWith("client", StringComparison.OrdinalIgnoreCase))
			{
				Platform = CookPlatform.Substring(0, CookPlatform.Length - "client".Length);
				Runtime = "client";
			}
			else if (CookPlatform.EndsWith("server", StringComparison.OrdinalIgnoreCase))
			{
				Platform = CookPlatform.Substring(0, CookPlatform.Length - "server".Length);
				Runtime = "server";
			}
			else
			{
				Platform = CookPlatform;
				Runtime = "game";
			}

			EpicGames.ProjectStore.Build Snapshot = Index.GetBuild(Stream, ProjectPath.GetFileNameWithoutExtension(), Platform, Runtime, Int32.Parse(Changelist), ClosestSnapshot);
			if (!DryRun)
			{
				Snapshot.Import(Params.RawProjectPath, CookOutputDir, false, false);
			}
		}
	}

	private bool IsEditorRunning(ProjectParams Params)
	{
		Process[] ProcessArr = Process.GetProcesses();
		Regex EditorRegex = new Regex(@"UnrealEditor.*\.exe");
		foreach (var process in ProcessArr)
		{
			// Skip the system and the idle process
			if (process.Id == 0 || process.Id == 4)
			{
				continue;
			}

			try
			{
				if (process.HasExited)
				{
					continue;
				}

				FileReference ProcessFile = new FileReference(process.MainModule.FileName);
				string ProcessFileName = ProcessFile.GetFileName();
				if (EditorRegex.Match(ProcessFileName).Success)
				{
					return ProcessFile.IsUnderDirectory(Unreal.EngineDirectory);
				}
			}
			catch (Win32Exception)
			{
				// A Win32 exception means that this is a system process without any Modules
				continue;
			}
		}

		return false;
	}

	private ICloudStorage CloudStorageService;

	//string _BuildType;
	BuildTypeEnum? _BuildType;
	private BuildTypeEnum? BuildType
	{
		get
		{
			if (_BuildType == null)
			{
				String CmdBuildType = ParseOptionalStringParam("BuildType");
				if (String.IsNullOrEmpty(CmdBuildType))
				{
					_BuildType = BuildTypeEnum.Unspecified;
				}
				else if (!Enum.TryParse(CmdBuildType, true, out BuildTypeEnum OutBuildType))
				{
					EnumDescription BuildTypeDescriptions = EnumExtensions.ConvertEnumWithDescription<BuildTypeEnum>();
					int BuildTypeIndex = BuildTypeDescriptions.Descriptions.IndexOf(CmdBuildType);
					if (BuildTypeIndex < 0)
					{
						String PossibleValues = String.Join("', '", Enum.GetNames(typeof(BuildTypeEnum)));
						throw new AutomationException("Unrecognized build type {0}. Possible build types are '{1}'.", CmdBuildType, PossibleValues);
					}
					else
					{
						_BuildType = (BuildTypeEnum)BuildTypeIndex;
					}
				}
				else
				{
					//_BuildType = EnumExtensions.GetEnumNameOrDescription(OutBuildType);
					_BuildType = OutBuildType;
				}
			}

			return _BuildType;
		}
	}

	string Stream;
	string Changelist;
	string Buildgroup = null;
	bool IsPreflight = false;
	FileReference ProjectPath;
	string BuildPlatform;
	// Build parts to download in addition to the default part ('+' separated), e.g. a configuration ("Test")
	string[] BuildParts = [];
	bool DownloadServer;
	bool DownloadClient;
	bool DownloadGame;
	bool DownloadSnapshot;
	bool ClosestSnapshot;
	bool SkipContentInStaged;

	bool SyncUGS;
	bool DownloadBuild;
	bool DryRun;

	FileReference UGSExePath;
	FileReference ZenExePath;
	// TODO: Add support for build config once established how PL2 wants to pass in build configs. Currently it uses build platform which contains the full set: platform, config, executable type
	BuildVariant BuildConfigType;
}
