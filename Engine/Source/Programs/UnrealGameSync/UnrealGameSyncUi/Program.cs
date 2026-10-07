// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using UnrealGameSync;

namespace UnrealGameSyncUi
{
	/// <summary>
	/// Cross-platform front end for UnrealGameSync. The WinForms client in ../UnrealGameSync is bound to
	/// net10.0-windows, so this hosts the equivalent workspace view over Kestrel and renders it in the
	/// system browser instead. It reads the same .ugs workspace files, reuses UnrealGameSyncShared, pulls
	/// CIS badges from the same Horde metadata endpoint, and drives sync operations through the ugs CLI,
	/// so no changes to the WinForms client are required.
	/// </summary>
	public static class Program
	{
		static readonly HttpClient s_httpClient = new HttpClient();

		// A single sync/build job at a time, mirroring the WinForms client. Output is buffered for the log panel.
		static readonly object s_jobLock = new object();
		static Process? s_jobProcess;
		// Includes draining redirected output and any post-process callback. Access under s_jobLock.
		static Task? s_jobCompletion;
		static CancellationTokenSource? s_jobCancellation;
		static string s_jobDescription = String.Empty;
		static string? s_jobResult;
		static int s_jobChange;
		static readonly ConcurrentQueue<string> s_jobLog = new ConcurrentQueue<string>();
		// Counted as lines arrive: the log buffer is capped, so counting its contents stalls at the cap.
		static int s_jobFileCount;

		static string s_ugsPath = "ugs";
		static readonly SemaphoreSlim s_actionLock = new SemaphoreSlim(1, 1);

		// Identifies the build this process is running. The module id changes on every compile, so the page
		// can tell a plain restart (same id, nothing to do) from one that followed a rebuild, and reload
		// itself in the second case to pick up the new html/css/js. See the installer scripts, which restart
		// a running instance after building.
		static readonly string s_serverBuild = typeof(Program).Assembly.ManifestModule.ModuleVersionId.ToString("N");

		public static async Task<int> Main(string[] args)
		{
			CommandLineArguments arguments = new CommandLineArguments(args);
			int port = arguments.GetIntegerOrDefault("-Port=", 6780);
			bool noBrowser = arguments.HasOption("-NoBrowser");
			s_ugsPath = arguments.GetStringOrDefault("-UgsPath=", "ugs");

			// May be null, and that is a normal first run rather than an error: the window comes up with an
			// empty tab strip and the + button, which is all that is needed to set a project up. The registry
			// falls back on a previously recorded project when the working directory has none.
			UserWorkspaceSettings? workspaceSettings = FindWorkspaceSettings();

			// Pin the content root to the binary so wwwroot resolves no matter which workspace directory this runs from.
			WebApplicationBuilder builder = WebApplication.CreateBuilder(new WebApplicationOptions
			{
				ContentRootPath = AppContext.BaseDirectory,
				WebRootPath = "wwwroot"
			});
			builder.Logging.ClearProviders();
			builder.Logging.AddSimpleConsole(options => options.SingleLine = true);
			builder.WebHost.UseUrls($"http://127.0.0.1:{port}");

			// After the UI has saved its project list, starting in a removed workspace must not add it
			// back. The first launch still discovers older CLI workspaces that were never recorded.
			FileReference projectListMarker = FileReference.Combine(GetGlobalConfigFolder(), "UiProjectsInitialized");
			bool restoreUnlistedWorkspace = !FileReference.Exists(projectListMarker);
			builder.Services.AddSingleton(serviceProvider => new WorkspaceRegistry(
				workspaceSettings,
				UserSettings.Create(GetGlobalConfigFolder(), serviceProvider.GetRequiredService<ILoggerFactory>().CreateLogger("Settings")),
				s_httpClient,
				serviceProvider.GetRequiredService<ILoggerFactory>(), restoreUnlistedWorkspace));

			// Endpoints ask for the active project rather than for the registry, so they read as though there
			// were one project - which from a request's point of view there is. Scoped, so everything in one
			// request sees the same snapshot and a switch arriving midway cannot leave an endpoint holding
			// one project's settings and another's monitor. The build list is polled in the background so
			// that requests never wait on Perforce; see ChangeMonitor.
			//
			// ActiveWorkspace is what endpoints take when they need the monitor, deliberately: the container
			// disposes anything disposable it hands out from a scope, so registering ChangeMonitor itself
			// would have the running monitor torn down at the end of the first request that touched it.
			// The throw is unreachable: the guard installed below answers every endpoint that resolves this
			// before the handler runs, so reaching it means an endpoint was added outside the guard's reach.
			builder.Services.AddScoped(serviceProvider => serviceProvider.GetRequiredService<WorkspaceRegistry>().Current
				?? throw new InvalidOperationException("No project is open; this request should have been short-circuited."));
			builder.Services.AddScoped(serviceProvider => serviceProvider.GetRequiredService<WorkspaceRegistry.ActiveWorkspace>().Settings);

			WebApplication app = builder.Build();
			app.UseDefaultFiles();
			// The static file middleware sends ETag and Last-Modified but no Cache-Control, which lets the
			// browser reuse a page for a tenth of its age without asking - days, for a ugs.js that had not
			// changed in weeks - so a rebuilt UI kept running the old script. no-cache makes every load
			// revalidate, which costs a 304 when nothing changed.
			app.UseStaticFiles(new StaticFileOptions
			{
				OnPrepareResponse = context => context.Context.Response.Headers.CacheControl = "no-cache"
			});

			WorkspaceRegistry registry = app.Services.GetRequiredService<WorkspaceRegistry>();
			File.WriteAllText(projectListMarker.FullName, String.Empty);

			// The server binds 127.0.0.1 and has no authentication, which is fine for reaching it from this
			// machine but does not make it unreachable from a web page the user happens to be visiting. Two
			// cheap checks close that off, both header-only so nothing in the page has to cooperate:
			//
			//  - Sec-Fetch-Site says whether a browser considers the request same-origin. It is a forbidden
			//    header, so page script cannot forge it, and a cross-site form post or fetch carries
			//    'cross-site' - which otherwise would happily start a project generation or cancel a sync,
			//    since those endpoints take no body and so need no CORS preflight. Absent means it did not
			//    come from a browser at all (curl, a script), which is left alone.
			//  - The Host header has to name the loopback address this is listening on. Without that check a
			//    name that resolves to 127.0.0.1 reaches the server just as well, and DNS rebinding turns
			//    that into a readable response - /api/state alone carries the Perforce user, server, client
			//    name and local paths.
			app.Use(async (context, next) =>
			{
				string? fetchSite = context.Request.Headers["Sec-Fetch-Site"];
				if (fetchSite != null && !fetchSite.Equals("same-origin", StringComparison.OrdinalIgnoreCase) && !fetchSite.Equals("none", StringComparison.OrdinalIgnoreCase))
				{
					context.Response.StatusCode = StatusCodes.Status403Forbidden;
					return;
				}

				string host = context.Request.Host.Host;
				if (!host.Equals("127.0.0.1", StringComparison.Ordinal) && !host.Equals("localhost", StringComparison.OrdinalIgnoreCase) && !host.Equals("[::1]", StringComparison.Ordinal) && !host.Equals("::1", StringComparison.Ordinal))
				{
					context.Response.StatusCode = StatusCodes.Status403Forbidden;
					return;
				}

				await next();
			});

			// Project activation writes the CLI's selected project. Serialize it with other actions so
			// init or a tab switch cannot retarget a sync/build command midway through starting it.
			app.Use(async (context, next) =>
			{
				if (!HttpMethods.IsPost(context.Request.Method) || context.Request.Path == "/api/job/cancel")
				{
					await next();
					return;
				}
				await s_actionLock.WaitAsync(context.RequestAborted);
				try
				{
					if (context.Request.Path.StartsWithSegments("/api/projects"))
					{
						lock (s_jobLock)
						{
							if (s_jobCompletion != null && !s_jobCompletion.IsCompleted)
							{
								context.Response.StatusCode = StatusCodes.Status409Conflict;
							}
						}
						if (context.Response.StatusCode == StatusCodes.Status409Conflict)
						{
							await context.Response.WriteAsJsonAsync(new { Error = "Finish or cancel the running job before changing projects." });
							return;
						}
					}
					await next();
				}
				finally
				{
					s_actionLock.Release();
				}
			});

			// Almost every endpoint is about a project, and on a first run there is not one yet. Answering
			// those here keeps the empty state out of each handler - and out of the DI factories above,
			// which have no active workspace to resolve. /api/projects is how a project gets added, and
			// /api/job reports on a process rather than a workspace, so both are let through.
			app.Use(async (context, next) =>
			{
				PathString path = context.Request.Path;
				if (path.StartsWithSegments("/api")
					&& !path.StartsWithSegments("/api/projects")
					&& !path.StartsWithSegments("/api/job")
					&& registry.Current == null)
				{
					context.Response.StatusCode = StatusCodes.Status409Conflict;
					await context.Response.WriteAsJsonAsync(new { Error = "No project is open. Use + to add one." });
					return;
				}
				await next();
			});

			app.MapGet("/api/state", (UserWorkspaceSettings settings, WorkspaceRegistry.ActiveWorkspace workspace) =>
			{
				int currentChange = -1;
				string? lastSyncMessage = null;
				List<int> additionalChanges = new List<int>();
				if (WorkspaceState.TryLoad(settings.RootDir, out WorkspaceState? state))
				{
					currentChange = state.CurrentChangeNumber;
					lastSyncMessage = state.LastSyncResultMessage;
					additionalChanges.AddRange(state.AdditionalChangeNumbers);
				}

				List<int> syncedChanges = UpdateSyncHistory(settings, currentChange, additionalChanges);

				// The monitor already has the stream from its last pass; asking Perforce again here would put
				// a connection in front of every poll for no new information. Null until the first pass lands,
				// at which point the header picks it up.
				string? stream = workspace.Monitor.Stream;

				return Results.Json(new
				{
					settings.ClientName,
					settings.ServerAndPort,
					settings.UserName,
					settings.BranchPath,
					settings.ProjectPath,
					ClientProject = settings.ClientProjectPath,
					RootDir = settings.RootDir.FullName,
					Stream = stream,
					CurrentChangeNumber = currentChange,
					AdditionalChangeNumbers = additionalChanges,
					SyncedChangeNumbers = syncedChanges,
					LastSyncMessage = lastSyncMessage,
					HordeUrl = DeploymentSettings.Instance.HordeUrl,
					// So the link can offer to update an installed Submit Tool rather than install it again.
					SubmitToolInstalled = SubmitToolInstaller.IsInstalled(),
					ServerBuild = s_serverBuild
				});
			});

			app.MapGet("/api/config", async (UserWorkspaceSettings settings, WorkspaceRegistry.ActiveWorkspace workspace, ILoggerFactory loggerFactory) =>
			{
				object badgeConfig = await ReadBadgeConfigAsync(workspace.Monitor, loggerFactory.CreateLogger("Config"));
				return Results.Json(new { Project = ChangeMonitor.GetProjectName(settings), Badges = badgeConfig });
			});

			// The tab strip. Every field comes out of each project's own .ugs/settings.json, so listing the
			// projects costs no Perforce calls and stays cheap enough to re-read after any change.
			app.MapGet("/api/projects", (WorkspaceRegistry projects) =>
			{
				return Results.Json(new { Projects = projects.GetProjects() });
			});

			// Switches which project everything else talks about. The page reloads its state afterwards
			// rather than trying to reconcile two projects' rows.
			app.MapPost("/api/projects/activate", async (WorkspaceRegistry projects, ProjectRequest request) =>
			{
				DirectoryReference? rootDir = TryParseDirectory(request.RootDir);
				if (rootDir == null)
				{
					return Results.BadRequest(new { Error = "No project directory given." });
				}

				string? error = await projects.ActivateAsync(rootDir, request.ProjectPath);
				return (error == null)
					? Results.Json(new { Projects = projects.GetProjects() })
					: Results.BadRequest(new { Error = error });
			});

			// Browse local folders without uploading files or relying on a browser-supplied file path.
			app.MapGet("/api/projects/browse", (string? path) =>
			{
				try
				{
					string expanded = ExpandHome(String.IsNullOrWhiteSpace(path) ? "~" : path.Trim());
					DirectoryInfo directory = new DirectoryInfo(File.Exists(expanded) ? Path.GetDirectoryName(expanded)! : expanded);
					if (!directory.Exists)
					{
						return Results.BadRequest(new { Error = "That folder does not exist." });
					}
					var entries = directory.EnumerateFileSystemInfos()
						.Where(x => !x.Name.StartsWith('.') && (x is DirectoryInfo || x.Extension.Equals(".uproject", StringComparison.OrdinalIgnoreCase)))
						.OrderBy(x => x is DirectoryInfo ? 0 : 1).ThenBy(x => x.Name, StringComparer.OrdinalIgnoreCase)
						.Select(x => new { x.Name, Path = x.FullName, IsDirectory = x is DirectoryInfo }).ToArray();
					return Results.Json(new { Path = directory.FullName, Parent = directory.Parent?.FullName, Entries = entries });
				}
				catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is ArgumentException)
				{
					return Results.BadRequest(new { Error = $"Cannot browse that folder: {ex.Message}" });
				}
			});

