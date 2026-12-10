// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading.Tasks;
using System.Xml;
using AutomationUtils;
using EpicGames.Core;
using EpicGames.ProjectStore;
using Microsoft.Extensions.Logging;

#nullable enable

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for the ZenAbandonOplog task
	/// </summary>
	public class ZenAbandonOplogTaskParameters
	{
		/// <summary>
		/// Semicolon-separated list of ue.projectstore files, or directories that are searched recursively for them.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? ProjectStore { get; set; }

		/// <summary>
		/// Project whose Saved/Cooked/&lt;Platform&gt;/ue.projectstore files are read; requires Platform.
		/// </summary>
		[TaskParameter(Optional = true)]
		public FileReference? Project { get; set; }

		/// <summary>
		/// Cooked platform folder names, '+' separated (e.g. WindowsClient+LinuxServer); used with Project.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? Platform { get; set; }

		/// <summary>
		/// Only abandon oplogs named '&lt;Group&gt;(&lt;ShardId&gt;)'. When empty every shard that is found is abandoned.
		/// </summary>
		[TaskParameter(Optional = true)]
		public string? ShardId { get; set; }
	}

	/// <summary>
	/// Abandons the Zen oplog shards named by ue.projectstore files. zenserver removes an abandoned shard at once, or once
	/// it stops being its group's selected base. Legacy oplogs are never touched; zenserver failures are warnings.
	/// </summary>
	[TaskElement("ZenAbandonOplog", typeof(ZenAbandonOplogTaskParameters))]
	public class ZenAbandonOplogTask : BgTaskImpl
	{
		private static readonly JsonSerializerOptions s_projectStoreSerializerOptions = new()
		{
			AllowTrailingCommas = true,
			ReadCommentHandling = JsonCommentHandling.Skip,
			PropertyNameCaseInsensitive = true,
			Converters = { new JsonStringEnumConverter() }
		};

		readonly ZenAbandonOplogTaskParameters _parameters;

		/// <summary>
		/// Constructor
		/// </summary>
		public ZenAbandonOplogTask(ZenAbandonOplogTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <inheritdoc/>
		public override Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			// Only missing parameters fail the task. An unusable path or an unreachable zenserver is a warning, because
			// the abandon runs as cleanup and must not fail its node.
			bool hasProjectPair = _parameters.Project != null && !String.IsNullOrEmpty(_parameters.Platform);
			bool hasHalfPair = (_parameters.Project != null) != !String.IsNullOrEmpty(_parameters.Platform);
			if ((String.IsNullOrEmpty(_parameters.ProjectStore) && !hasProjectPair) || hasHalfPair)
			{
				throw new AutomationException("ZenAbandonOplog needs ProjectStore, or Project together with Platform");
			}
			int numFailed = Run(_parameters.ProjectStore, _parameters.Project, _parameters.Platform, _parameters.ShardId, Logger);
			if (numFailed > 0)
			{
				Logger.LogWarning("ZenAbandonOplog: {Count} problem(s) left a shard in place; see the warnings above", numFailed);
			}
			return Task.CompletedTask;
		}

		/// <inheritdoc/>
		public override void Write(XmlWriter writer)
		{
			Write(writer, _parameters);
		}

		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			yield break;
		}

		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames()
		{
			yield break;
		}

		/// <summary>Abandons the shards named by every selected ue.projectstore. Returns the number of problems (bad arguments or paths, shards not abandoned).</summary>
		public static int Run(string? projectStoreSpec, FileReference? project, string? platforms, string? shardIdFilter, ILogger logger)
		{
			if (String.IsNullOrEmpty(projectStoreSpec) && project == null && String.IsNullOrEmpty(platforms))
			{
				logger.LogWarning("ZenAbandonOplog was given neither ProjectStore nor Project+Platform; nothing to look at");
				return 1;
			}
			List<FileReference> projectStoreFiles = FindProjectStoreFiles(projectStoreSpec, project, platforms, logger, out int numFailed);
			if (projectStoreFiles.Count == 0)
			{
				logger.LogInformation("No ue.projectstore found; no Zen oplog shard to abandon");
				return numFailed;
			}

			foreach (FileReference projectStoreFile in projectStoreFiles)
			{
				if (!AbandonShardFromProjectStore(projectStoreFile, shardIdFilter, logger))
				{
					numFailed++;
				}
			}
			return numFailed;
		}

		/// <summary>
		/// Resolves the ue.projectstore files selected by a ProjectStore spec and/or a Project + Platform pair. Unusable
		/// entries are warnings counted in outNumFailed; a location that holds no ue.projectstore is not a failure.
		/// </summary>
		public static List<FileReference> FindProjectStoreFiles(string? projectStoreSpec, FileReference? project, string? platforms, ILogger logger, out int outNumFailed)
		{
			List<FileReference> result = new List<FileReference>();
			int numFailed = 0;
			if (!String.IsNullOrEmpty(projectStoreSpec))
			{
				foreach (string entry in projectStoreSpec.Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
				{
					try
					{
						if (Directory.Exists(entry))
						{
							result.AddRange(DirectoryReference.EnumerateFiles(new DirectoryReference(entry), "ue.projectstore", SearchOption.AllDirectories));
						}
						else if (File.Exists(entry))
						{
							result.Add(new FileReference(entry));
						}
						else
						{
							logger.LogWarning("ProjectStore entry '{Entry}' is neither a file nor a directory; no shard abandoned for it", entry);
							numFailed++;
						}
					}
					catch (Exception ex)
					{
						logger.LogWarning("Could not look for ue.projectstore under '{Entry}': {Message}", entry, ex.Message);
						numFailed++;
					}
				}
			}
			if ((project != null) != !String.IsNullOrEmpty(platforms))
			{
				logger.LogWarning("Project and Platform must be given together; ignoring Project='{Project}' Platform='{Platform}'", project, platforms);
				numFailed++;
			}
			else if (project != null)
			{
				foreach (string platform in platforms!.Split('+', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
				{
					try
					{
						FileReference file = FileReference.Combine(project.Directory, "Saved", "Cooked", platform, "ue.projectstore");
						if (FileReference.Exists(file))
						{
							result.Add(file);
						}
						else
						{
							logger.LogInformation("No {File}; no Zen oplog shard to abandon for {Platform}", file, platform);
						}
					}
					catch (Exception ex)
					{
						logger.LogWarning("Could not resolve the ue.projectstore of {Platform}: {Message}", platform, ex.Message);
						numFailed++;
					}
				}
			}
			outNumFailed = numFailed;
			return result;
		}

		/// <summary>Abandons the shard named by one ue.projectstore. True when zenserver accepted it or the file named no shard.</summary>
		public static bool AbandonShardFromProjectStore(FileReference projectStoreFile, string? shardIdFilter, ILogger logger)
		{
			ZenServerStoreData? store;
			try
			{
				store = JsonSerializer.Deserialize<ProjectStoreData>(FileReference.ReadAllBytes(projectStoreFile), s_projectStoreSerializerOptions)?.ZenServer;
			}
			catch (Exception ex)
			{
				logger.LogWarning("Could not read {File}: {Message}", projectStoreFile, ex.Message);
				return false;
			}
			if (store == null || String.IsNullOrEmpty(store.ProjectId) || String.IsNullOrEmpty(store.OplogId))
			{
				logger.LogInformation("{File} names no Zen oplog; nothing to abandon", projectStoreFile);
				return true;
			}
			string hostName = String.IsNullOrEmpty(store.HostName) ? "localhost" : store.HostName;
			return AbandonOplog(hostName, store.HostPort, store.HostAuth, store.ProjectId, store.OplogId, shardIdFilter, logger);
		}

		static string? ReadJsonErrorCode(string body)
		{
			try
			{
				using JsonDocument document = JsonDocument.Parse(body);
				return document.RootElement.ValueKind == JsonValueKind.Object && document.RootElement.TryGetProperty("error", out JsonElement error) && error.ValueKind == JsonValueKind.String
					? error.GetString() : null;
			}
			catch (JsonException)
			{
				return null;
			}
		}

		/// <summary>True when the id can stand as one URL path segment.</summary>
		static bool IsUrlPathSafe(string id)
		{
			if (id.Length == 0 || id == "." || id == "..")
			{
				return false;
			}
			foreach (char ch in id)
			{
				if (Char.IsControl(ch) || Char.IsWhiteSpace(ch) || "/\\?#%&+;=".Contains(ch, StringComparison.Ordinal))
				{
					return false;
				}
			}
			return true;
		}

		/// <summary>Sends oplog.abandon for a shard '&lt;Group&gt;(&lt;id&gt;)' that passes the id filter; a "password" hostAuth becomes basic authentication.</summary>
		public static bool AbandonOplog(string hostName, int hostPort, JsonElement? hostAuth, string projectId, string oplogId, string? shardIdFilter, ILogger logger)
		{
			// A shard id holds no parentheses, so the last '(' opens it even when the group name has some.
			int open = oplogId.LastIndexOf('(');
			if (open <= 0 || !oplogId.EndsWith(')'))
			{
				logger.LogInformation("Zen oplog '{Project}/{Oplog}' is not a shard and is left in place", projectId, oplogId);
				return true;
			}
			string group = oplogId.Substring(0, open);
			string shardId = oplogId.Substring(open + 1, oplogId.Length - open - 2);
			if (!String.IsNullOrEmpty(shardIdFilter) && !String.Equals(shardId, shardIdFilter, StringComparison.Ordinal))
			{
				logger.LogInformation("Zen oplog shard '{Project}/{Oplog}' does not carry shard id '{ShardId}' and is left in place", projectId, oplogId, shardIdFilter);
				return true;
			}
			// Keeps a damaged file from steering the request to another URL path.
			if (!IsUrlPathSafe(projectId) || !IsUrlPathSafe(group) || !IsUrlPathSafe(shardId))
			{
				logger.LogWarning("Zen oplog '{Project}/{Oplog}' has an id that cannot form a URL path segment and is left in place", projectId, oplogId);
				return false;
			}

			ZenRunContext.GetRobustHostNameAndPortStrings(hostName, hostPort, out string _, out string httpHostNameAndPort);
			string url = $"http://{httpHostNameAndPort}/prj/{projectId}/oplog/{group}/rpc";
			string body = JsonSerializer.Serialize(new { method = "oplog.abandon", @params = new { oplog = oplogId } });
			try
			{
				using HttpClient client = ZenRunContext.CreateHttpClient(hostName);
				client.Timeout = TimeSpan.FromSeconds(60);
				using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Post, url);
				request.Content = new StringContent(body, Encoding.UTF8, "application/json");
				request.Headers.Accept.Add(new MediaTypeWithQualityHeaderValue("application/json"));
				if (hostAuth.HasValue && hostAuth.Value.ValueKind == JsonValueKind.Object
					&& hostAuth.Value.TryGetProperty("type", out JsonElement authType) && authType.ValueKind == JsonValueKind.String && String.Equals(authType.GetString(), "password", StringComparison.OrdinalIgnoreCase)
					&& hostAuth.Value.TryGetProperty("username", out JsonElement userName) && userName.ValueKind == JsonValueKind.String
					&& hostAuth.Value.TryGetProperty("password", out JsonElement password) && password.ValueKind == JsonValueKind.String)
				{
					request.Headers.Authorization = new AuthenticationHeaderValue("Basic", Convert.ToBase64String(Encoding.UTF8.GetBytes($"{userName.GetString()}:{password.GetString()}")));
				}
				using HttpResponseMessage response = client.Send(request);
				if (response.IsSuccessStatusCode)
				{
					logger.LogInformation("Abandoned Zen oplog shard '{Project}/{Oplog}' on {Host}", projectId, oplogId, httpHostNameAndPort);
					return true;
				}
				string detail = response.Content.ReadAsStringAsync().GetAwaiter().GetResult();
				// A missing member or group answers 204, so the only "already gone" error is project_not_found; the routing
				// 404 of a starting zenserver proves nothing.
				if (response.StatusCode == System.Net.HttpStatusCode.NotFound && String.Equals(ReadJsonErrorCode(detail), "project_not_found", StringComparison.Ordinal))
				{
					logger.LogInformation("Zen project '{Project}' is already gone from {Host}; nothing to abandon", projectId, httpHostNameAndPort);
					return true;
				}
				logger.LogWarning("Abandoning Zen oplog shard '{Project}/{Oplog}' on {Host} failed with HTTP {Status}: {Detail}", projectId, oplogId, httpHostNameAndPort, (int)response.StatusCode, detail);
				return false;
			}
			catch (Exception ex)
			{
				logger.LogWarning("Abandoning Zen oplog shard '{Project}/{Oplog}' on {Host} failed: {Message}", projectId, oplogId, httpHostNameAndPort, ex.Message);
				return false;
			}
		}
	}

	/// <summary>Command-line form of the ZenAbandonOplog task, for OnExit cleanup commands. Failures are warnings only.</summary>
	[Help("Abandons the Zen oplog shards named by ue.projectstore files. zenserver removes an abandoned shard at once, or once it stops being the selected base of its group. Legacy oplogs are never touched.")]
	[Help("ProjectStore=<paths>", "Semicolon-separated ue.projectstore files, or directories searched recursively for them")]
	[Help("Project=<path>", "With Platform: reads <ProjectDir>/Saved/Cooked/<Platform>/ue.projectstore")]
	[Help("Platform=<a+b>", "Cooked platform folder names, '+' separated")]
	[Help("ShardId=<id>", "Only abandon oplogs named '<Group>(<id>)'")]
	public class ZenAbandonOplog : BuildCommand
	{
		/// <inheritdoc/>
		public override void ExecuteBuild()
		{
			string? projectPath = ParseParamValue("Project");
			FileReference? project = null;
			try
			{
				project = String.IsNullOrEmpty(projectPath) ? null : new FileReference(projectPath);
			}
			catch (Exception ex)
			{
				Logger.LogWarning("Ignoring -Project={Project}: {Message}", projectPath, ex.Message);
			}
			int numFailed = ZenAbandonOplogTask.Run(ParseParamValue("ProjectStore"), project, ParseParamValue("Platform"), ParseParamValue("ShardId"), Logger);
			if (numFailed > 0)
			{
				Logger.LogWarning("{Count} problem(s) while abandoning Zen oplog shards (see the warnings above); any shard left behind is retired by zenserver after its idle window", numFailed);
			}
		}
	}
}
