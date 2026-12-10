// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading.Tasks;
using System.Xml;

using EpicGames.Core;
using EpicGames.ProjectStore;

using Microsoft.Extensions.Logging;

using UnrealBuildBase;

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for a task that imports snapshots into ZenServer
	/// </summary>
	public class ZenImportSnapshotTaskParameters
	{
		/// <summary>
		/// The project into which snapshots should be imported
		/// </summary>
		[TaskParameter]
		public FileReference Project { get; set; }

		/// <summary>
		/// A file to read with information about the snapshots to be imported
		/// </summary>
		[TaskParameter(Optional = true)]
		public FileReference SnapshotDescriptorFile { get; set; }

		/// <summary>
		/// A JSON blob with information about the snapshots to be imported
		/// </summary>
		[TaskParameter(Optional = true)]
		public string SnapshotDescriptorJSON { get; set; }

		/// <summary>
		/// Optional. Where to look for the ue.projectstore file.
		/// The pattern {Platform} can be used for importing multiple platforms at once.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string OverridePlatformCookedDir { get; set; }

		/// <summary>
		/// Optional. If true, force import of the oplog (corresponds to --force on the Zen command line).
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool ForceImport { get; set; } = false;

		/// <summary>
		/// Optional. If true, import oplogs asynchronously (corresponds to --async on the Zen command line).
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool AsyncImport { get; set; } = false;

		/// <summary>
		/// Optional. Remote zenserver host to import snapshots into.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string RemoteZenHost { get; set; }

		/// <summary>
		/// Optional. Port on remote host which zenserver is listening on.
		/// </summary>
		[TaskParameter(Optional = true)]
		public int RemoteZenPort { get; set; } = 8558;

		/// <summary>
		/// Optional. Destination project ID to import snapshots into.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string DestinationProjectId { get; set; }

		/// <summary>
		/// Optional. The ue.projectstore the cook wrote; {Platform} is substituted as in OverridePlatformCookedDir. When it names a
		/// zenserver that was not local to the cooking machine, the cooked data is read from there: the file is installed as the
		/// platform's ue.projectstore and the snapshot is not imported. A projectstore naming a local zenserver is ignored.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string ProjectStoreFile { get; set; }
	}

	/// <summary>
	/// Imports a snapshot from a specified destination to Zen.
	/// </summary>
	[TaskElement("ZenImportSnapshot", typeof(ZenImportSnapshotTaskParameters))]
	public class ZenImportSnapshotTask : BgTaskImpl
	{
		/// <summary>
		/// Enumeration of different storage options for snapshots.
		/// </summary>
		public enum SnapshotStorageType
		{
			/// <summary>
			/// A reserved non-valid storage type for snapshots.
			/// </summary>
			Invalid,
			/// <summary>
			/// Snapshot stored in cloud repositories such as Unreal Cloud DDC.
			/// </summary>
			Cloud,
			/// <summary>
			/// Snapshot stored in a zenserver.
			/// </summary>
			Zen,
			/// <summary>
			/// Snapshot stored as a file on disk.
			/// </summary>
			File,
			/// <summary>
			/// Snapshot stored in Unreal Cloud builds API.
			/// </summary>
			Builds,
		}

		/// <summary>
		/// Metadata about a snapshot
		/// </summary>
		class SnapshotDescriptor
		{
			/// <summary>
			/// Name of the snapshot
			/// </summary>
			public string Name { get; set; }

			/// <summary>
			/// Storage type used for the snapshot
			/// </summary>
			public SnapshotStorageType Type { get; set; }

			/// <summary>
			/// Target platform for this snapshot
			/// </summary>
			public string TargetPlatform { get; set; }

			/// <summary>
			/// For cloud or Zen snapshots, the host they are stored on.
			/// </summary>
			public string Host { get; set; }

			/// <summary>
			/// For Zen snapshots, the project ID to import from.
			/// </summary>
			public string ProjectId { get; set; }

			/// <summary>
			/// For Zen snapshots, the oplog ID to import from.
			/// </summary>
			public string OplogId { get; set; }

			/// <summary>
			/// For cloud snapshots, the namespace they are stored in.
			/// </summary>
			public string Namespace { get; set; }

			/// <summary>
			/// For cloud snapshots, the bucket they are stored in.
			/// </summary>
			public string Bucket { get; set; }

			/// <summary>
			/// For cloud snapshots, the key they are stored in.
			/// </summary>
			public string Key { get; set; }

			/// <summary>
			/// For builds snapshots, the builds ID that identifies them.
			/// </summary>
			[JsonPropertyName("builds-id")]
			public string BuildsId { get; set; }

			/// <summary>
			/// For file snapshots, the directory it is stored in.
			/// </summary>
			public string Directory { get; set; }

			/// <summary>
			/// For file snapshots, the filename (not including path) that they are stored in.
			/// </summary>
			public string Filename { get; set; }
		}

		/// <summary>
		/// A collection of one or more snapshot descriptors
		/// </summary>
		class SnapshotDescriptorCollection
		{
			/// <summary>
			/// The list of snapshots contained within this collection.
			/// </summary>
			public List<SnapshotDescriptor> Snapshots { get; set; }
		}

		/// <summary>
		/// Parameters for the task
		/// </summary>
		readonly ZenImportSnapshotTaskParameters _parameters;

		/// <summary>
		/// Constructor.
		/// </summary>
		/// <param name="parameters">Parameters for this task.</param>
		public ZenImportSnapshotTask(ZenImportSnapshotTaskParameters parameters)
		{
			_parameters = parameters;	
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

		private static void RunAndLogWithoutSpew(string app, string commandLine)
		{
			ProcessResult.SpewFilterCallbackType silentOutputFilter = new ProcessResult.SpewFilterCallbackType(line =>
				{
					return null;
				});
			try
			{
				CommandUtils.RunAndLog(CommandUtils.CmdEnv, app, commandLine, MaxSuccessCode: 0, Options: CommandUtils.ERunOptions.Default, SpewFilterCallback: silentOutputFilter);
			}
			catch (CommandUtils.CommandFailedException e)
			{
				throw new AutomationException("Zen command failed: {0}", e.ToString());
			}
		}

		private static FileReference ZenExeFileReference()
		{
			return ResolveFile(String.Format("Engine/Binaries/{0}/zen{1}", HostPlatform.Current.HostEditorPlatform.ToString(), RuntimeInformation.IsOSPlatform(OSPlatform.Windows) ? ".exe" : ""));
		}

		private static void ZenLaunch(FileReference projectFile)
		{
			FileReference zenLaunchExe = ResolveFile(String.Format("Engine/Binaries/{0}/ZenLaunch{1}", HostPlatform.Current.HostEditorPlatform.ToString(), RuntimeInformation.IsOSPlatform(OSPlatform.Windows) ? ".exe" : ""));

			StringBuilder zenLaunchCommandline = new StringBuilder();
			zenLaunchCommandline.AppendFormat("{0} -SponsorProcessID={1}", CommandUtils.MakePathSafeToUseWithCommandLine(projectFile.FullName), Environment.ProcessId);

			CommandUtils.RunAndLog(CommandUtils.CmdEnv, zenLaunchExe.FullName, zenLaunchCommandline.ToString(), Options: CommandUtils.ERunOptions.Default);
		}

		private class LowerCaseNamingPolicy : JsonNamingPolicy
		{
			public override string ConvertName(string name) => name.ToLowerInvariant();
		}

		private static JsonSerializerOptions GetDefaultJsonSerializerOptions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions();
			options.AllowTrailingCommas = true;
			options.ReadCommentHandling = JsonCommentHandling.Skip;
			options.PropertyNameCaseInsensitive = true;
			options.PropertyNamingPolicy = new LowerCaseNamingPolicy();
			options.Converters.Add(new JsonStringEnumConverter());
			return options;
		}

		private static SnapshotDescriptorCollection GetDescriptors(ZenImportSnapshotTaskParameters parameters)
		{
			SnapshotDescriptorCollection descriptors = new SnapshotDescriptorCollection();
			descriptors.Snapshots = new List<SnapshotDescriptor>();

			if (parameters.SnapshotDescriptorFile == null && String.IsNullOrEmpty(parameters.SnapshotDescriptorJSON))
			{
				throw new AutomationException("Must provide one of either SnapshotDescriptorFile or SnapshotDescriptorJSON");
			}

			if (parameters.SnapshotDescriptorFile != null)
			{
				if (!FileReference.Exists(parameters.SnapshotDescriptorFile))
				{
					throw new AutomationException("Snapshot descriptor file {0} does not exist", parameters.SnapshotDescriptorFile.FullName);
				}

				try
				{
					byte[] data = FileReference.ReadAllBytes(parameters.SnapshotDescriptorFile);
					SnapshotDescriptorCollection fileDescriptors = JsonSerializer.Deserialize<SnapshotDescriptorCollection>(data, GetDefaultJsonSerializerOptions());
					descriptors.Snapshots.AddRange(fileDescriptors.Snapshots);
				}
				catch (Exception)
				{
					throw new AutomationException("Failed to deserialize snapshot descriptors from file {0}", parameters.SnapshotDescriptorFile.FullName);
				}
			}

			if (!String.IsNullOrEmpty(parameters.SnapshotDescriptorJSON))
			{
				try 
				{
					SnapshotDescriptorCollection jsonDescriptors = JsonSerializer.Deserialize<SnapshotDescriptorCollection>(parameters.SnapshotDescriptorJSON, GetDefaultJsonSerializerOptions());
					descriptors.Snapshots.AddRange(jsonDescriptors.Snapshots);
				}
				catch (Exception)
				{
					throw new AutomationException("Failed to deserialize snapshot descriptors from property SnapshotDescriptorJSON");
				}
			}

			return descriptors;
		}

		private DirectoryReference GetPlatformCookedDirectory(string platform)
		{
			if (String.IsNullOrEmpty(_parameters.OverridePlatformCookedDir))
			{
				return DirectoryReference.Combine(_parameters.Project.Directory, "Saved", "Cooked", platform);
			}
			return new DirectoryReference(_parameters.OverridePlatformCookedDir.Replace("{Platform}", platform, StringComparison.InvariantCultureIgnoreCase));
		}

		/// <summary>
		/// Installs ProjectStoreFile as the platform's ue.projectstore when it names a zenserver that was not local to the cooking
		/// machine, so that later steps read the cooked data from that zenserver. False when the snapshot has to be imported instead.
		/// Without a platform (no snapshot descriptor to take it from) the platform is the oplog name recorded in the file, less
		/// its shard id, which is how the cook names the platform's oplog.
		/// </summary>
		private bool TryInstallRemoteProjectStore(string platform)
		{
			if (String.IsNullOrEmpty(_parameters.ProjectStoreFile))
			{
				return false;
			}
			if (platform == null && _parameters.ProjectStoreFile.Contains("{Platform}", StringComparison.InvariantCultureIgnoreCase))
			{
				return false;
			}

			FileReference sourceFile = new FileReference(platform == null ? _parameters.ProjectStoreFile : _parameters.ProjectStoreFile.Replace("{Platform}", platform, StringComparison.InvariantCultureIgnoreCase));
			if (!FileReference.Exists(sourceFile))
			{
				Logger.LogInformation("No cook projectstore at {File}; importing the {Platform} snapshot", sourceFile, platform ?? "requested");
				return false;
			}

			ProjectStoreData projectStore;
			try
			{
				projectStore = JsonSerializer.Deserialize<ProjectStoreData>(FileReference.ReadAllBytes(sourceFile), GetDefaultJsonSerializerOptions());
			}
			catch (Exception ex)
			{
				throw new AutomationException("Failed to read cook projectstore {0}: {1}", sourceFile.FullName, ex.Message);
			}

			ZenServerStoreData zenServer = projectStore?.ZenServer;
			if (zenServer == null || zenServer.IsLocalHost || String.IsNullOrEmpty(zenServer.HostName) || IsMachineLocalHostName(zenServer.HostName))
			{
				Logger.LogInformation("Cook projectstore {File} names a local zenserver; importing the {Platform} snapshot", sourceFile, platform ?? "requested");
				return false;
			}

			// The oplog is named after the platform it was cooked for, with the shard id in parentheses. That name selects the
			// Saved/Cooked folder when no descriptor supplied the platform, and otherwise confirms the file is this platform's (one
			// ProjectStoreFile without {Platform} handed to several platforms would otherwise install the same file for each).
			if (String.IsNullOrEmpty(zenServer.OplogId))
			{
				throw new AutomationException("Cook projectstore {0} names no oplog, so the platform it belongs to is unknown", sourceFile.FullName);
			}
			int shardStart = zenServer.OplogId.IndexOf('(', StringComparison.Ordinal);
			string oplogPlatform = shardStart < 0 ? zenServer.OplogId : zenServer.OplogId.Substring(0, shardStart);
			// It names a directory under Saved/Cooked; a zen oplog name is letters, digits, '_' and '.' and never a path.
			if (oplogPlatform.Length == 0 || oplogPlatform.All(c => c == '.') || !oplogPlatform.All(c => Char.IsAsciiLetterOrDigit(c) || c == '_' || c == '.'))
			{
				throw new AutomationException("Cook projectstore {0} names oplog '{1}', which is not a platform folder name", sourceFile.FullName, zenServer.OplogId);
			}
			if (platform == null)
			{
				platform = oplogPlatform;
			}
			else if (!String.Equals(platform, oplogPlatform, StringComparison.OrdinalIgnoreCase))
			{
				Logger.LogInformation("Cook projectstore {File} belongs to oplog {Oplog}, not to {Platform}; importing that platform's snapshot", sourceFile, zenServer.OplogId, platform);
				return false;
			}

			DirectoryReference platformCookedDirectory = GetPlatformCookedDirectory(platform);
			FileReference targetFile = FileReference.Combine(platformCookedDirectory, "ue.projectstore");
			if (targetFile != sourceFile)
			{
				DirectoryReference.CreateDirectory(platformCookedDirectory);
				FileReference.Copy(sourceFile, targetFile, true);
			}
			Logger.LogInformation("Cooked data for {Platform} is on zenserver {Host}:{Port} ({Project}/{Oplog}); installed {Target} and skipped the snapshot import",
				platform, zenServer.HostName, zenServer.HostPort, zenServer.ProjectId, zenServer.OplogId, targetFile);
			return true;
		}

		/// <summary>A loopback name, or a Unix domain socket path (a cook worker's sidecar), reaches a zenserver only from the machine that wrote the file.</summary>
		private static bool IsMachineLocalHostName(string hostName)
		{
			if (String.Equals(hostName, "localhost", StringComparison.OrdinalIgnoreCase) || hostName.EndsWith(".sock", StringComparison.OrdinalIgnoreCase))
			{
				return true;
			}
			return IPAddress.TryParse(hostName.TrimStart('[').TrimEnd(']'), out IPAddress address) && IPAddress.IsLoopback(address);
		}

		private FileReference WriteProjectStoreFile(string projectId, string platform, string host, int port)
		{
			DirectoryReference platformCookedDirectory = GetPlatformCookedDirectory(platform);

			if (!DirectoryReference.Exists(platformCookedDirectory))
			{
				DirectoryReference.CreateDirectory(platformCookedDirectory);
			}

			FileReference projectStoreFile = new FileReference(Path.Combine(platformCookedDirectory.FullName, "ue.projectstore"));

			ProjectStoreData data = new ProjectStoreData();
			data.ZenServer = new ZenServerStoreData();

			data.ZenServer.IsLocalHost = String.IsNullOrEmpty(host);
			data.ZenServer.HostName = "[::1]";
			data.ZenServer.HostPort = port;
			data.ZenServer.ProjectId = projectId;
			data.ZenServer.OplogId = platform;

			if (!String.IsNullOrEmpty(host))
			{
				data.ZenServer.RemoteHostNames.Add(host);
			}
			else
			{
				data.ZenServer.RemoteHostNames.AddRange(GetHostAddresses());
			}

			string json = JsonSerializer.Serialize(data, GetDefaultJsonSerializerOptions());
			FileReference.WriteAllText(projectStoreFile, json);

			return projectStoreFile;
		}

		[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA5351", Justification = "Not using MD5 for cryptographically secure use case")]
		private string GetProjectID()
		{
			byte[] bytes = System.Text.Encoding.UTF8.GetBytes(_parameters.Project.FullName.Replace("\\", "/", StringComparison.InvariantCulture));
			byte[] hashed = System.Security.Cryptography.MD5.HashData(bytes);

			string hexString = Convert.ToHexString(hashed).ToLowerInvariant();

			return String.Concat(_parameters.Project.GetFileNameWithoutAnyExtensions(), ".", hexString.AsSpan(0, 8));
		}

		// Matches FZenProjectStoreWriter: one forward lookup for the canonical name, keeping the short name if it fails.
		private static string GetHostNameFQDN()
		{
			string hostName = Dns.GetHostName();
			if (hostName.Contains('.', StringComparison.InvariantCulture))
			{
				return hostName;
			}

			try
			{
				string canonicalName = Dns.GetHostEntry(hostName).HostName;
				if (canonicalName.Contains('.', StringComparison.InvariantCulture))
				{
					return canonicalName;
				}
			}
			catch (System.Net.Sockets.SocketException ex)
			{
				Logger.LogInformation("Could not resolve the FQDN of {HostName} ({Error}); using the short host name", hostName, ex.SocketErrorCode);
			}

			return hostName;
		}

		private static string[] GetHostAddresses()
		{
			IEnumerable<string> addresses;
			try
			{
				addresses = Dns.GetHostAddresses("", System.Net.Sockets.AddressFamily.InterNetwork).Select(addr => addr.ToString());
			}
			catch (System.Net.Sockets.SocketException ex)
			{
				Logger.LogInformation("Could not list the IPv4 addresses of this machine ({Error}); the projectstore names the host only", ex.SocketErrorCode);
				addresses = [];
			}

			return addresses.Append($"hostname://{GetHostNameFQDN()}").ToArray();
		}

		/// <summary>
		/// ExecuteAsync the task.
		/// </summary>
		/// <param name="job">Information about the current job</param>
		/// <param name="buildProducts">Set of build products produced by this node.</param>
		/// <param name="tagNameToFileSet">Mapping from tag names to the set of files they include</param>
		public override Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			// Correct the casing of the case-insensitive path passed in to match the actual casing of the project file on disk.
			_parameters.Project = FileReference.FindCorrectCase(_parameters.Project);

			// A cook on a remote zenserver is consumed through its projectstore alone. Its snapshot descriptor is the export for
			// consumers outside the farm and may be missing when that export failed, so it is not required here.
			if ((_parameters.SnapshotDescriptorFile == null || !FileReference.Exists(_parameters.SnapshotDescriptorFile))
				&& String.IsNullOrEmpty(_parameters.SnapshotDescriptorJSON) && TryInstallRemoteProjectStore(platform: null))
			{
				return Task.CompletedTask;
			}

			SnapshotDescriptorCollection descriptors = GetDescriptors(_parameters);

			// Decided before any local zenserver is launched: a platform whose cook is on a remote zenserver needs none.
			List<SnapshotDescriptor> descriptorsToImport = new List<SnapshotDescriptor>();
			foreach (SnapshotDescriptor descriptor in descriptors.Snapshots)
			{
				if (!TryInstallRemoteProjectStore(descriptor.TargetPlatform))
				{
					descriptorsToImport.Add(descriptor);
				}
			}
			if (descriptorsToImport.Count == 0)
			{
				return Task.CompletedTask;
			}

			string host;
			if (String.IsNullOrEmpty(_parameters.RemoteZenHost))
			{
				ZenLaunch(_parameters.Project);
				host = "localhost:8558";
			}
			else
			{
				host = _parameters.RemoteZenHost + ":" + _parameters.RemoteZenPort.ToString();
			}

			string projectId = String.IsNullOrEmpty(_parameters.DestinationProjectId) ? GetProjectID() : _parameters.DestinationProjectId;

			DirectoryReference rootDir = Unreal.RootDirectory;
			DirectoryReference engineDir = new DirectoryReference(Path.Combine(Unreal.RootDirectory.FullName, "Engine"));
			DirectoryReference projectDir = _parameters.Project.Directory;

			StringBuilder projectCreateCommandLine = new StringBuilder();
			projectCreateCommandLine.AppendFormat("project-create --force-update {0} {1} {2} {3} {4}", projectId, rootDir.FullName, engineDir.FullName, projectDir.FullName, _parameters.Project.FullName);
			projectCreateCommandLine.AppendFormat(" --hosturl {0}", host);

			FileReference zenExe = ZenExeFileReference();
			RunAndLogWithoutSpew(zenExe.FullName, projectCreateCommandLine.ToString());

			foreach (SnapshotDescriptor descriptor in descriptorsToImport)
			{
				FileReference projectStoreFile = WriteProjectStoreFile(projectId, descriptor.TargetPlatform, _parameters.RemoteZenHost, _parameters.RemoteZenPort);

				string oplogName = descriptor.TargetPlatform;

				StringBuilder oplogCreateCommandLine = new StringBuilder();
				oplogCreateCommandLine.AppendFormat("oplog-create --force-update {0} {1}", projectId, oplogName);
				oplogCreateCommandLine.AppendFormat(" --hosturl {0}", host);

				StringBuilder oplogImportCommandLine = new StringBuilder();
				oplogImportCommandLine.AppendFormat("oplog-import {0} {1} {2} --clean", projectId, oplogName, projectStoreFile.FullName);
				oplogImportCommandLine.AppendFormat(" --hosturl {0}", host);

				if (_parameters.ForceImport)
				{
					oplogImportCommandLine.AppendFormat(" --force");
				}

				if (_parameters.AsyncImport)
				{
					oplogImportCommandLine.AppendFormat(" --async");
				}

				switch (descriptor.Type)
				{
				case SnapshotStorageType.Cloud:
					string cloudHost = !String.IsNullOrEmpty(ZenEnvVars.CloudPublishHost) ? ZenEnvVars.CloudPublishHost : descriptor.Host;
					oplogImportCommandLine.AppendFormat(" --cloud {0}", cloudHost);
					oplogImportCommandLine.AppendFormat(" --namespace {0}", descriptor.Namespace);
					oplogImportCommandLine.AppendFormat(" --bucket {0}", descriptor.Bucket);
					oplogImportCommandLine.AppendFormat(" --key {0}", descriptor.Key);
					if (String.Equals(ZenEnvVars.CloudPublishHttpVersion, "http2-only", StringComparison.OrdinalIgnoreCase))
					{
						oplogImportCommandLine.Append(" --assume-http2");
					}
					break;
				case SnapshotStorageType.Zen:
					oplogImportCommandLine.AppendFormat(" --zen {0}", descriptor.Host);
					oplogImportCommandLine.AppendFormat(" --source-project {0}", descriptor.ProjectId);
					oplogImportCommandLine.AppendFormat(" --source-oplog {0}", descriptor.OplogId);
					break;
				case SnapshotStorageType.File:
					oplogImportCommandLine.AppendFormat(" --file {0}", descriptor.Directory);
					oplogImportCommandLine.AppendFormat(" --name {0}", descriptor.Filename);
					break;
				case SnapshotStorageType.Builds:
					string buildsHost = !String.IsNullOrEmpty(ZenEnvVars.CloudPublishHost) ? ZenEnvVars.CloudPublishHost : descriptor.Host;
					oplogImportCommandLine.AppendFormat(" --builds {0}", buildsHost);
					oplogImportCommandLine.AppendFormat(" --builds-id {0}", descriptor.BuildsId);
					oplogImportCommandLine.AppendFormat(" --namespace {0}", descriptor.Namespace);
					oplogImportCommandLine.AppendFormat(" --bucket {0}", descriptor.Bucket);
					if (String.Equals(ZenEnvVars.CloudPublishHttpVersion, "http2-only", StringComparison.OrdinalIgnoreCase))
					{
						oplogImportCommandLine.Append(" --assume-http2");
					}
					break;
				default:
					break;
				}

				RunAndLogWithoutSpew(zenExe.FullName, oplogCreateCommandLine.ToString());
				RunAndLogWithoutSpew(zenExe.FullName, oplogImportCommandLine.ToString());
			}

			return Task.CompletedTask;
		}
	}
}