			// An explicit file selects that project, even when a sibling already has .ugs settings.
			app.MapPost("/api/projects/add", async (WorkspaceRegistry projects, AddProjectRequest request) =>
			{
				string path = ExpandHome((request.Path ?? String.Empty).Trim());
				if (path.Length == 0)
				{
					return Results.BadRequest(new { Error = "Enter the path to a .uproject, or to a directory in a Perforce workspace." });
				}

				bool isProjectFile = File.Exists(path);
				bool projectExtension = path.EndsWith(".uproject", StringComparison.OrdinalIgnoreCase)
					|| path.EndsWith(".uprojectdirs", StringComparison.OrdinalIgnoreCase);
				if ((projectExtension && !isProjectFile) || (isProjectFile && !projectExtension))
				{
					return Results.BadRequest(new { Error = $"Select an existing .uproject file: {path}" });
				}
				if (!isProjectFile && !Directory.Exists(path))
				{
					return Results.BadRequest(new { Error = $"That folder does not exist: {path}" });
				}
				DirectoryReference? rootDir = WorkspaceRegistry.TryFindWorkspaceRoot(path);
				string? initOutput = null;
				if (rootDir == null || (!isProjectFile && !String.IsNullOrWhiteSpace(request.Project)))
				{
					DirectoryReference? workingDir = TryParseDirectory(isProjectFile ? Path.GetDirectoryName(path) : path);
					if (workingDir == null || !DirectoryReference.Exists(workingDir))
					{
						return Results.BadRequest(new { Error = $"{path} does not exist." });
					}

					// A positional argument to 'ugs init' is read as a stream name, so the project always
					// goes through -Project=. Without one, init resolves the *.uprojectdirs at the branch
					// root, which scopes the CIS badges to the whole branch rather than to a game.
					List<string> args = new List<string> { "init" };
					string? project = isProjectFile ? path : NullIfEmpty(request.Project);
					if (project != null)
					{
						args.Add($"-Project={project}");
					}

					CommandResult result = await RunUgsAsync(workingDir, args);
					initOutput = result.Output;
					if (result.ExitCode != 0)
					{
						return Results.BadRequest(new { Error = FirstErrorLine(result.Output) ?? $"'ugs init' failed with exit code {result.ExitCode}.", Output = result.Output });
					}

					rootDir = WorkspaceRegistry.TryFindWorkspaceRoot(workingDir.FullName);
					if (rootDir == null)
					{
						return Results.BadRequest(new { Error = "'ugs init' reported success but left no workspace settings.", Output = result.Output });
					}
				}

				string? selectedProject = isProjectFile
					? "/" + new FileReference(path).MakeRelativeTo(rootDir).Replace('\\', '/') : null;
				string? error = projects.Add(rootDir, selectedProject);
				if (error != null)
				{
					return Results.BadRequest(new { Error = error, Output = initOutput });
				}

				error = await projects.ActivateAsync(rootDir, selectedProject);
				return (error == null)
					? Results.Json(new { Projects = projects.GetProjects(), Output = initOutput })
					: Results.BadRequest(new { Error = error, Output = initOutput });
			});

