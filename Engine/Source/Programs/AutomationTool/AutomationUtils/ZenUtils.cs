// Copyright Epic Games, Inc. All Rights Reserved.

using AutomationTool;
using EpicGames.Core;
using EpicGames.Horde.Jobs;
using EpicGames.ProjectStore;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading.Tasks;
using UnrealBuildBase;
using UnrealBuildTool;

namespace AutomationUtils
{
	public class ZenWorkspace
	{
		public string id { get; set; }
		public string root_path { get; set; }
		public bool allow_share_creation_from_http { get; set; }
		public List<Share> shares { get; set; }
	}

	public class Share
	{
		public string id { get; set; }
		public string share_path { get; set; }
	}

	public static class ZenUtils
	{
		private static FileReference GetZenExeLocation(string ExecutableName)
		{
			string PathString = String.Format("{0}/Binaries/{1}/{2}{3}", Unreal.EngineDirectory, HostPlatform.Current.HostEditorPlatform.ToString(), ExecutableName,
				RuntimeInformation.IsOSPlatform(OSPlatform.Windows) ? ".exe" : "");

			if (Path.IsPathRooted(PathString))
			{
				return new FileReference(PathString);
			}
			else
			{
				return new FileReference(Path.Combine(CommandUtils.CmdEnv.LocalRoot, PathString));
			}
		}

		public static JsonSerializerOptions GetDefaultJsonSerializerOptions()
		{
			JsonSerializerOptions Options = new();
			Options.AllowTrailingCommas = true;
			Options.PropertyNameCaseInsensitive = true;
			Options.ReadCommentHandling = JsonCommentHandling.Skip;
			return Options;
		}

		public static void ZenLaunch(FileReference SponsorFile)
		{
			FileReference ZenLaunchExe = GetZenExeLocation("ZenLaunch");

			string LaunchArguments = String.Format("{0} -SponsorProcessID={1}", CommandUtils.MakePathSafeToUseWithCommandLine(SponsorFile.FullName), Environment.ProcessId);

			CommandUtils.RunAndLog(CommandUtils.CmdEnv, ZenLaunchExe.FullName, LaunchArguments, Options: CommandUtils.ERunOptions.Default);
		}

		public static List<ZenWorkspace> GetWorkspaces(string HostName, int HostPort)
		{
			HttpResponseMessage HttpGetResult = null;
			HttpClient Client = new HttpClient();
			string Uri = string.Format("http://{0}:{1}/ws", HostName, HostPort);
			using var Request = new HttpRequestMessage(HttpMethod.Get, Uri);
			Request.Headers.Add("Accept", "application/json");

			try
			{
				HttpGetResult = Client.Send(Request);
			}
			catch
			{
				return new List<ZenWorkspace>();
			}
			
			if (!HttpGetResult.IsSuccessStatusCode)
			{
				return new List<ZenWorkspace>();
			}

			Task<string> ResultContent = HttpGetResult.Content.ReadAsStringAsync();
			ResultContent.Wait();

			JsonSerializerOptions JsonOptions = new();
			JsonOptions.AllowTrailingCommas = true;
			JsonOptions.PropertyNameCaseInsensitive = true;
			JsonOptions.ReadCommentHandling = JsonCommentHandling.Skip;
			JsonNode WorkspaceJsonObject = JsonNode.Parse(ResultContent.Result);
			JsonArray WorkspaceArray = WorkspaceJsonObject["workspaces"]!.AsArray();

			List<ZenWorkspace> Result = JsonSerializer.Deserialize<List<ZenWorkspace>>(WorkspaceArray, JsonOptions);

			return Result;
		}

		public static ZenWorkspace GetWorkspaceForDir(in List<ZenWorkspace> Workspaces, DirectoryReference BaseDir)
		{
			if (Workspaces == null)
			{
				return null;
			}

			foreach(ZenWorkspace Workspace in Workspaces)
			{
				if (Workspace.root_path == BaseDir.ToString())
				{
					return Workspace;
				}
			}

			return null;
		}

		public static Share GetShareForDir(in ZenWorkspace Workspace, string ShareDir)
		{
			if (Workspace.shares == null)
			{
				return null;
			}

			string RelativeShare = ShareDir;
			if (System.IO.Path.IsPathRooted(ShareDir))
			{
				Uri WorkspaceBase = new Uri(Workspace.root_path, UriKind.Absolute);
				Uri ShareBase = new Uri(ShareDir, UriKind.Absolute);
				RelativeShare = WorkspaceBase.MakeRelativeUri(ShareBase).ToString();
			}

			foreach (Share ZenShare in Workspace.shares)
			{
				if (ZenShare.share_path == RelativeShare)
				{
					return ZenShare;
				}
			}

			return null;
		}

		public static ZenWorkspace CreateWorkspace(ZenServerStoreData ServerContext, DirectoryReference BaseDir, bool Dynamic = false)
		{
			FileReference ZenExe = GetZenExeLocation("zen");
			string Args = String.Format("workspace create {0}", BaseDir.ToString());
			if (Dynamic)
			{
				Args += " --allow-share-create-from-http";
			}

			CommandUtils.RunAndLog(ZenExe.FullName, Args);

			ZenWorkspace Result = GetWorkspaceForDir(GetWorkspaces(ServerContext.HostName, ServerContext.HostPort), BaseDir);
			return Result;
		}

		public static Share CreateShare(ZenServerStoreData ServerContext, ZenWorkspace Workspace, string SharePath)
		{
			if (!System.IO.Directory.Exists(System.IO.Path.Combine(Workspace.root_path, SharePath)))
			{
				return null;
			}

			FileReference ZenExe = GetZenExeLocation("zen");
			string Args = String.Format("workspace-share create {0} \"{1}\"", Workspace.id, SharePath);

			// Create the workspace in Zen server
			CommandUtils.RunAndLog(ZenExe.FullName, Args);

			// now refresh the workspaces as the state has changed externally
			var Workspaces = GetWorkspaces(ServerContext.HostName, ServerContext.HostPort);
			Workspace = GetWorkspaceForDir(Workspaces, new DirectoryReference(Workspace.root_path));
			Share Result = GetShareForDir(Workspace, SharePath);
			return Result;
		}
	}
}
