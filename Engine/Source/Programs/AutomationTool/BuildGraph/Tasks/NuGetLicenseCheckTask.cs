// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Data;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using AutomationUtils;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a NuGetLicenseCheck task
	/// </summary>
	public class NuGetLicenseCheckTaskParameters
	{
		/// <summary>
		/// Base directory for running the command
		/// </summary>
		[TaskParameter]
		public string BaseDir { get; set; }

		/// <summary>
		/// Optional project or solution file to enumerate packages from. When set, passed as the first argument to 'dotnet list package'
		/// so the enumeration targets that file explicitly instead of relying on cwd auto-detection. Use this when BaseDir contains
		/// multiple project/solution files (e.g. a .csproj sitting next to a .slnx) and you want to scope the license check to one.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string Project { get; set; }

		/// <summary>
		/// Specifies a list of packages to ignore for version checks, separated by semicolons. Optional version number may be specified with 'name@version' syntax.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string IgnorePackages { get; set; }

		/// <summary>
		/// Directory containing allowed licenses
		/// </summary>
		[TaskParameter(Optional = true)]
		public DirectoryReference LicenseDir { get; set; }

		/// <summary>
		/// Path to a csv file to write with list of packages and their licenses
		/// </summary>
		[TaskParameter(Optional = true)]
		public FileReference CsvFile { get; set; }

		/// <summary>
		/// Override path to dotnet executable
		/// </summary>
		[TaskParameter(Optional = true)]
		public FileReference DotNetPath { get; set; }
	}

	/// <summary>
	/// Verifies which licenses are in use by nuget dependencies
	/// </summary>
	[TaskElement("NuGet-LicenseCheck", typeof(NuGetLicenseCheckTaskParameters))]
	public class NuGetLicenseCheckTask : SpawnTaskBase
	{
		class LicenseConfig
		{
			public List<string> Urls { get; set; } = new List<string>();
		}

		private static readonly JsonSerializerOptions s_licenseConfigSerializerOptions = new() { PropertyNameCaseInsensitive = true, AllowTrailingCommas = true, ReadCommentHandling = JsonCommentHandling.Skip };

		readonly NuGetLicenseCheckTaskParameters _parameters;

		/// <summary>
		/// Construct a NuGetLicenseCheckTask task
		/// </summary>
		/// <param name="parameters">Parameters for the task</param>
		public NuGetLicenseCheckTask(NuGetLicenseCheckTaskParameters parameters)
		{
			_parameters = parameters;
		}

		enum PackageState
		{
			None,
			IgnoredViaArgs,
			MissingPackageFolder,
			MissingPackageDescriptor,
			Valid,
		}

		class PackageInfo
		{
			public string Name;
			public string Version;
			public string ProjectUrl;
			public LicenseInfo License;
			public string LicenseSource;
			public PackageState State;
			public FileReference Descriptor;
		}

		class LicenseInfo
		{
			public IoHash Hash;
			public string Text;
			public string NormalizedText;
			public string Extension;
			public bool Approved;
			public FileReference File;
		}

		static LicenseInfo FindOrAddLicense(Dictionary<IoHash, LicenseInfo> licenses, string text, string extension)
		{
			string normalizedText = text;
			normalizedText = Regex.Replace(normalizedText, @"^\s+", "", RegexOptions.Multiline);
			normalizedText = Regex.Replace(normalizedText, @"\s+$", "", RegexOptions.Multiline);
			normalizedText = Regex.Replace(normalizedText, "^(?:MIT License|The MIT License \\(MIT\\))\n", "", RegexOptions.Multiline);
			normalizedText = Regex.Replace(normalizedText, "^Copyright \\(c\\)[^\n]*\\s*(?:All rights reserved\\.?\\s*)?", "", RegexOptions.Multiline);
			normalizedText = Regex.Replace(normalizedText, @"\s+", " ");
			normalizedText = normalizedText.Trim();

			byte[] data = Encoding.UTF8.GetBytes(normalizedText);
			IoHash hash = IoHash.Compute(data);

			LicenseInfo licenseInfo;
			if (!licenses.TryGetValue(hash, out licenseInfo))
			{
				licenseInfo = new LicenseInfo();
				licenseInfo.Hash = hash;
				licenseInfo.Text = text;
				licenseInfo.NormalizedText = normalizedText;
				licenseInfo.Extension = extension;
				licenses.Add(hash, licenseInfo);
			}
			return licenseInfo;
		}

		/// <summary>
		/// ExecuteAsync the task.
		/// </summary>
		/// <param name="job">Information about the current job</param>
		/// <param name="buildProducts">Set of build products produced by this node.</param>
		/// <param name="tagNameToFileSet">Mapping from tag names to the set of files they include</param>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			FileReference dotNetPath = _parameters.DotNetPath ?? Unreal.DotnetPath;

			IProcessResult nuGetOutput = await ExecuteAsync(dotNetPath.FullName, $"nuget locals global-packages --list", logOutput: false);
			if (nuGetOutput.ExitCode != 0)
			{
				throw new AutomationException("DotNet terminated with an exit code indicating an error ({0})", nuGetOutput.ExitCode);
			}

			List<DirectoryReference> nuGetPackageDirs = new List<DirectoryReference>();
			foreach (string line in nuGetOutput.Output.Split('\n'))
			{
				int colonIdx = line.IndexOf(':', StringComparison.Ordinal);
				if (colonIdx != -1)
				{
					DirectoryReference nuGetPackageDir = new DirectoryReference(line.Substring(colonIdx + 1).Trim());
					Logger.LogInformation("Using NuGet package directory: {Path}", nuGetPackageDir);
					nuGetPackageDirs.Add(nuGetPackageDir);
				}
			}

			const string UnknownPrefix = "Unknown-";

			string listArguments = String.IsNullOrEmpty(_parameters.Project)
				? "list package --include-transitive"
				: $"list \"{_parameters.Project}\" package --include-transitive";
			IProcessResult packageListOutput = await ExecuteAsync(dotNetPath.FullName, listArguments, workingDir: _parameters.BaseDir, logOutput: false);
			if (packageListOutput.ExitCode != 0)
			{
				throw new AutomationException("DotNet terminated with an exit code indicating an error ({0})", packageListOutput.ExitCode);
			}

			Dictionary<string, PackageInfo> packages = new Dictionary<string, PackageInfo>();
			foreach (string line in packageListOutput.Output.Split('\n'))
			{
				Match match = Regex.Match(line, @"^\s*>\s*([^\s]+)\s+(?:[^\s]+\s+)?([^\s]+)\s*$");
				if (match.Success)
				{
					PackageInfo info = new PackageInfo();
					info.Name = match.Groups[1].Value;
					info.Version = match.Groups[2].Value;
					packages.TryAdd($"{info.Name}@{info.Version}", info);
				}
			}

			DirectoryReference packageRootDir = DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.UserProfile), ".nuget", "packages");
			if (!DirectoryReference.Exists(packageRootDir))
			{
				throw new AutomationException("Missing NuGet package cache at {0}", packageRootDir);
			}

			HashSet<string> licenseUrls = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

			Dictionary<IoHash, LicenseInfo> licenses = new Dictionary<IoHash, LicenseInfo>();
			if (_parameters.LicenseDir != null)
			{
				Logger.LogInformation("Reading allowed licenses from {LicenseDir}", _parameters.LicenseDir);
				foreach (FileReference file in DirectoryReference.EnumerateFiles(_parameters.LicenseDir))
				{
					if (!file.GetFileName().StartsWith(UnknownPrefix, StringComparison.OrdinalIgnoreCase))
					{
						try
						{
							if (file.HasExtension(".json"))
							{
								byte[] data = await FileReference.ReadAllBytesAsync(file);
								LicenseConfig config = JsonSerializer.Deserialize<LicenseConfig>(data, s_licenseConfigSerializerOptions);
								licenseUrls.UnionWith(config.Urls);
							}
							else if (file.HasExtension(".txt") || file.HasExtension(".html") || file.HasExtension(".md"))
							{
								string text = await FileReference.ReadAllTextAsync(file);
								LicenseInfo license = FindOrAddLicense(licenses, text, file.GetFileNameWithoutExtension());
								license.File = file;
								license.Approved = true;
							}
						}
						catch (Exception ex)
						{
							throw new AutomationException(ex, $"Error parsing {file}: {ex.Message}");
						}
					}
				}
			}

			HashSet<string> ignorePackages = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			if (_parameters.IgnorePackages != null)
			{
				ignorePackages.UnionWith(_parameters.IgnorePackages.Split(';'));
			}

			Dictionary<string, LicenseInfo> licenseUrlToInfo = new Dictionary<string, LicenseInfo>(StringComparer.OrdinalIgnoreCase);
			foreach (PackageInfo info in packages.Values)
			{
				if (ignorePackages.Contains(info.Name) || ignorePackages.Contains($"{info.Name}@{info.Version}"))
				{
					info.State = PackageState.IgnoredViaArgs;
					continue;
				}

				DirectoryReference packageDir = nuGetPackageDirs.Select(x => DirectoryReference.Combine(x, info.Name.ToLowerInvariant(), info.Version.ToLowerInvariant())).FirstOrDefault(x => DirectoryReference.Exists(x));
				if (packageDir == null)
				{
					info.State = PackageState.MissingPackageFolder;
					continue;
				}

				info.Descriptor = FileReference.Combine(packageDir, $"{info.Name.ToLowerInvariant()}.nuspec");
				if (!FileReference.Exists(info.Descriptor))
				{
					info.State = PackageState.MissingPackageDescriptor;
					continue;
				}

				using (Stream stream = FileReference.Open(info.Descriptor, FileMode.Open, FileAccess.Read, FileShare.Read))
				{
					using XmlTextReader xmlReader = new XmlTextReader(stream);
					xmlReader.Namespaces = false;

					XmlDocument xmlDocument = new XmlDocument();
					xmlDocument.Load(xmlReader);

					XmlNode projectUrlNode = xmlDocument.SelectSingleNode("/package/metadata/projectUrl");
					info.ProjectUrl = projectUrlNode?.InnerText;

					if (info.License == null)
					{
						XmlNode licenseNode = xmlDocument.SelectSingleNode("/package/metadata/license");
						if (licenseNode?.Attributes["type"]?.InnerText?.Equals("file", StringComparison.Ordinal) ?? false)
						{
							FileReference licenseFile = FileReference.Combine(packageDir, licenseNode.InnerText);
							if (FileReference.Exists(licenseFile))
							{
								string text = await FileReference.ReadAllTextAsync(licenseFile);
								info.License = FindOrAddLicense(licenses, text, licenseFile.GetExtension());
								info.LicenseSource = licenseFile.FullName;
							}
						}
					}

					if (info.License == null)
					{
						XmlNode licenseUrlNode = xmlDocument.SelectSingleNode("/package/metadata/licenseUrl");

						string licenseUrl = licenseUrlNode?.InnerText;
						if (licenseUrl != null)
						{
							licenseUrl = Regex.Replace(licenseUrl, @"^https://github.com/(.*)/blob/(.*)$", @"https://raw.githubusercontent.com/$1/$2");
							info.LicenseSource = licenseUrl;

							if (!licenseUrlToInfo.TryGetValue(licenseUrl, out info.License))
							{
								using HttpResponseMessage response = await HttpClientSingleton<NuGetLicenseCheckTask>.Client.GetAsync(licenseUrl);
								if (!response.IsSuccessStatusCode)
								{
									Logger.LogError("Unable to fetch license from {LicenseUrl}", licenseUrl);
								}
								else
								{
									string text = await response.Content.ReadAsStringAsync();
									string type = (response.Content.Headers.ContentType?.MediaType == "text/html") ? ".html" : ".txt";
									info.License = FindOrAddLicense(licenses, text, type);
									if (!info.License.Approved)
									{
										info.License.Approved = licenseUrls.Contains(licenseUrl);
									}
									licenseUrlToInfo.Add(licenseUrl, info.License);
								}
							}
						}
					}
				}

				info.State = PackageState.Valid;
			}

			Logger.LogInformation("Referenced Packages:");
			Logger.LogInformation("");
			foreach (PackageInfo info in packages.Values.OrderBy(x => x.Name).ThenBy(x => x.Version))
			{
				switch (info.State)
				{
					case PackageState.IgnoredViaArgs:
						Logger.LogInformation("  {Name,-60} {Version,-10} Explicitly ignored via task arguments", info.Name, info.Version);
						break;
					case PackageState.MissingPackageFolder:
						Logger.LogInformation("  {Name,-60} {Version,-10} NuGet package not found", info.Name, info.Version);
						break;
					case PackageState.MissingPackageDescriptor:
						Logger.LogWarning("  {Name,-60} {Version,-10} Missing package descriptor: {NuSpecFile}", info.Name, info.Version, info.Descriptor);
						break;
					case PackageState.Valid:
						if (info.License == null)
						{
							Logger.LogError("  {Name,-60} {Version,-10} No license metadata found", info.Name, info.Version);
						}
						else if (!info.License.Approved)
						{
							Logger.LogWarning("  {Name,-60} {Version,-10} {Hash}", info.Name, info.Version, info.License.Hash);
						}
						else
						{
							Logger.LogInformation("  {Name,-60} {Version,-10} {Hash}", info.Name, info.Version, info.License.Hash);
						}
						break;
					default:
						Logger.LogError("  {Name,-60} {Version,-10} Unhandled state: {State}", info.Name, info.Version, info.State);
						break;
				}
			}

			Dictionary<LicenseInfo, List<PackageInfo>> missingLicenses = new Dictionary<LicenseInfo, List<PackageInfo>>();
			foreach (PackageInfo packageInfo in packages.Values)
			{
				if (packageInfo.License != null && !packageInfo.License.Approved)
				{
					List<PackageInfo> licensePackages;
					if (!missingLicenses.TryGetValue(packageInfo.License, out licensePackages))
					{
						licensePackages = new List<PackageInfo>();
						missingLicenses.Add(packageInfo.License, licensePackages);
					}
					licensePackages.Add(packageInfo);
				}
			}

			if (missingLicenses.Count > 0)
			{
				DirectoryReference licenseDir = _parameters.LicenseDir ?? DirectoryReference.Combine(Unreal.RootDirectory, "Engine", "Saved", "Licenses");
				DirectoryReference.CreateDirectory(licenseDir);

				Logger.LogInformation("");
				Logger.LogInformation("Missing licenses:");
				foreach ((LicenseInfo missingLicense, List<PackageInfo> missingLicensePackages) in missingLicenses.OrderBy(x => x.Key.Hash))
				{
					FileReference outputFile = FileReference.Combine(licenseDir, $"{UnknownPrefix}{missingLicense.Hash}{missingLicense.Extension}");
					await FileReference.WriteAllTextAsync(outputFile, missingLicense.Text);

					Logger.LogInformation("");
					Logger.LogInformation("  {LicenseFile}", outputFile);
					foreach (PackageInfo licensePackage in missingLicensePackages)
					{
						Logger.LogInformation("  -> {Name} {Version} ({Source})", licensePackage.Name, licensePackage.Version, licensePackage.LicenseSource);
					}
				}
			}

			if (_parameters.CsvFile != null)
			{
				Logger.LogInformation("Writing {File}", _parameters.CsvFile);
				DirectoryReference.CreateDirectory(_parameters.CsvFile.Directory);
				using (StreamWriter writer = new StreamWriter(_parameters.CsvFile.FullName))
				{
					await writer.WriteLineAsync($"Package,Version,Project Url,License Url,License Hash,License File");
					foreach (PackageInfo packageInfo in packages.Values)
					{
						string relativeLicensePath = "";
						if (packageInfo.License?.File != null)
						{
							relativeLicensePath = packageInfo.License.File.MakeRelativeTo(_parameters.CsvFile.Directory);
						}

						string licenseUrl = "";
						if (packageInfo.LicenseSource != null && packageInfo.LicenseSource.StartsWith("http", StringComparison.OrdinalIgnoreCase))
						{
							licenseUrl = packageInfo.LicenseSource;
						}

						await writer.WriteLineAsync($"\"{packageInfo.Name}\",\"{packageInfo.Version}\",{packageInfo.ProjectUrl},{licenseUrl},{packageInfo.License?.Hash},{relativeLicensePath}");
					}
				}
			}
		}

		/// <summary>
		/// Output this task out to an XML writer.
		/// </summary>
		public override void Write(XmlWriter writer)
		{
			Write(writer, _parameters);
		}

		/// <summary>
		/// Find all the tags which are used as inputs to this task
		/// </summary>
		/// <returns>The tag names which are read by this task</returns>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			yield break;
		}

		/// <summary>
		/// Find all the tags which are modified by this task
		/// </summary>
		/// <returns>The tag names which are modified by this task</returns>
		public override IEnumerable<string> FindProducedTagNames()
		{
			yield break;
		}
	}
}