			// Forgets a project. The workspace and its .ugs directory are left untouched.
			app.MapPost("/api/projects/remove", async (WorkspaceRegistry projects, ProjectRequest request) =>
			{
				DirectoryReference? rootDir = TryParseDirectory(request.RootDir);
				if (rootDir == null)
				{
					return Results.BadRequest(new { Error = "No project directory given." });
				}

				Task<string?> removeTask;
				lock (s_jobLock)
				{
					if (s_jobCompletion != null && !s_jobCompletion.IsCompleted)
					{
						return Results.Conflict(new { Error = "Wait for the running job to finish or cancel it before removing a project." });
					}
					removeTask = projects.RemoveAsync(rootDir, request.ProjectPath);
				}
				string? error = await removeTask;
				return (error == null)
					? Results.Json(new { Projects = projects.GetProjects() })
					: Results.BadRequest(new { Error = error });
			});

			// Returns whatever the monitor last read, without waiting on Perforce, so the client can poll this
			// as often as it likes and keep showing the rows it already has while a refresh is in flight.
			// Passing the version last seen back in gets the rows left out when nothing has moved.
			app.MapGet("/api/changes", (WorkspaceRegistry.ActiveWorkspace workspace, int? count, long? version) =>
			{
				// GetSnapshot clamps the count itself, so that its HasMore agrees with what it will serve.
				ChangeMonitor.ChangeSnapshot snapshot = workspace.Monitor.GetSnapshot(count ?? 50, version);
				return Results.Json(new
				{
					snapshot.Version,
					snapshot.Unchanged,
					snapshot.Changes,
					snapshot.Refreshing,
					snapshot.HasMore,
					snapshot.PendingDetails,
					snapshot.LastRefreshTime,
					snapshot.Status,
					snapshot.Error,
					snapshot.MetadataError
				});
			});

			// Brings the next background pass forward. The client posts this when the window regains focus and
			// when a sync finishes.
			app.MapPost("/api/changes/refresh", (WorkspaceRegistry.ActiveWorkspace workspace) =>
			{
				workspace.Monitor.RequestRefresh();
				return Results.Json(new { Requested = true });
			});

			// Sync filter, delegated to 'ugs filter' so the category list and its semantics stay in one place.
			app.MapGet("/api/filter", async (UserWorkspaceSettings settings) =>
			{
				CommandResult result = await RunUgsAsync(settings.RootDir, new[] { "filter" });
				FilterSettings? globalFilter = TryReadGlobalFilter();

				return Results.Json(new
				{
					result.ExitCode,
					Categories = ParseFilterCategories(result.Output),
					CombinedView = ParseViewSection(result.Output, "Combined view:"),
					Workspace = Describe(settings.Filter, settings.SyncBaseContent),
					Global = globalFilter == null ? null : Describe(globalFilter, null),
					Raw = result.Output
				});
			});

			app.MapPost("/api/filter", async (UserWorkspaceSettings settings, FilterChangeRequest request) =>
			{
				if (String.IsNullOrWhiteSpace(request.Id))
				{
					return Results.BadRequest(new { Error = "Missing category id" });
				}
				List<string> args = new List<string> { "filter", request.Include ? $"-include={request.Id}" : $"-exclude={request.Id}" };
				if (request.Global)
				{
					args.Add("-Global");
				}
				CommandResult result = await RunUgsAsync(settings.RootDir, args);
				return Results.Json(new { result.ExitCode, result.Output });
			});

			// The four checkboxes in the General group of the WinForms Sync Filter window.
			app.MapPost("/api/filter/general", async (UserWorkspaceSettings settings, GeneralChangeRequest request) =>
			{
				string? arg = (request.Key, request.Value) switch
				{
					("allProjects", true) => "-AllProjects",
					("allProjects", false) => "-OnlyCurrent",
					("localProjects", true) => "-LocalProjects",
					("localProjects", false) => "-NoExtraLocalProjects",
					("allProjectsInSln", true) => "-GpfAllProjects",
					("allProjectsInSln", false) => "-GpfOnlyCurrent",
					("uprojectSpecificSln", true) => "-GpfMinimalSln",
					("uprojectSpecificSln", false) => "-GpfFullSln",
					("syncBaseContent", true) => "-SetSyncBaseContent",
					("syncBaseContent", false) => "-UnsetSyncBaseContent",
					_ => null
				};

				if (arg == null)
				{
					return Results.BadRequest(new { Error = $"Unknown setting '{request.Key}'" });
				}

				List<string> args = new List<string> { "filter", arg };
				if (request.Global)
				{
					args.Add("-Global");
				}
				CommandResult result = await RunUgsAsync(settings.RootDir, args);
				return Results.Json(new { result.ExitCode, result.Output });
			});

			// Applies every pending filter edit in one 'ugs filter' invocation, the way the WinForms dialog
			// commits on OK. -Include=/-Exclude= are List<string> so they can be repeated.
			app.MapPost("/api/filter/apply", async (UserWorkspaceSettings settings, FilterApplyRequest request) =>
			{
				List<string> args = new List<string> { "filter" };

				foreach (string id in request.Include ?? new List<string>())
				{
					args.Add($"-Include={id}");
				}
				foreach (string id in request.Exclude ?? new List<string>())
				{
					args.Add($"-Exclude={id}");
				}

				void AddToggle(bool? value, string whenTrue, string whenFalse)
				{
					if (value != null)
					{
						args.Add(value.Value ? whenTrue : whenFalse);
					}
				}

				AddToggle(request.AllProjects, "-AllProjects", "-OnlyCurrent");
				AddToggle(request.LocalProjects, "-LocalProjects", "-NoExtraLocalProjects");
				AddToggle(request.AllProjectsInSln, "-GpfAllProjects", "-GpfOnlyCurrent");
				AddToggle(request.UprojectSpecificSln, "-GpfMinimalSln", "-GpfFullSln");
				AddToggle(request.SyncBaseContent, "-SetSyncBaseContent", "-UnsetSyncBaseContent");

				if (request.View != null)
				{
					IEnumerable<string> lines = request.View.Select(x => x.Trim()).Where(x => x.Length > 0);
					args.Add($"-View={String.Join(';', lines)}");
				}

				if (args.Count == 1)
				{
					return Results.Json(new { ExitCode = 0, Output = "No changes to apply.", Command = "filter" });
				}

				if (request.Global)
				{
					args.Add("-Global");
				}

				CommandResult result = await RunUgsAsync(settings.RootDir, args);
				return Results.Json(new { result.ExitCode, result.Output, Command = String.Join(' ', args) });
			});

			// Custom View. -View= takes a ';' separated list and replaces the whole view.
			app.MapPost("/api/filter/view", async (UserWorkspaceSettings settings, ViewChangeRequest request) =>
			{
				IEnumerable<string> lines = (request.Lines ?? new List<string>())
					.Select(x => x.Trim())
					.Where(x => x.Length > 0);

				List<string> args = new List<string> { "filter", $"-View={String.Join(';', lines)}" };
				if (request.Global)
				{
					args.Add("-Global");
				}
				CommandResult result = await RunUgsAsync(settings.RootDir, args);
				return Results.Json(new { result.ExitCode, result.Output });
			});

			// Sync. Deliberately never started implicitly: the UI asks for confirmation before posting here.
			app.MapPost("/api/sync", (UserWorkspaceSettings settings, SyncRequest request) =>
			{
				List<string> ugsArgs = new List<string> { "sync" };
				ugsArgs.Add(request.Change > 0 ? request.Change.ToString() : "latest");
				if (request.Only)
				{
					ugsArgs.Add("-Only");
				}
				if (request.Clobber)
				{
					ugsArgs.Add("-Clobber");
				}
				if (request.Build)
				{
					ugsArgs.Add("-Build");
				}
				// SyncCommand generates project files by default; that runs UE's generator at the end of the
				// sync, so it is opt-in here rather than a surprise.
				if (!request.ProjectFiles)
				{
					ugsArgs.Add("-NoGPF");
				}
				// Fast sync (a ranged sync from the current change) is off by default in the shared settings.
				// It is worth having on here, and it falls back to a full enumeration on its own when the range
				// cannot be used, so state the choice explicitly rather than leaving it to the settings file.
				ugsArgs.Add(request.FastSync ? "-FastSync" : "-NoFastSync");

				string description = request.Only
					? $"Sync (just change {request.Change})"
					: (request.Change > 0 ? $"Sync to change {request.Change}" : "Sync to latest");

				if (!TryStartJob(settings, ugsArgs, description, out string? error))
				{
					return Results.Conflict(new { Error = error });
				}
				// After the start, which resets it.
				s_jobChange = request.Change;
				return Results.Json(new { Started = true, Description = description, Command = String.Join(' ', ugsArgs) });
			});

			// The project logo, read out of the workspace exactly where WorkspaceControl looks for it:
			// <ProjectDir>/Build/UnrealGameSync.png, or the directory above for a .uefnproject. Served from
			// the workspace rather than shipped as a static file, so this stays project-agnostic and each
			// project gets its own artwork. 404 when the project has none, which the page treats as "no logo".
			app.MapGet("/api/logo", (UserWorkspaceSettings settings) =>
			{
				FileReference? logo = GetProjectLogoFile(settings);
				return (logo == null) ? Results.NotFound() : Results.File(logo.FullName, "image/png");
			});

			// GenerateProjectFiles.sh, on demand. The sync's own generate step runs it without a format flag,
			// which on Linux means UBT's three host defaults - Make, VisualStudioCode and VProject - so the
			// .vscode files are already there after a sync with Generate Projects ticked. This asks for
			// VisualStudioCode alone, which is the useful subset and a good deal quicker.
			app.MapPost("/api/generate", (UserWorkspaceSettings settings) =>
			{
				FileReference script = FileReference.Combine(settings.RootDir, $"GenerateProjectFiles.{WorkspaceUpdate.ShellScriptExt}");
				if (!FileReference.Exists(script))
				{
					return Results.Conflict(new { Error = $"{script} does not exist yet; sync the workspace first." });
				}

				List<string> args = new List<string> { script.FullName, "-VSCode", "-progress" };
				string project = settings.RootDir.FullName + settings.ProjectPath;
				if (settings.ProjectPath.EndsWith(".uproject", StringComparison.OrdinalIgnoreCase))
				{
					args.Add($"-Project={project}");
				}

				if (!TryStartProcessJob("/bin/sh", args, "Generating project files (VS Code)", settings, out string? error))
				{
					return Results.Conflict(new { Error = error });
				}
				return Results.Json(new { Started = true, Command = String.Join(' ', args) });
			});

			// Installs Submit Tool and puts it in P4V's Tools menu. The equivalent on Windows is ticking it
			// in the WinForms client's Application Settings; see SubmitToolInstaller for why that route does
			// not reach Linux. Takes a few seconds - the package is around 36MB - so the page shows the log.
			app.MapPost("/api/tools/submittool", async (UserWorkspaceSettings settings, CancellationToken cancellationToken) =>
			{
				SubmitToolInstaller.Result result = await SubmitToolInstaller.InstallAsync(settings.RootDir, s_httpClient, cancellationToken);
				return result.Ok
					? Results.Json(new { Installed = true, result.Log })
					: Results.Json(new { Installed = false, result.Log, result.Error }, statusCode: 500);
			});

			// Opens ZenDashboard, the same way the editor's Zen status bar does: launch the binary when it is
			// there, otherwise build it with UAT first. It is not checked in for any platform, so the first
			// click in a workspace builds it; that runs as a job so its output reaches the log panel, and the
			// dashboard opens once the build succeeds.
			app.MapPost("/api/tools/zendashboard", LaunchZenDashboard);

			// Opens the workspace in a local tool, the equivalent of the WinForms link row.
			app.MapPost("/api/launch", async (UserWorkspaceSettings settings, LaunchRequest request, HttpContext context, ILoggerFactory loggerFactory) =>
			{
				(string exe, string[] args)? command;
				string? unavailable = null;
				switch (request.Tool)
				{
					case "vscode":
						command = OperatingSystem.IsMacOS()
							? ("/usr/bin/open", new[] { "-a", "Visual Studio Code", settings.RootDir.FullName })
							: ("code", new[] { settings.RootDir.FullName });
						break;
					case "p4v":
						string[] p4vArgs = new[] { "-p", settings.ServerAndPort ?? String.Empty, "-u", settings.UserName ?? String.Empty, "-c", settings.ClientName };
						command = OperatingSystem.IsMacOS()
							? ("/usr/bin/open", new[] { "-n", "-a", "p4v", "--args" }.Concat(p4vArgs).ToArray())
							: ("p4v", p4vArgs);
						break;
					case "files":
						command = (OperatingSystem.IsMacOS() ? "/usr/bin/open" : "xdg-open", new[] { settings.RootDir.FullName });
						break;
					case "ushell":
						string? inheritedSdk = Environment.GetEnvironmentVariable("UE_SDKS_ROOT");
						AutoSdkLocator.Result sdk = String.IsNullOrEmpty(inheritedSdk)
							? await AutoSdkLocator.DiscoverAsync(settings, loggerFactory.CreateLogger("AutoSDK"), context.RequestAborted)
							: new AutoSdkLocator.Result(null, null);
						command = GetUshellCommand(settings, sdk, inheritedSdk, out unavailable);
						break;
					case "uba":
						command = GetUbaVisualizerCommand(settings, out unavailable);
						break;
					default:
						command = null;
						unavailable = $"Unknown tool '{request.Tool}'";
						break;
				}

				if (command == null)
				{
					return Results.BadRequest(new { Error = unavailable ?? $"Unknown tool '{request.Tool}'" });
				}

				try
				{
					ProcessStartInfo startInfo = new ProcessStartInfo(command.Value.exe)
					{
						// ushell and the file manager both expect to start in the workspace, and it does no harm
						// for the others.
						WorkingDirectory = settings.RootDir.FullName,
						UseShellExecute = false,
						RedirectStandardError = command.Value.exe == "/usr/bin/open" || command.Value.exe == "/usr/bin/osascript"
					};
					foreach (string arg in command.Value.args)
					{
						// Empty positional arguments matter to the ushell bootstrap.
						startInfo.ArgumentList.Add(arg);
					}
					using Process? process = Process.Start(startInfo);
					if (process != null && startInfo.RedirectStandardError)
					{
						// These helpers exit after launching the app. Report missing applications and denied
						// Terminal automation access instead of claiming that the launch succeeded.
						string launchError = await process.StandardError.ReadToEndAsync();
						await process.WaitForExitAsync();
						if (process.ExitCode != 0)
						{
							return Results.Json(new { Error = $"Could not launch {request.Tool}: {launchError.Trim()}" }, statusCode: 500);
						}
					}
					return Results.Json(new { Launched = command.Value.exe });
				}
				catch (Exception ex)
				{
					return Results.Json(new { Error = $"Could not launch {command.Value.exe}: {ex.Message}" }, statusCode: 500);
				}
			});

			app.MapGet("/api/job", () =>
			{
				bool running;
				string description;
				string? result;
				lock (s_jobLock)
				{
					running = s_jobCompletion != null && !s_jobCompletion.IsCompleted;
					description = s_jobDescription;
					result = s_jobResult;
				}
				return Results.Json(new
				{
					Running = running,
					Description = description,
					Result = result,
					Change = s_jobChange,
					FileCount = s_jobFileCount,
					Lines = s_jobLog.ToArray()
				});
			});

			app.MapPost("/api/job/cancel", () => Results.Json(new { Cancelled = CancelJob() }));

			string url = $"http://127.0.0.1:{port}/";
			WorkspaceRegistry.ActiveWorkspace? opened = registry.Current;
			Console.WriteLine(opened == null
				? $"UnrealGameSync UI serving at {url} with no project open; add one with + in the window."
				: $"UnrealGameSync UI serving {opened.Settings.ClientName} ({opened.Settings.RootDir}) at {url}");

			// Start polling before the browser opens, so the first page load has rows to draw.
			registry.Start();

			try
			{
				await app.StartAsync();
			}
			catch (IOException ex)
			{
				// Almost always the port already being held by another instance; a stack trace tells the user nothing.
				Console.Error.WriteLine($"Unable to listen on port {port}: {ex.Message}");
				Console.Error.WriteLine($"Another instance may already be running. Pass -Port=<n> to use a different port.");
				return 1;
			}
			if (!noBrowser)
			{
				TryOpenBrowser(url);
			}
			await app.WaitForShutdownAsync();
			await registry.DisposeAsync();
			return 0;
		}

		/// <summary>
		/// Walks up from the working directory looking for a .ugs workspace, matching how the CLI locates it.
		/// </summary>
		private static UserWorkspaceSettings? FindWorkspaceSettings()
		{
			for (DirectoryReference? dir = DirectoryReference.GetCurrentDirectory(); dir != null; dir = dir.ParentDirectory)
			{
				try
				{
					if (UserWorkspaceSettings.TryLoad(dir, out UserWorkspaceSettings? settings))
					{
						return settings;
					}
				}
				catch
				{
					// Guard against directories we can't access, eg. /Users/.ugs
				}
			}
			return null;
		}

		private static DirectoryReference? TryParseDirectory(string? path)
		{
			if (String.IsNullOrWhiteSpace(path))
			{
				return null;
			}
			try
			{
				return new DirectoryReference(path);
			}
			catch
			{
				return null;
			}
		}

		/// <summary>
		/// Expands a leading ~, which the shell would have done but a value typed into a text box carries
		/// through literally.
		/// </summary>
		private static string ExpandHome(string path)
		{
			if (path == "~" || path.StartsWith("~/", StringComparison.Ordinal))
			{
				string home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
				return (path.Length == 1) ? home : Path.Combine(home, path.Substring(2));
			}
			return path;
		}

		private static string? NullIfEmpty(string? value)
		{
			return String.IsNullOrWhiteSpace(value) ? null : value.Trim();
		}

		/// <summary>
		/// The line worth putting in front of the user when a 'ugs' invocation fails. Its user errors are
		/// logged as a single line, so the last non-empty one is the message; the rest is progress.
		/// </summary>
		private static string? FirstErrorLine(string output)
		{
			string? last = null;
			foreach (string line in output.Split('\n'))
			{
				string trimmed = line.Trim();
				if (trimmed.Length > 0)
				{
					last = trimmed;
				}
			}
			return last;
		}

		/// <summary>
		/// Where UGS keeps its per-user settings, matching UnrealGameSyncCmd so that both front ends read
		/// and write the same project list.
		/// </summary>
		private static DirectoryReference GetGlobalConfigFolder()
		{
			DirectoryReference folder = OperatingSystem.IsWindows()
				? DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData)!, "UnrealGameSync")
				: DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.UserProfile)!, ".config", "UnrealGameSync");
			DirectoryReference.CreateDirectory(folder);
			return folder;
		}




		/// <summary>
		/// Pulls the badge layout that the WinForms client uses out of the project config.
		/// </summary>
		private static async Task<object> ReadBadgeConfigAsync(ChangeMonitor monitor, ILogger logger)
		{
			List<List<string>> badgeGroups = new List<List<string>>();
			List<string> serviceBadges = new List<string>();
			List<object> descriptionBadges = new List<object>();

			try
			{
				ConfigFile config = await monitor.GetProjectConfigAsync();

				ConfigSection? defaultSection = config.FindSection("Default");
				if (defaultSection != null)
				{
					foreach (string group in defaultSection.GetValues("BadgeGroups", Array.Empty<string>()) ?? Array.Empty<string>())
					{
						badgeGroups.Add(group.Split(',').Select(x => x.Trim()).Where(x => x.Length > 0).ToList());
					}
					serviceBadges.AddRange((defaultSection.GetValues("ServiceBadges", Array.Empty<string>()) ?? Array.Empty<string>())
						.SelectMany(x => x.Split(',')).Select(x => x.Trim()).Where(x => x.Length > 0));
				}

				ConfigSection? badgeSection = config.FindSection("Badges");
				if (badgeSection != null)
				{
					foreach (string text in badgeSection.GetValues("DescriptionBadges", Array.Empty<string>()) ?? Array.Empty<string>())
					{
						ConfigObject obj = new ConfigObject(text);
						string? pattern = obj.GetValue("Pattern");
						string? name = obj.GetValue("Name");
						if (String.IsNullOrEmpty(pattern) || String.IsNullOrEmpty(name))
						{
							continue;
						}
						descriptionBadges.Add(new
						{
							Pattern = pattern,
							Name = name,
							Group = obj.GetValue("Group"),
							Color = obj.GetValue("Color"),
							HoverColor = obj.GetValue("HoverColor"),
							Url = obj.GetValue("Url")
						});
					}
				}
			}
			catch (Exception ex)
			{
				logger.LogWarning(ex, "Unable to read project config for badge layout");
			}

			return new { BadgeGroups = badgeGroups, ServiceBadges = serviceBadges, DescriptionBadges = descriptionBadges };
		}

		/// <summary>
		/// Every changelist this workspace has been synced to, so the build list can mark them the way the
		/// WinForms client does. WorkspaceState only keeps the latest one and the shared Horde metadata only
		/// knows about syncs that were posted to it, so they are accumulated here as they are observed.
		/// </summary>
		private static List<int> UpdateSyncHistory(UserWorkspaceSettings settings, int currentChange, List<int> additionalChanges)
		{
			FileReference file = FileReference.Combine(settings.RootDir, ".ugs", "sync-history.json");

			SortedSet<int> changes = new SortedSet<int>();
			try
			{
				if (Utility.TryLoadJson(file, out SyncHistory? loaded) && loaded.Changes != null)
				{
					changes.UnionWith(loaded.Changes);
				}
			}
			catch (Exception)
			{
				// A damaged history file is not worth failing the view over; it gets rewritten below.
			}

			int knownCount = changes.Count;
			if (currentChange > 0)
			{
				changes.Add(currentChange);
			}
			changes.UnionWith(additionalChanges);

			if (changes.Count != knownCount)
			{
				try
				{
					Utility.SaveJson(file, new SyncHistory { Changes = changes.ToList() });
				}
				catch (Exception)
				{
					// Read-only workspace root: markers just will not survive a restart.
				}
			}

			return changes.ToList();
		}





		/// <param name="onExit">Returns the final status after the process exits and its output drains. Not called on cancellation.</param>
		private static bool TryStartProcessJob(string exe, List<string> args, string description, UserWorkspaceSettings settings, out string? error, Func<int, string>? onExit = null)
		{
			lock (s_jobLock)
			{
				if (s_jobCompletion != null && !s_jobCompletion.IsCompleted)
				{
					error = $"'{s_jobDescription}' is already running.";
					return false;
				}

				s_jobLog.Clear();
				s_jobFileCount = 0;
				s_jobDescription = description;
				s_jobResult = null;
				// Only a sync has a target changelist. Clearing it here keeps a later job - generating project
				// files, say - from being reported against the change the last sync was aimed at.
				s_jobChange = 0;

				ProcessStartInfo startInfo = new ProcessStartInfo(exe)
				{
					WorkingDirectory = settings.RootDir.FullName,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
					UseShellExecute = false
				};
				foreach (string arg in args)
				{
					startInfo.ArgumentList.Add(arg);
				}

				Process process = new Process();
				process.StartInfo = startInfo;
				process.OutputDataReceived += AppendProcessJobLine;
				process.ErrorDataReceived += AppendProcessJobLine;

				try
				{
					process.Start();
				}
				catch (Exception ex)
				{
					process.Dispose();
					error = $"Unable to run '{exe}': {ex.Message}";
					return false;
				}

				s_jobProcess = process;
				s_jobCancellation = new CancellationTokenSource();
				s_jobLog.Enqueue($"> {exe} {String.Join(' ', args)}");
				process.BeginOutputReadLine();
				process.BeginErrorReadLine();
				s_jobCompletion = CompleteJobAsync(process, s_jobCancellation.Token, onExit);
				error = null;
				return true;
			}
		}

		private static bool TryStartJob(UserWorkspaceSettings settings, List<string> ugsArgs, string description, out string? error)
			=> TryStartProcessJob(s_ugsPath, ugsArgs, description, settings, out error);

		private static bool CancelJob()
		{
			lock (s_jobLock)
			{
				if (s_jobProcess == null || s_jobCompletion == null || s_jobCompletion.IsCompleted)
				{
					return false;
				}
				// Cancellation also ends an output drain after the parent process has already exited.
				AppendJobLine("*** Cancelled by user ***");
				s_jobCancellation?.Cancel();
				// Cancelling the drain can synchronously complete and dispose the job.
				Process? process = s_jobProcess;
				if (process == null)
				{
					return true;
				}
				try
				{
					if (!process.HasExited)
					{
						process.Kill(true);
					}
				}
				catch (InvalidOperationException) when (process.HasExited)
				{
					// It exited between the check and Kill.
				}
				return true;
			}
		}

		private static async Task CompleteJobAsync(Process process, CancellationToken cancellationToken, Func<int, string>? onExit = null)
		{
			TaskCompletionSource exited = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void OnExited(object? sender, EventArgs args) => exited.TrySetResult();
			try
			{
				// Wait for the parent independently of its pipes. A compiler server or daemon may
				// inherit them, so only the final output drain has a deadline, never the build itself.
				process.Exited += OnExited;
				process.EnableRaisingEvents = true;
				if (process.HasExited)
				{
					exited.TrySetResult();
				}
				await exited.Task;
				using CancellationTokenSource drainCancellation = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
				drainCancellation.CancelAfter(TimeSpan.FromSeconds(2));
				try
				{
					await process.WaitForExitAsync(drainCancellation.Token);
				}
				catch (OperationCanceledException) when (drainCancellation.IsCancellationRequested)
				{
					process.CancelOutputRead();
					process.CancelErrorRead();
					if (!cancellationToken.IsCancellationRequested)
					{
						AppendJobLine("Stopped waiting for output from child processes after the job exited.");
					}
				}

				string result = cancellationToken.IsCancellationRequested
					? $"{s_jobDescription} cancelled."
					: onExit?.Invoke(process.ExitCode) ?? (process.ExitCode == 0
						? $"{s_jobDescription} completed."
						: $"{s_jobDescription} failed (exit code {process.ExitCode}).");
				SetJobResult(result);
			}
			catch (Exception ex)
			{
				SetJobResult($"Job completion failed: {ex.Message}");
			}
			finally
			{
				process.Exited -= OnExited;
				lock (s_jobLock)
				{
					s_jobProcess = null;
					s_jobCancellation?.Dispose();
					s_jobCancellation = null;
				}
				process.Dispose();
			}
		}

		private static void SetJobResult(string result)
		{
			lock (s_jobLock)
			{
				s_jobResult = result;
				AppendJobLine(result);
			}
		}

		private static void AppendProcessJobLine(object sender, DataReceivedEventArgs args)
		{
			lock (s_jobLock)
			{
				// Ignore any in-flight output from the previous job after its drain timed out.
				if (ReferenceEquals(sender, s_jobProcess))
				{
					AppendJobLine(args.Data);
				}
			}
		}

		private static readonly System.Text.RegularExpressions.Regex s_fileOpPattern =
			new System.Text.RegularExpressions.Regex(@"p4>\s+(Deleted|Updated|Added|Refreshed|Replaced|Reverted)\b",
				System.Text.RegularExpressions.RegexOptions.Compiled);

		private static void AppendJobLine(string? line)
		{
			if (line != null)
			{
				if (s_fileOpPattern.IsMatch(line))
				{
					Interlocked.Increment(ref s_jobFileCount);
				}
				s_jobLog.Enqueue(line);
				while (s_jobLog.Count > 2000)
				{
					s_jobLog.TryDequeue(out _);
				}
			}
		}

		/// <summary>
		/// Terminal emulators that can run a command, in preference order, paired with the flag that
		/// introduces it. Everything after that flag is passed straight through to the terminal.
		/// </summary>
		private static readonly (string Exe, string CommandFlag)[] s_terminals = new[]
		{
			("gnome-terminal", "--"),
			("konsole", "-e"),
			("xfce4-terminal", "-x"),
			("x-terminal-emulator", "-e"),
			("xterm", "-e")
		};

		/// <summary>
		/// Builds the command line that opens an interactive ushell session in a terminal window.
		/// ushell.sh re-executes itself as an interactive bash, so it needs a terminal to attach to.
		/// </summary>
		private static (string Exe, string[] Args)? GetUshellCommand(UserWorkspaceSettings settings, AutoSdkLocator.Result sdk, string? inheritedSdk, out string? error)
		{
			FileReference script = FileReference.Combine(settings.RootDir, "Engine", "Extras", "ushell", "ushell.sh");
			if (!FileReference.Exists(script))
			{
				error = $"ushell is not synced: {script} does not exist";
				return null;
			}
			string initScript = Path.Combine(AppContext.BaseDirectory, "UshellInit.sh");
			if (!File.Exists(initScript))
			{
				error = "The ushell launcher is missing. Rebuild the UGS UI.";
				return null;
			}
			string[] shellArgs = new[] { initScript, settings.RootDir.FullName, script.FullName, sdk.Root ?? String.Empty, inheritedSdk ?? String.Empty, sdk.Notice ?? String.Empty };

			if (OperatingSystem.IsMacOS())
			{
				// Pass paths as argv, then let AppleScript quote them for the shell in Terminal.
				// Terminal does not inherit the server's working directory.
				const string appleScript = "on run argv\n"
					+ "set shellCommand to \"/bin/bash\"\n"
					+ "repeat with arg in argv\n"
					+ "set shellCommand to shellCommand & \" \" & quoted form of (arg as text)\n"
					+ "end repeat\n"
					+ "tell application \"Terminal\"\n"
					+ "activate\n"
					+ "do script shellCommand\n"
					+ "end tell\nend run";
				error = null;
				return ("/usr/bin/osascript", new[] { "-e", appleScript }.Concat(shellArgs).ToArray());
			}

			foreach ((string exe, string commandFlag) in s_terminals)
			{
				string? path = FindOnPath(exe);
				if (path != null)
				{
					error = null;
					return (path, new[] { commandFlag, "/bin/bash" }.Concat(shellArgs).ToArray());
				}
			}

			error = "No terminal emulator found (looked for " + String.Join(", ", s_terminals.Select(x => x.Exe)) + ")";
			return null;
		}

		/// <summary>
		/// Builds the command line that opens the Unreal Build Accelerator visualizer, following live
		/// traces. macOS prefers the app bundle; Linux selects its Wayland or X11 host from the environment.
		/// </summary>
		private static (string Exe, string[] Args)? GetUbaVisualizerCommand(UserWorkspaceSettings settings, out string? error)
		{
			DirectoryReference binaries = DirectoryReference.Combine(settings.RootDir, "Engine", "Binaries",
				OperatingSystem.IsMacOS() ? "Mac" : "Linux", "UnrealBuildAccelerator");
			DirectoryReference app = DirectoryReference.Combine(binaries, "UbaVisualizer.app");
			if (OperatingSystem.IsMacOS() && DirectoryReference.Exists(app))
			{
				error = null;
				// The Mac visualizer listens when launched without arguments. It treats its first
				// argument as a trace filename, so passing Linux's -listen flag disables discovery.
				return ("/usr/bin/open", new[] { "-a", app.FullName });
			}

			FileReference visualizer = FileReference.Combine(binaries, "UbaVisualizer");
			if (!FileReference.Exists(visualizer))
			{
				error = $"UbaVisualizer is not synced: {visualizer} does not exist";
				return null;
			}

			// UbaVisualizer was checked into Perforce without the execute bit (unlike every other binary
			// beside it), so a workspace synced before that was corrected has a non-executable copy.
			UnixFileMode mode = File.GetUnixFileMode(visualizer.FullName);
			if ((mode & UnixFileMode.UserExecute) == 0)
			{
				try
				{
					File.SetUnixFileMode(visualizer.FullName, mode | UnixFileMode.UserExecute);
				}
				catch (Exception ex)
				{
					error = $"{visualizer} is not executable and the execute bit could not be added: {ex.Message}";
					return null;
				}
			}

			// The visualizer follows WAYLAND_DISPLAY, then DISPLAY, so either kind of session starts it
			// directly. Only a headless one has nothing for it to open a window on.
			error = GetGraphicalSessionError("UbaVisualizer");
			if (error != null)
			{
				return null;
			}

			return (visualizer.FullName, OperatingSystem.IsMacOS() ? Array.Empty<string>() : new[] { "-listen" });
		}

		private static IResult LaunchZenDashboard(UserWorkspaceSettings settings)
		{
			// POST actions are serialized by s_actionLock. Check before looking for the binary:
			// an active build may already have created it but still be linking or packaging it.
			lock (s_jobLock)
			{
				if (s_jobCompletion != null && !s_jobCompletion.IsCompleted)
				{
					return Results.Conflict(new { Error = $"'{s_jobDescription}' is already running." });
				}
			}

			string? unavailable = GetGraphicalSessionError("ZenDashboard");
			if (unavailable != null)
			{
				return Results.BadRequest(new { Error = unavailable });
			}

			string platform = OperatingSystem.IsMacOS() ? "Mac" : "Linux";
			FileReference buildMarker = FileReference.Combine(UserSettings.GetConfigDir(settings.RootDir), $"ZenDashboard-{platform}.building");
			if (!FileReference.Exists(buildMarker) && TryGetZenDashboardCommand(settings, out (string Exe, string[] Args) command))
			{
				return TryStartDetached(command.Exe, command.Args, settings.RootDir.FullName, out string? launchError)
					? Results.Json(new { Launched = command.Exe })
					: Results.Json(new { Error = launchError }, statusCode: 500);
			}

			FileReference runUat = FileReference.Combine(settings.RootDir, "Engine", "Build", "BatchFiles", "RunUAT.sh");
			if (!FileReference.Exists(runUat))
			{
				return Results.Conflict(new { Error = $"{runUat} does not exist yet; sync the workspace first." });
			}

			// A failed/cancelled build can leave a partial Linux executable or Mac bundle. Keep
			// this marker until a successful build, including across a restart of the UI server.
			try
			{
				UserSettings.CreateConfigDir(buildMarker.Directory);
				File.WriteAllText(buildMarker.FullName, String.Empty);
			}
			catch (Exception ex)
			{
				return Results.Json(new { Error = $"Could not prepare the ZenDashboard build: {ex.Message}" }, statusCode: 500);
			}

			List<string> args = new List<string> { runUat.FullName, "BuildTarget", "-Target=ZenDashboard", $"-Platform={platform}" };
			// RunUAT.sh needs bash; /bin/sh may be dash and lose the bundled dotnet PATH.
			bool started = TryStartProcessJob("/bin/bash", args, "Building ZenDashboard", settings, out string? error, exitCode =>
			{
				if (exitCode != 0)
				{
					return $"ZenDashboard build failed (exit code {exitCode}).";
				}
				if (!TryGetZenDashboardCommand(settings, out (string Exe, string[] Args) built))
				{
					return "The build succeeded but did not produce ZenDashboard where it was expected.";
				}
				FileReference.Delete(buildMarker);
				return TryStartDetached(built.Exe, built.Args, settings.RootDir.FullName, out string? launchError)
					? "ZenDashboard launched."
					: launchError!;
			});
			return started
				? Results.Json(new { Building = true, Command = String.Join(' ', args) })
				: Results.Conflict(new { Error = error });
		}

		/// <summary>
		/// Finds the ZenDashboard that BuildTarget produces, at the path FZenDashboardLauncher expects: the
		/// app bundle on macOS, the bare executable on Linux. Always the Development configuration.
		/// </summary>
		private static bool TryGetZenDashboardCommand(UserWorkspaceSettings settings, out (string Exe, string[] Args) command)
		{
			if (OperatingSystem.IsMacOS())
			{
				DirectoryReference app = DirectoryReference.Combine(settings.RootDir, "Engine", "Binaries", "Mac", "ZenDashboard.app");
				command = ("/usr/bin/open", new[] { "-n", "-a", app.FullName });
				// UBT can leave an incomplete app bundle behind after a failed or cancelled build.
				return FileReference.Exists(FileReference.Combine(app, "Contents", "MacOS", "ZenDashboard"));
			}

			FileReference exe = FileReference.Combine(settings.RootDir, "Engine", "Binaries", "Linux", "ZenDashboard");
			command = (exe.FullName, Array.Empty<string>());
			return FileReference.Exists(exe);
		}

		/// <summary>
		/// Starts a GUI tool and leaves it running on its own, checking launch errors from the macOS helper.
		/// </summary>
		private static bool TryStartDetached(string exe, string[] args, string workingDirectory, out string? error)
		{
			try
			{
				ProcessStartInfo startInfo = new ProcessStartInfo(exe)
				{
					WorkingDirectory = workingDirectory,
					UseShellExecute = false,
					RedirectStandardError = exe == "/usr/bin/open"
				};
				foreach (string arg in args)
				{
					startInfo.ArgumentList.Add(arg);
				}
				using Process? process = Process.Start(startInfo);
				if (process == null)
				{
					error = $"Could not launch {exe}: no process was started.";
					return false;
				}
				if (startInfo.RedirectStandardError)
				{
					// open exits after launching the app; starting the helper alone does not mean it succeeded.
					string launchError = process.StandardError.ReadToEnd();
					process.WaitForExit();
					if (process.ExitCode != 0)
					{
						error = $"Could not launch {exe} (exit code {process.ExitCode}): {launchError.Trim()}";
						return false;
					}
				}
				error = null;
				return true;
			}
			catch (Exception ex)
			{
				error = $"Could not launch {exe}: {ex.Message}";
				return false;
			}
		}

		/// <summary>
		/// Explains why a GUI tool cannot open a window here, or returns null when it can. macOS always has a
		/// window server; a Linux session started over SSH may have neither WAYLAND_DISPLAY nor DISPLAY.
		/// </summary>
		private static string? GetGraphicalSessionError(string tool)
		{
			if (OperatingSystem.IsLinux() && String.IsNullOrEmpty(Environment.GetEnvironmentVariable("WAYLAND_DISPLAY"))
				&& String.IsNullOrEmpty(Environment.GetEnvironmentVariable("DISPLAY")))
			{
				return $"{tool} needs a graphical session, but neither WAYLAND_DISPLAY nor DISPLAY is set.";
			}
			return null;
		}

		private static string? FindOnPath(string exe)
		{
			foreach (string dir in (Environment.GetEnvironmentVariable("PATH") ?? String.Empty).Split(Path.PathSeparator))
			{
				if (dir.Length > 0)
				{
					string candidate = Path.Combine(dir, exe);
					if (File.Exists(candidate))
					{
						return candidate;
					}
				}
			}
			return null;
		}

		private static async Task<CommandResult> RunUgsAsync(DirectoryReference workingDir, IEnumerable<string> ugsArgs)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(s_ugsPath)
			{
				WorkingDirectory = workingDir.FullName,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				UseShellExecute = false
			};
			foreach (string arg in ugsArgs)
			{
				startInfo.ArgumentList.Add(arg);
			}

			using Process process = new Process();
			process.StartInfo = startInfo;
			try
			{
				process.Start();
			}
			catch (Exception ex)
			{
				return new CommandResult(-1, $"Unable to run '{s_ugsPath}': {ex.Message}");
			}

			Task<string> stdout = process.StandardOutput.ReadToEndAsync();
			Task<string> stderr = process.StandardError.ReadToEndAsync();
			await process.WaitForExitAsync();

			string output = (await stdout) + (await stderr);
			return new CommandResult(process.ExitCode, output);
		}

		/// <summary>
		/// Parses the category lines printed by 'ugs filter', eg:
		///   6703e989-d912-451d-93ad-b48de748d282 Yes (Default) Content
		/// The scope is one of (Default), (Workspace), (Global) or (Preset: Name) - the last of which
		/// contains a space, so scan to the closing bracket rather than assuming a single token.
		/// </summary>
		private static List<FilterCategory> ParseFilterCategories(string output)
		{
			List<FilterCategory> categories = new List<FilterCategory>();
			foreach (string rawLine in output.Split('\n'))
			{
				string line = rawLine.Trim();
				string[] tokens = line.Split(' ', StringSplitOptions.RemoveEmptyEntries);
				if (tokens.Length < 4 || !Guid.TryParse(tokens[0], out _))
				{
					continue;
				}

				bool enabled = tokens[1].Equals("Yes", StringComparison.OrdinalIgnoreCase);

				int nameIndex = 2;
				string scope = String.Empty;
				if (tokens[2].StartsWith('('))
				{
					while (nameIndex < tokens.Length && !tokens[nameIndex].EndsWith(')'))
					{
						nameIndex++;
					}
					scope = String.Join(' ', tokens.Skip(2).Take(nameIndex - 1)).Trim('(', ')');
					nameIndex++;
				}

				if (nameIndex >= tokens.Length)
				{
					continue;
				}

				categories.Add(new FilterCategory(tokens[0], String.Join(' ', tokens.Skip(nameIndex)), enabled, scope));
			}
			return categories;
		}

		/// <summary>
		/// Pulls the indented lines that follow a heading such as "Combined view:".
		/// </summary>
		private static List<string> ParseViewSection(string output, string heading)
		{
			List<string> lines = new List<string>();
			bool inSection = false;
			foreach (string rawLine in output.Split('\n'))
			{
				string line = rawLine.TrimEnd('\r');
				if (line.Trim().Equals(heading, StringComparison.OrdinalIgnoreCase))
				{
					inSection = true;
					continue;
				}
				if (inSection)
				{
					if (line.StartsWith("  ", StringComparison.Ordinal) && line.Trim().Length > 0)
					{
						lines.Add(line.Trim());
					}
					else if (line.Trim().Length > 0)
					{
						break;
					}
				}
			}
			return lines;
		}

		private static object Describe(FilterSettings filter, bool? syncBaseContent)
		{
			return new
			{
				filter.AllProjects,
				filter.LocalProjects,
				filter.AllProjectsInSln,
				filter.UprojectSpecificSln,
				View = filter.View,
				SyncBaseContent = syncBaseContent
			};
		}

		/// <summary>
		/// Reads the global (all workspaces) filter from Global.json, the same file the CLI uses.
		/// </summary>
		private static FilterSettings? TryReadGlobalFilter()
		{
			try
			{
				DirectoryReference configFolder = DirectoryReference.Combine(
					DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.UserProfile)!, ".config", "UnrealGameSync");
				GlobalSettingsFile globalSettings = GlobalSettingsFile.Create(FileReference.Combine(configFolder, "Global.json"));
				return globalSettings.Global.Filter;
			}
			catch (Exception)
			{
				return null;
			}
		}


		/// <summary>
		/// Where the project keeps its UGS logo, following WorkspaceControl: the project's own directory for
		/// a .uproject, and the directory above for a .uefnproject, which sits inside one. Null when the
		/// project is not one of those two kinds or has no logo checked in.
		/// </summary>
		private static FileReference? GetProjectLogoFile(UserWorkspaceSettings settings)
		{
			FileReference projectFile = new FileReference(settings.RootDir.FullName + settings.ProjectPath);

			DirectoryReference? baseDir;
			if (projectFile.HasExtension(".uefnproject"))
			{
				baseDir = projectFile.Directory.ParentDirectory;
			}
			else if (projectFile.HasExtension(".uproject"))
			{
				baseDir = projectFile.Directory;
			}
			else
			{
				// A stream path rather than a project, so there is no project directory to look in.
				baseDir = null;
			}

			if (baseDir == null)
			{
				return null;
			}

			FileReference logoFile = FileReference.Combine(baseDir, "Build", "UnrealGameSync.png");
			return FileReference.Exists(logoFile) ? logoFile : null;
		}

		private static void TryOpenBrowser(string url)
		{
			try
			{
				Process.Start(new ProcessStartInfo(url) { UseShellExecute = true });
			}
			catch (Exception)
			{
				// Headless or no handler registered; the URL is printed above either way.
			}
		}


		private sealed class SyncHistory
		{
			public List<int>? Changes { get; set; }
		}

		private sealed record FilterCategory(string Id, string Name, bool Enabled, string Scope);
		private sealed record CommandResult(int ExitCode, string Output);

		public sealed record ProjectRequest(string? RootDir, string? ProjectPath);
		public sealed record AddProjectRequest(string? Path, string? Project);

		public sealed record SyncRequest(int Change, bool Only, bool Clobber, bool Build, bool ProjectFiles, bool FastSync);
		public sealed record LaunchRequest(string Tool);
		public sealed record FilterChangeRequest(string Id, bool Include, bool Global);
		public sealed record GeneralChangeRequest(string Key, bool Value, bool Global);
		public sealed record ViewChangeRequest(List<string>? Lines, bool Global);

		public sealed record FilterApplyRequest(
			List<string>? Include,
			List<string>? Exclude,
			bool? AllProjects,
			bool? LocalProjects,
			bool? AllProjectsInSln,
			bool? UprojectSpecificSln,
			bool? SyncBaseContent,
			List<string>? View,
			bool Global);




	}
}
