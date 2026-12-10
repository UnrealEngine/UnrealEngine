// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Data;
using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using UnrealGameSync.Forms;

namespace UnrealGameSync
{
	interface IMainWindowTabPanel : IDisposable
	{
		void Activate();
		void Deactivate();
		void Hide();
		void Show();
		bool IsBusy();
		bool CanClose();
		bool CanSyncNow();
		void SyncLatestChange();
		bool CanLaunchEditor();
		void LaunchEditor();
		void UpdateSettings();

		Color? TintColor
		{
			get;
		}

		TabState TabState
		{
			get;
		}

		Tuple<TaskbarState, float> DesiredTaskbarState
		{
			get;
		}

		UserSelectedProjectSettings SelectedProject
		{
			get;
		}
	}

	partial class MainWindow : ThemedForm, IWorkspaceControlOwner
	{
		class WorkspaceIssueMonitor
		{
			public IssueMonitor _issueMonitor;
			public int _refCount;

			public WorkspaceIssueMonitor(IssueMonitor issueMonitor)
			{
				_issueMonitor = issueMonitor;
			}
		}

		[Flags]
		enum OpenProjectOptions
		{
			None,
			Quiet,
		}

		/// <summary>
		/// Minimum version of the launcher that should be installed. Users will be prompted to upgrade it if the installed version is older than this.
		/// </summary>
		static readonly int s_minLauncherVersion = MakeLauncherVersion(1, 19);

		/// <summary>
		/// Minimum window size at 96 dpi. Must match the MinimumSize set in the Designer; used to recompute
		/// MinimumSize for the current DPI instead of relying on incremental rescaling, which drifts.
		/// </summary>
		static readonly Size s_designMinimumSize = new Size(800, 350);

		[DllImport("uxtheme.dll", CharSet = CharSet.Unicode)]
		static extern int SetWindowTheme(IntPtr hWnd, string pszSubAppName, string pszSubIdList);

		[DllImport("user32.dll")]
		public static extern int SendMessage(IntPtr hWnd, int wMsg, int wParam, int lParam);

		private const int WmSetredraw = 11;

		readonly UpdateMonitor _updateMonitor;
		readonly SynchronizationContext _mainThreadSynchronizationContext;
		readonly List<IssueMonitor> _defaultIssueMonitors = new List<IssueMonitor>();
		readonly List<WorkspaceIssueMonitor> _workspaceIssueMonitors = new List<WorkspaceIssueMonitor>();

		readonly string? _apiUrl;
		readonly DirectoryReference _dataFolder;
		readonly IPerforceSettings _defaultPerforceSettings;
		readonly IServiceProvider _serviceProvider;
		readonly ILogger _logger;
		readonly UserSettings _settings;
		int _tabMenuTabIdx = -1;
		int _changingWorkspacesRefCount;

		/// <summary>
		/// Workspace info for projects which failed to open, keyed by local project path. 
		/// Reading it searches the project's parent directories on disk.
		/// A null value means the read is still in progress.
		/// </summary>
		readonly Dictionary<string, CachedWorkspaceInfo?> _errorTabWorkspaceInfo = new Dictionary<string, CachedWorkspaceInfo?>(StringComparer.OrdinalIgnoreCase);

		bool _allowClose = false;

		System.Threading.Timer? _scheduleTimer;
		System.Threading.Timer? _scheduleSettledTimer;

		/// <summary>
		/// How often the tabs of projects that failed to open are looked at, in milliseconds, for a p4x virtual workspace that went
		/// offline or is mounted again (<see cref="PollOfflineTabs"/>)
		/// </summary>
		const int OfflineTabsTimerInterval = 2000;

		/// <summary>
		/// Runs <see cref="PollOfflineTabs"/>
		/// </summary>
		System.Windows.Forms.Timer? _offlineTabsTimer;

		readonly string _originalExecutableFileName;
		readonly bool _preview;

		IMainWindowTabPanel? _currentTabPanel;

		AutomationServer? _automationServer;

		readonly bool _allowCreatingHandle;

		Rectangle _primaryWorkArea;
		readonly List<IssueAlertWindow> _alertWindows = new List<IssueAlertWindow>();

		public ToolUpdateMonitor ToolUpdateMonitor { get; private set; }

		public MainWindow(UpdateMonitor inUpdateMonitor, string? apiUrl, DirectoryReference dataFolder, string originalExecutableFileName, bool preview, List<(UserSelectedProjectSettings, ModalTask<OpenProjectInfo>)> startupTasks, IPerforceSettings defaultPerforceSettings, IServiceProvider serviceProvider, UserSettings settings, string? uri)
		{
			_serviceProvider = serviceProvider;
			_logger = _serviceProvider.GetRequiredService<ILogger<MainWindow>>();

			_logger.LogInformation("Opening Main Window for {NumProject} projects. Last Project {LastProject}", startupTasks.Count, settings.LastProject);

			InitializeComponent();
			Font = new Font("Segoe UI", 8.25F, FontStyle.Regular, GraphicsUnit.Point, ((byte)(0)));

			_updateMonitor = inUpdateMonitor;
			_mainThreadSynchronizationContext = SynchronizationContext.Current!;
			_apiUrl = apiUrl;
			_dataFolder = dataFolder;
			_originalExecutableFileName = originalExecutableFileName;
			_preview = preview;
			_defaultPerforceSettings = defaultPerforceSettings;
			ToolUpdateMonitor = new ToolUpdateMonitor(_defaultPerforceSettings, _dataFolder, settings, _serviceProvider.GetRequiredService<ILogger<ToolUpdateMonitor>>(), _serviceProvider);

			_settings = settings;

			// While creating tab controls during startup, we need to prevent layout calls resulting in the window handle being created too early. Disable layout calls here.
			SuspendLayout();
			TabPanel.SuspendLayout();

			TabControl.OnTabChanged += TabControl_OnTabChanged;
			TabControl.OnNewTabClick += TabControl_OnNewTabClick;
			TabControl.OnTabClicked += TabControl_OnTabClicked;
			TabControl.OnTabCloseRequested += TabControl_OnTabCloseRequested;
			TabControl.OnTabClosing += TabControl_OnTabClosing;
			TabControl.OnTabClosed += TabControl_OnTabClosed;
			TabControl.OnTabReorder += TabControl_OnTabReorder;
			TabControl.OnButtonClick += TabControl_OnButtonClick;

			SetupDefaultControl();

			int selectTabIdx = -1;
			foreach ((UserSelectedProjectSettings project, ModalTask<OpenProjectInfo> startupTask) in startupTasks)
			{
				int tabIdx = -1;
				if (startupTask.Succeeded)
				{
					tabIdx = TryOpenProject(startupTask.Result, -1, OpenProjectOptions.Quiet);
				}
				else if (startupTask.Failed)
				{
					_logger.LogError("StartupProject Error: {Message}", startupTask.Error);
					CreateErrorPanel(-1, project, startupTask);
				}

				if (tabIdx != -1 && _settings.LastProject != null && project.Equals(_settings.LastProject))
				{
					selectTabIdx = tabIdx;
				}
			}

			if (selectTabIdx != -1)
			{
				TabControl.SelectTab(selectTabIdx);
			}
			else if (TabControl.GetTabCount() > 0)
			{
				TabControl.SelectTab(0);
			}

			StartScheduleTimer();

			_offlineTabsTimer = new System.Windows.Forms.Timer { Interval = OfflineTabsTimerInterval };
			_offlineTabsTimer.Tick += (s, e) => PollOfflineTabs();
			_offlineTabsTimer.Start();

			if (_preview)
			{
				Text += $" {Program.GetVersionString()} (UNSTABLE)";
			}

			ILogger<AutomationServer> automationLogger = _serviceProvider.GetRequiredService<ILogger<AutomationServer>>();
			if (!Program.IsIsolatedInstance)
			{
				_automationServer = new AutomationServer(request => { _mainThreadSynchronizationContext.Post(obj => PostAutomationRequest(request), null); }, uri, automationLogger);
			}

			// Allow creating controls from now on
			TabPanel.ResumeLayout(false);
			ResumeLayout(false);

			foreach (string defaultIssueApiUrl in DeploymentSettings.Instance.DefaultIssueApiUrls)
			{
				_defaultIssueMonitors.Add(CreateIssueMonitor(defaultIssueApiUrl, defaultPerforceSettings.UserName));
			}

			_allowCreatingHandle = true;

			foreach (WorkspaceIssueMonitor workspaceIssueMonitor in _workspaceIssueMonitors)
			{
				workspaceIssueMonitor._issueMonitor.Start();
			}

			ToolUpdateMonitor.Start();
		}

		void PostAutomationRequest(AutomationRequest request)
		{
			try
			{
				if (!CanFocus)
				{
					request.SetOutput(new AutomationRequestOutput(AutomationRequestResult.Busy));
				}
				else if (request.Input.Type == AutomationRequestType.SyncProject)
				{
					AutomationRequestOutput? output = StartAutomatedSync(request, true);
					if (output != null)
					{
						request.SetOutput(output);
					}
				}
				else if (request.Input.Type == AutomationRequestType.FindProject)
				{
					AutomationRequestOutput output = FindProject(request);
					request.SetOutput(output);
				}
				else if (request.Input.Type == AutomationRequestType.OpenProject)
				{
					AutomationRequestOutput? output = StartAutomatedSync(request, false);
					if (output != null)
					{
						request.SetOutput(output);
					}
				}
				else if (request.Input.Type == AutomationRequestType.ExecCommand)
				{
					AutomationRequestOutput output = StartExecCommand(request);
					request.SetOutput(output);
				}
				else if (request.Input.Type == AutomationRequestType.OpenIssue)
				{
					AutomationRequestOutput output = OpenIssue(request);
					request.SetOutput(new AutomationRequestOutput(AutomationRequestResult.Ok));
				}
				else if (request.Input.Type == AutomationRequestType.RunCustomTool)
				{
					AutomationRequestOutput output = RunCustomTool(request);
					request.SetOutput(output);
				}
				else
				{
					request.SetOutput(new AutomationRequestOutput(AutomationRequestResult.Invalid));
				}
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Exception running automation request");
				request.SetOutput(new AutomationRequestOutput(AutomationRequestResult.Invalid));
			}
		}

		AutomationRequestOutput StartExecCommand(AutomationRequest request)
		{
			using BinaryReader reader = new BinaryReader(new MemoryStream(request.Input.Data));
			string streamName = reader.ReadString();
			int changelist = reader.ReadInt32();
			string command = reader.ReadString();
			string projectPath = reader.ReadString();

			AutomatedBuildWindow.BuildInfo? buildInfo;
			if (!AutomatedBuildWindow.ShowModal(this, _defaultPerforceSettings, streamName, projectPath, changelist, command.ToString(), _settings, _serviceProvider, out buildInfo))
			{
				return new AutomationRequestOutput(AutomationRequestResult.Canceled);
			}

			WorkspaceControl? workspace;
			if (!OpenWorkspaceForAutomation(buildInfo.SelectedWorkspaceInfo, streamName, buildInfo.ProjectPath, out workspace))
			{
				return new AutomationRequestOutput(AutomationRequestResult.Error);
			}

			workspace.AddStartupCallback((control, cancel) => StartExecCommandAfterStartup(control, cancel, buildInfo.Sync ? changelist : -1, buildInfo.ExecCommand));
			return new AutomationRequestOutput(AutomationRequestResult.Ok);
		}

		private static void StartExecCommandAfterStartup(WorkspaceControl workspace, bool cancel, int changelist, string command)
		{
			if (!cancel)
			{
				if (changelist == -1)
				{
					StartExecCommandAfterSync(workspace, WorkspaceUpdateResult.Success, command);
				}
				else
				{
					// I believe we want to bypass the known CL here
					workspace.SyncChange(changelist, true, result => StartExecCommandAfterSync(workspace, result, command), true);
				}
			}
		}

		private static void StartExecCommandAfterSync(WorkspaceControl workspace, WorkspaceUpdateResult result, string command)
		{
			if (result == WorkspaceUpdateResult.Success && command != null)
			{
				string cmdExe = Environment.GetEnvironmentVariable("COMSPEC") ?? "C:\\Windows\\System32\\cmd.exe";
				workspace.ExecCommand("Run build command", "Running build command", cmdExe, String.Format("/c {0}", command), workspace.BranchDirectoryName.FullName, true);
			}
		}

		AutomationRequestOutput? StartAutomatedSync(AutomationRequest request, bool forceSync)
		{
			ShowAndActivate();

			using BinaryReader reader = new BinaryReader(new MemoryStream(request.Input.Data));
			string streamName = reader.ReadString();
			string projectPath = reader.ReadString();

			AutomatedSyncWindow.WorkspaceInfo? workspaceInfo;
			if (!AutomatedSyncWindow.ShowModal(this, _defaultPerforceSettings, streamName, projectPath, _settings, out workspaceInfo, _serviceProvider))
			{
				return new AutomationRequestOutput(AutomationRequestResult.Canceled);
			}

			WorkspaceControl? workspace;
			if (!OpenWorkspaceForAutomation(workspaceInfo, streamName, projectPath, out workspace))
			{
				return new AutomationRequestOutput(AutomationRequestResult.Error);
			}

			if (!forceSync && workspace.CanLaunchEditor())
			{
				return new AutomationRequestOutput(AutomationRequestResult.Ok, Encoding.UTF8.GetBytes(workspace.SelectedFileName.FullName));
			}

			workspace.AddStartupCallback((control, cancel) => StartAutomatedSyncAfterStartup(control, cancel, request));
			return null;
		}

		private bool OpenWorkspaceForAutomation(AutomatedSyncWindow.WorkspaceInfo workspaceInfo, string streamName, string projectPath, [NotNullWhen(true)] out WorkspaceControl? outWorkspace)
		{
			if (workspaceInfo.RequiresStreamSwitch)
			{
				// Close any tab containing this window
				for (int existingTabIdx = 0; existingTabIdx < TabControl.GetTabCount(); existingTabIdx++)
				{
					WorkspaceControl? existingWorkspace = TabControl.GetTabData(existingTabIdx) as WorkspaceControl;
					if (existingWorkspace != null && existingWorkspace.ClientName.Equals(workspaceInfo.WorkspaceName, StringComparison.OrdinalIgnoreCase))
					{
						TabControl.RemoveTab(existingTabIdx);
						break;
					}
				}

				// Switch the stream
				async Task SwitchTask(IPerforceConnection perforce, CancellationToken cancellationToken)
				{
					await perforce.SwitchClientToStreamAsync(streamName, SwitchClientOptions.None, cancellationToken);
				}

				PerforceSettings settings = new PerforceSettings(workspaceInfo.ServerAndPort, workspaceInfo.UserName);
				settings.ClientName = workspaceInfo.WorkspaceName;

				ModalTask? result = PerforceModalTask.Execute(Owner, "Please wait", "Switching streams, please wait...", settings, SwitchTask, _logger, ModalTaskFlags.Quiet);
				if (result == null || !result.Succeeded)
				{
					_logger.LogError("Unable to switch stream ({Message})", result?.Error ?? "Operation cancelled");
					outWorkspace = null;
					return false;
				}
			}

			UserSelectedProjectSettings selectedProject = new UserSelectedProjectSettings(workspaceInfo.ServerAndPort, workspaceInfo.UserName, UserSelectedProjectType.Client, String.Format("//{0}{1}", workspaceInfo.WorkspaceName, projectPath), null);

			int tabIdx = TryOpenProject(selectedProject, -1, OpenProjectOptions.None);
			if (tabIdx == -1)
			{
				_logger.LogError("Unable to open project");
				outWorkspace = null;
				return false;
			}

			WorkspaceControl? workspace = TabControl.GetTabData(tabIdx) as WorkspaceControl;
			if (workspace == null)
			{
				_logger.LogError("Workspace was unable to open");
				outWorkspace = null;
				return false;
			}

			TabControl.SelectTab(tabIdx);
			outWorkspace = workspace;
			return true;
		}

		private static void StartAutomatedSyncAfterStartup(WorkspaceControl workspace, bool cancel, AutomationRequest request)
		{
			if (cancel)
			{
				request.SetOutput(new AutomationRequestOutput(AutomationRequestResult.Canceled));
			}
			else
			{
				workspace.SyncLatestChange(result => CompleteAutomatedSync(result, workspace.SelectedFileName, request));
			}
		}

		static void CompleteAutomatedSync(WorkspaceUpdateResult result, FileReference selectedFileName, AutomationRequest request)
		{
			if (result == WorkspaceUpdateResult.Success)
			{
				request.SetOutput(new AutomationRequestOutput(AutomationRequestResult.Ok, Encoding.UTF8.GetBytes(selectedFileName.FullName)));
			}
			else if (result == WorkspaceUpdateResult.Canceled)
			{
				request.SetOutput(new AutomationRequestOutput(AutomationRequestResult.Canceled));
			}
			else
			{
				request.SetOutput(new AutomationRequestOutput(AutomationRequestResult.Error));
			}
		}

		AutomationRequestOutput FindProject(AutomationRequest request)
		{
			using BinaryReader reader = new BinaryReader(new MemoryStream(request.Input.Data));
			string streamName = reader.ReadString();
			string projectPath = reader.ReadString();

			for (int existingTabIdx = 0; existingTabIdx < TabControl.GetTabCount(); existingTabIdx++)
			{
				WorkspaceControl? existingWorkspace = TabControl.GetTabData(existingTabIdx) as WorkspaceControl;
				if (existingWorkspace != null && String.Equals(existingWorkspace.StreamName, streamName, StringComparison.OrdinalIgnoreCase) && existingWorkspace.SelectedProject != null)
				{
					string? clientPath = existingWorkspace.SelectedProject.ClientPath;
					if (clientPath != null && clientPath.StartsWith("//", StringComparison.Ordinal))
					{
						int slashIdx = clientPath.IndexOf('/', 2);
						if (slashIdx != -1)
						{
							string existingProjectPath = clientPath.Substring(slashIdx);
							if (String.Equals(existingProjectPath, projectPath, StringComparison.OrdinalIgnoreCase))
							{
								return new AutomationRequestOutput(AutomationRequestResult.Ok, Encoding.UTF8.GetBytes(existingWorkspace.SelectedFileName.FullName));
							}
						}
					}
				}
			}

			return new AutomationRequestOutput(AutomationRequestResult.NotFound);
		}

		AutomationRequestOutput OpenIssue(AutomationRequest request)
		{
			using BinaryReader reader = new BinaryReader(new MemoryStream(request.Input.Data));
			int issueId = reader.ReadInt32();

			for (int existingTabIdx = 0; existingTabIdx < TabControl.GetTabCount(); existingTabIdx++)
			{
				WorkspaceControl? existingWorkspace = TabControl.GetTabData(existingTabIdx) as WorkspaceControl;
				if (existingWorkspace != null)
				{
					IssueMonitor issueMonitor = existingWorkspace.GetIssueMonitor();
					if (issueMonitor != null && (DeploymentSettings.Instance.UrlHandleIssueApi == null || String.Equals(issueMonitor.ApiUrl, DeploymentSettings.Instance.UrlHandleIssueApi, StringComparison.OrdinalIgnoreCase)))
					{
						issueMonitor.AddRef();
						try
						{
							Task<IssueData> Func(CancellationToken cancellationToken) => RestApi.GetAsync<IssueData>($"{issueMonitor.ApiUrl}/api/issues/{issueId}", cancellationToken);

							ModalTask<IssueData>? issueTask = ModalTask.Execute(this, "Finding Issue", "Querying issue data, please wait...", Func);
							if (issueTask == null)
							{
								_logger.LogInformation("Operation cancelled");
								return new AutomationRequestOutput(AutomationRequestResult.Canceled);
							}
							else if (issueTask.Succeeded)
							{
								existingWorkspace.ShowIssueDetails(issueTask.Result);
								return new AutomationRequestOutput(AutomationRequestResult.Ok);
							}
							else
							{
								_logger.LogError(issueTask.Exception, "Unable to query issue {IssueId} from {ApiUrl}: {Error}", issueId, issueMonitor.ApiUrl, issueTask.Error);
								return new AutomationRequestOutput(AutomationRequestResult.Error);
							}
						}
						finally
						{
							issueMonitor.Release();
						}
					}
				}
			}

			return new AutomationRequestOutput(AutomationRequestResult.NotFound);
		}

		AutomationRequestOutput RunCustomTool(AutomationRequest request)
		{
			using BinaryReader reader = new BinaryReader(new MemoryStream(request.Input.Data));
			string toolName = reader.ReadString();
			string command = reader.ReadString();

			for (int existingTabIdx = 0; existingTabIdx < TabControl.GetTabCount(); existingTabIdx++)
			{
				WorkspaceControl? existingWorkspace = TabControl.GetTabData(existingTabIdx) as WorkspaceControl;
				if (existingWorkspace != null)
				{
					// make sure the tool monitor has updated its state
					ToolUpdateMonitor.GetDataFromBackendAsync().Wait();

					if (ToolUpdateMonitor.GetTools().FirstOrDefault(t => String.Equals(t.Name, toolName, StringComparison.OrdinalIgnoreCase)) == null)
					{
						_logger.LogError("Unable to find tool {ToolName} when attempting to process uri request to it", toolName);
						return new AutomationRequestOutput(AutomationRequestResult.Error);
					}

					// The command comes from a link anyone can craft. Commands on the deployment's allowlist start straight away. Any other program inside the
					// tool's folder could be a launcher for arbitrary commands, so the user must confirm. Programs outside the tool's folder are refused.
					if (!ToolUpdateMonitor.TryParseUriCommand(toolName, command, out UriToolCommand? uriCommand, out string? error))
					{
						return RefuseUriCommand(toolName, command, error);
					}

					if (uriCommand.IsAllowed(DeploymentSettings.Instance.UriToolCommands, toolName))
					{
						_logger.LogInformation("Running allowlisted uri request '{Command}' from tool {ToolName}", command, toolName);
					}
					else if (!uriCommand.IsInsideToolDir)
					{
						return RefuseUriCommand(toolName, command, $"'{uriCommand.Program}' is not inside the tool's folder (an administrator can allow it with uriToolCommands in Deployment.json)");
					}
					else
					{
						ShowAndActivate();
						string prompt = $"A link is asking UnrealGameSync to run this command from the '{toolName}' tool:\n\n{uriCommand.Program} {uriCommand.Arguments}\n\nOnly continue if you opened this link yourself and trust where it came from.\n\nRun this command?";
						if (MessageBox.Show(this, prompt, "Run Tool Command", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes)
						{
							_logger.LogInformation("User declined uri request to run '{Command}' from tool {ToolName}", command, toolName);
							return new AutomationRequestOutput(AutomationRequestResult.Canceled);
						}
					}

					// this is a async method but we do not wait for it as that blocks UGS
					_ = ToolUpdateMonitor.RunUriCommandAsync(toolName, uriCommand, CancellationToken.None);
					// we have started the tool, no need to check other workspaces for this command
					return new AutomationRequestOutput(AutomationRequestResult.Ok);
				}
			}

			return new AutomationRequestOutput(AutomationRequestResult.NotFound);
		}

		AutomationRequestOutput RefuseUriCommand(string toolName, string command, string error)
		{
			_logger.LogError("Refused uri request to run '{Command}' from tool {ToolName}: {Error}", command, toolName, error);
			ShowAndActivate();
			MessageBox.Show(this, $"A link asked UnrealGameSync to run a command from the '{toolName}' tool, but the command was refused because {error}.\n\n{TruncateForDisplay(command)}", "Command Refused", MessageBoxButtons.OK, MessageBoxIcon.Error);
			return new AutomationRequestOutput(AutomationRequestResult.Invalid);
		}

		static string TruncateForDisplay(string text)
		{
			const int MaxLength = 2000;
			return text.Length <= MaxLength ? text : text.Substring(0, MaxLength) + "... (truncated)";
		}

		protected override void OnHandleCreated(EventArgs e)
		{
			base.OnHandleCreated(e);

			Debug.Assert(_allowCreatingHandle, "Window handle should not be created before constructor has run.");
		}

		void TabControl_OnButtonClick(int buttonIdx, Point location, MouseButtons buttons)
		{
			if (buttonIdx == 0)
			{
				EditSelectedProject(TabControl.GetSelectedTabIndex());
			}
		}

		void TabControl_OnTabClicked(object? tabData, Point location, MouseButtons buttons)
		{
			if (buttons == System.Windows.Forms.MouseButtons.Right)
			{
				Activate();

				int insertIdx = 0;

				while (TabMenu_RecentProjects.DropDownItems[insertIdx] != TabMenu_Recent_Separator)
				{
					TabMenu_RecentProjects.DropDownItems.RemoveAt(insertIdx);
				}

				_tabMenuTabIdx = -1;
				for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
				{
					if (TabControl.GetTabData(idx) == tabData)
					{
						_tabMenuTabIdx = idx;
						break;
					}
				}

				TabMenu_OpenProject.Enabled = _tabMenuTabIdx != -1;

				// Custom... needs a workspace to name, not just any tab. Its handler already bails out when the menu
				// was opened over empty tab-strip space or an error tab, so without this the item looks available and
				// then does nothing. Same two conditions as the guards in TabMenu_TabNames_Custom_Click.
				TabMenu_TabNames_Custom.Enabled = _tabMenuTabIdx != -1 && TabControl.GetTabData(_tabMenuTabIdx) is WorkspaceControl;

				foreach (UserSelectedProjectSettings recentProject in _settings.RecentProjects)
				{
#pragma warning disable CA2000 // warning CA2000: Call System.IDisposable.Dispose on object created by 'new ToolStripMenuItem(recentProject.ToString(), null, new EventHandler((o, e) => TabMenu_OpenRecentProject_Click(recentProject, _tabMenuTabIdx)))' before all references to it are out of scope
					ToolStripMenuItem item = new ToolStripMenuItem(recentProject.ToString(), null, new EventHandler((o, e) => TabMenu_OpenRecentProject_Click(recentProject, _tabMenuTabIdx)));
					TabMenu_RecentProjects.DropDownItems.Insert(insertIdx, item);
#pragma warning restore CA2000
					insertIdx++;
				}

				TabMenu_RecentProjects.Visible = (_settings.RecentProjects.Count > 0);

				TabMenu_TabNames_Stream.Checked = _settings.TabLabels == TabLabels.Stream;
				TabMenu_TabNames_WorkspaceName.Checked = _settings.TabLabels == TabLabels.WorkspaceName;
				TabMenu_TabNames_WorkspaceRoot.Checked = _settings.TabLabels == TabLabels.WorkspaceRoot;
				TabMenu_TabNames_ProjectFile.Checked = _settings.TabLabels == TabLabels.ProjectFile;
				TabMenu_TabNames_Custom.Checked = _settings.TabLabels == TabLabels.Custom;
				TabMenu.Show(TabControl, location);
				ThemeManager?.ApplyThemeRecursively(TabMenu);

				TabControl.LockHover();
			}
		}

		void TabControl_OnTabReorder()
		{
			SaveTabSettings();
		}

		void TabControl_OnTabClosed(object data)
		{
			IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)data;
			if (_currentTabPanel == tabPanel)
			{
				_currentTabPanel = null;
			}
			tabPanel.Dispose();

			SaveTabSettings();
		}

		bool TabControl_OnTabCloseRequested(object tabData, string tabName)
		{
			// A busy tab already asks whether to cancel its operation when it closes
			if (!_settings.ConfirmCloseTab || (tabData is IMainWindowTabPanel tabPanel && tabPanel.IsBusy()))
			{
				return true;
			}

			string prompt = $"Close {tabName}?\n\nTo reopen it, right-click a tab and choose Recent Projects. This prompt can be turned off under Options > Application Settings.";
			return MessageBox.Show(this, prompt, "Close Workspace", MessageBoxButtons.YesNo, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) == DialogResult.Yes;
		}

		bool TabControl_OnTabClosing(object tabData)
		{
			IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)tabData;
			return tabPanel.CanClose();
		}

		/// <summary>
		/// Clean up any resources being used.
		/// </summary>
		/// <param name="disposing">true if managed resources should be disposed; otherwise, false.</param>
		protected override void Dispose(bool disposing)
		{
			if (disposing && (components != null))
			{
				components.Dispose();
			}

			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				((IMainWindowTabPanel)TabControl.GetTabData(idx)).Dispose();
			}

			StopScheduleTimer();

			if (_offlineTabsTimer != null)
			{
				_offlineTabsTimer.Dispose();
				_offlineTabsTimer = null;
			}

			foreach (IssueMonitor defaultIssueMonitor in _defaultIssueMonitors)
			{
				ReleaseIssueMonitor(defaultIssueMonitor);
			}
			_defaultIssueMonitors.Clear();
			Debug.Assert(_workspaceIssueMonitors.Count == 0);

			if (_automationServer != null)
			{
				_automationServer.Dispose();
				_automationServer = null!;
			}

			if (ToolUpdateMonitor != null)
			{
				ToolUpdateMonitor.Dispose();
				ToolUpdateMonitor = null!;
			}

			base.Dispose(disposing);
		}

		public bool ConfirmClose()
		{
			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(idx);
				if (!tabPanel.CanClose())
				{
					return false;
				}
			}
			return true;
		}

		private void MainWindow_FormClosing(object sender, FormClosingEventArgs eventArgs)
		{
			if (!_allowClose && _settings.KeepInTray)
			{
				Hide();
				eventArgs.Cancel = true;
			}
			else
			{
				if (!_allowClose)
				{
					for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
					{
						IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(idx)!;
						if (!tabPanel.CanClose())
						{
							eventArgs.Cancel = true;
							return;
						}
					}
				}

				StopScheduleTimer();
			}

			_settings.WindowVisible = Visible;
			_settings.WindowState = WindowState.ToString();

			Rectangle windowBounds = (WindowState == FormWindowState.Normal) ? new Rectangle(Location, Size) : RestoreBounds;
			if (IsValidWindowBounds(windowBounds))
			{
				_settings.WindowBounds = windowBounds;
			}

			_settings.Save(_logger);
		}

		private void SetupDefaultControl()
		{
			List<StatusLine> lines = new List<StatusLine>();

			StatusLine summaryLine = new StatusLine();
			summaryLine.AddText("To get started, open an existing Unreal project file on your hard drive.");
			lines.Add(summaryLine);

			StatusLine openLine = new StatusLine();
			openLine.AddLink("Open project...", FontStyle.Bold | FontStyle.Underline, () => { OpenNewProject(); });
			openLine.AddText("  |  ");
			openLine.AddLink("Application settings...", FontStyle.Bold | FontStyle.Underline, () => { ModifyApplicationSettings(); });
			lines.Add(openLine);

			DefaultControl.Set(lines, Enumerable.Empty<StatusLine>(), null, null, null);
		}

		/// <inheritdoc/>
		public void SetWorkspaceOffline(WorkspaceControl workspace, string message)
		{
			int tabIdx = TabControl.FindTabIndex(workspace);
			if (tabIdx == -1)
			{
				return;
			}
			// Queued from a timer, so the workspace may have started an operation since, or a modal one may be running (eg. a stream
			// switch), whose dialog lets this run: the tab is replaced on a later look instead
			if (workspace.IsBusy() || (IsHandleCreated && !IsWindowEnabled(Handle)))
			{
				workspace.RetryP4XOffline();
				return;
			}
			CreateErrorPanel(tabIdx, workspace.SelectedProject, message, TabControl.GetSelectedTabIndex() == tabIdx, offline: true);
		}

		/// <summary>
		/// Looks at the tabs of the projects that failed to open (<see cref="BeginOfflineLook"/>)
		/// </summary>
		void PollOfflineTabs()
		{
			// A modal dialog (eg. Retry, or the settings of a project) may be replacing a tab
			if (IsDisposed || (IsHandleCreated && !IsWindowEnabled(Handle)))
			{
				return;
			}
			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				if (TabControl.GetTabData(idx) is ErrorPanel panel)
				{
					BeginOfflineLook(panel);
				}
			}
		}

		/// <summary>
		/// Looks at the workspace of a project that failed to open, on a thread of the pool, for a p4x virtual workspace that isn't
		/// mounted: its tab is marked offline, and once the project file is back the project is opened again in the background
		/// (<see cref="ReopenOfflineProject"/>). Each tab has its own look, so that a folder that doesn't answer holds back its own
		/// tab only. Nothing here touches a folder on the UI thread: the folder of a virtual workspace whose service hung blocks
		/// every file call. A project whose local path isn't known isn't looked at.
		/// </summary>
		/// <param name="panel">The tab of the project</param>
		void BeginOfflineLook(ErrorPanel panel)
		{
			string? localPath = panel.LocalPath;
			if (localPath == null || panel.Looking || panel.Reopening)
			{
				return;
			}

			panel.Looking = true;
			Task.Run(() => GetOfflineProjectState(localPath)).ContinueWith(task =>
			{
				panel.Looking = false;
				if (IsDisposed || !task.IsCompletedSuccessfully || panel.Reopening || TabControl.FindTabIndex(panel) == -1)
				{
					return;
				}

				(bool offline, bool exists) = task.Result;
				if (offline)
				{
					panel.Offline = true;
				}
				else if (panel.Offline && exists)
				{
					ReopenOfflineProject(panel);
				}
			}, TaskScheduler.FromCurrentSynchronizationContext());
		}

		/// <summary>
		/// Whether a project is in a p4x virtual workspace that isn't mounted, and whether its file exists
		/// </summary>
		/// <param name="localPath">The local path of the project file</param>
		static (bool Offline, bool Exists) GetOfflineProjectState(string localPath)
		{
			try
			{
				FileReference file = new FileReference(localPath);
				return (UnrealGameSync.P4X.P4XWorkspace.IsOffline(file.Directory, null), FileReference.Exists(file));
			}
			catch (Exception ex) when (ex is ArgumentException || ex is NotSupportedException || ex is IOException || ex is UnauthorizedAccessException)
			{
				return (false, false);
			}
		}

		/// <summary>
		/// Opens the project of a tab again, whose p4x virtual workspace is mounted again, without the dialog of
		/// <see cref="TryOpenProject(UserSelectedProjectSettings, int, OpenProjectOptions)"/>: the settings of the project are read
		/// in the background, and the tab is replaced when they are. A project that can't be opened shows its error in the tab.
		/// </summary>
		/// <param name="panel">The tab of the project</param>
		void ReopenOfflineProject(ErrorPanel panel)
		{
			UserSelectedProjectSettings project = panel.SelectedProject;
			_logger.LogInformation("The p4x virtual workspace of {Project} is mounted again; opening the project", project);

			panel.Offline = false;
			panel.Reopening = true;

			ILogger<OpenProjectInfo> projectLogger = _serviceProvider.GetRequiredService<ILogger<OpenProjectInfo>>();
			PerforceSettings perforceSettings = Utility.OverridePerforceSettings(_defaultPerforceSettings, project.ServerAndPort, project.UserName);
			// Stops reading the settings when the tab is closed or replaced, eg. by another project of the same workspace
			CancellationToken cancellationToken = panel.Closed;

			async Task<OpenProjectInfo> DetectSettingsAsync()
			{
				using IPerforceConnection perforce = await PerforceConnection.CreateAsync(perforceSettings, projectLogger);

				// Logs in as PerforceModalTask does, without asking for a password
				string? password = perforceSettings.Password;
				PerforceResponse<LoginRecord> response = String.IsNullOrEmpty(password)
					? await perforce.TryGetLoginStateAsync(cancellationToken)
					: await perforce.TryLoginAsync(PerforceModalTask.LoginOptions, null, password, null, cancellationToken);
				if (!response.Succeeded)
				{
					throw new PerforceLoginException(response);
				}

				return await OpenProjectWindow.DetectSettingsAsync(perforce, project, _settings, false, projectLogger, cancellationToken);
			}

			Task.Run(DetectSettingsAsync, cancellationToken).ContinueWith(task =>
			{
				panel.Reopening = false;

				OpenProjectInfo? openProjectInfo = task.IsCompletedSuccessfully ? task.Result : null;

				int tabIdx = IsDisposed ? -1 : TabControl.FindTabIndex(panel);
				if (tabIdx == -1)
				{
					openProjectInfo?.WorkspaceStateWrapper.Dispose();
					return;
				}
				// A modal dialog is running: the project is opened on a later look instead
				if (IsHandleCreated && !IsWindowEnabled(Handle))
				{
					openProjectInfo?.WorkspaceStateWrapper.Dispose();
					panel.Offline = true;
					return;
				}

				if (openProjectInfo != null)
				{
					int newTabIdx = TryOpenProject(openProjectInfo, tabIdx, OpenProjectOptions.Quiet);
					if (newTabIdx != tabIdx)
					{
						// No tab was made of the settings
						openProjectInfo.WorkspaceStateWrapper.Dispose();

						// The project was opened in another tab in the meantime: this one has nothing left to show
						tabIdx = TabControl.FindTabIndex(panel);
						if (newTabIdx != -1 && tabIdx != -1)
						{
							TabControl.RemoveTab(tabIdx);
						}
					}
				}
				else if (!task.IsCanceled)
				{
					CreateErrorPanel(tabIdx, project, new ModalTask<OpenProjectInfo>(task), TabControl.GetSelectedTabIndex() == tabIdx);
				}
			}, CancellationToken.None, TaskContinuationOptions.None, TaskScheduler.FromCurrentSynchronizationContext());
		}

		[DllImport("user32.dll")]
		[return: MarshalAs(UnmanagedType.Bool)]
		private static extern bool IsWindowEnabled(IntPtr hWnd);

		/// <summary>
		/// Shows the error of a project that failed to open in a tab, which opens the project again by itself when the error is
		/// that its p4x virtual workspace isn't mounted
		/// </summary>
		private void CreateErrorPanel(int replaceTabIdx, UserSelectedProjectSettings project, ModalTask task, bool selectTab = true)
		{
			FileReference? offlineProjectFile = (task.Exception as UserErrorException)?.OfflineProjectFile;
			CreateErrorPanel(replaceTabIdx, project, task.Error, selectTab, offlineProjectFile != null, offlineProjectFile?.FullName);
		}

		private void CreateErrorPanel(int replaceTabIdx, UserSelectedProjectSettings project, string message, bool selectTab = true, bool offline = false, string? localPath = null)
		{
			_logger.LogError("{Error}", message ?? "Unknown error");

			if (offline)
			{
				message += "\nUGS opens the project again by itself once it's mounted.";
			}

			ErrorPanel errorPanel = new ErrorPanel(project) { Offline = offline };
			errorPanel.LocalPath ??= localPath;
			errorPanel.Parent = TabPanel;
			errorPanel.BorderStyle = BorderStyle.FixedSingle;
			errorPanel.BackColor = Theme.BackgroundColor;
			errorPanel.Location = new Point(0, 0);
			errorPanel.Dock = DockStyle.Fill;
			errorPanel.Hide();

			string summaryText = String.Format("Unable to open '{0}'.", project.ToString());

			int newContentWidth = Math.Max(TextRenderer.MeasureText(summaryText, errorPanel.Font).Width, 400);
			if (!String.IsNullOrEmpty(message))
			{
				newContentWidth = Math.Max(newContentWidth, TextRenderer.MeasureText(message, errorPanel.Font).Width);
			}

			errorPanel.SetContentWidth(newContentWidth);

			List<StatusLine> lines = new List<StatusLine>();

			StatusLine summaryLine = new StatusLine();
			summaryLine.AddText(summaryText);
			lines.Add(summaryLine);

			if (!String.IsNullOrEmpty(message))
			{
				lines.Add(new StatusLine() { LineHeight = 0.5f });

				foreach (string messageLine in message.Split('\n'))
				{
					StatusLine errorLine = new StatusLine();
					errorLine.AddText(messageLine);
					errorLine.LineHeight = 0.8f;
					lines.Add(errorLine);
				}
			}

			lines.Add(new StatusLine() { LineHeight = 0.5f });

			StatusLine actionLine = new StatusLine();
			actionLine.AddLink("Retry", FontStyle.Bold | FontStyle.Underline, () =>
			{
				BeginInvoke(new System.Windows.Forms.MethodInvoker(() => TryOpenProject(project, TabControl.FindTabIndex(errorPanel))));
			});
			actionLine.AddText(" | ");
			actionLine.AddLink("Settings", FontStyle.Bold | FontStyle.Underline, () =>
			{
				BeginInvoke(new System.Windows.Forms.MethodInvoker(() => EditSelectedProject(errorPanel)));
			});
			actionLine.AddText(" | ");
			actionLine.AddLink("Close", FontStyle.Bold | FontStyle.Underline, () =>
			{
				BeginInvoke(new System.Windows.Forms.MethodInvoker(() => TabControl.RemoveTab(TabControl.FindTabIndex(errorPanel))));
			});
			lines.Add(actionLine);

			errorPanel.Set(lines, Enumerable.Empty<StatusLine>(), null, null, null);

			string newTabName = GetErrorTabName(project);
			if (replaceTabIdx == -1)
			{
				int tabIdx = TabControl.InsertTab(-1, newTabName, errorPanel, errorPanel.TintColor);
				TabControl.SelectTab(tabIdx);
			}
			else
			{
				TabControl.InsertTab(replaceTabIdx + 1, newTabName, errorPanel, errorPanel.TintColor);
				TabControl.RemoveTab(replaceTabIdx);
				if (selectTab)
				{
					TabControl.SelectTab(replaceTabIdx);
				}
			}

			BeginReadCachedWorkspaceInfo(project);

			// Without waiting for the timer: a workspace that is mounted again before the first look isn't seen offline
			BeginOfflineLook(errorPanel);

			UpdateProgress();
		}

		[DllImport("user32.dll")]
		private static extern int ShowWindow(IntPtr hWnd, uint msg);

		private const uint SwRestore = 0x09;

		public void ShowAndActivate()
		{
			if (!IsDisposed)
			{
				Show();
				if (WindowState == FormWindowState.Minimized)
				{
					ShowWindow(Handle, SwRestore);
				}
				Activate();

				_settings.WindowVisible = Visible;
				_settings.Save(_logger);
			}
		}

		public bool CanPerformUpdate()
		{
			if (ContainsFocus || Form.ActiveForm == this || !CanFocus)
			{
				return false;
			}

			for (int tabIdx = 0; tabIdx < TabControl.GetTabCount(); tabIdx++)
			{
				IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(tabIdx)!;
				if (tabPanel.IsBusy())
				{
					return false;
				}
			}

			return true;
		}

		public bool CanSyncNow()
		{
			return _currentTabPanel != null && _currentTabPanel.CanSyncNow();
		}

		public bool CanLaunchEditor()
		{
			return _currentTabPanel != null && _currentTabPanel.CanLaunchEditor();
		}

		public void SyncLatestChange()
		{
			_currentTabPanel?.SyncLatestChange();
		}

		public void LaunchEditor()
		{
			_currentTabPanel?.LaunchEditor();
		}

		public void ForceClose()
		{
			_allowClose = true;
			Close();
		}

		private void MainWindow_Activated(object sender, EventArgs e)
		{
			_currentTabPanel?.Activate();
		}

		private void MainWindow_Deactivate(object sender, EventArgs e)
		{
			_currentTabPanel?.Deactivate();
		}

		public void SetupScheduledSync()
		{
			StopScheduleTimer();

			List<UserSelectedProjectSettings> openProjects = new List<UserSelectedProjectSettings>();
			for (int tabIdx = 0; tabIdx < TabControl.GetTabCount(); tabIdx++)
			{
				IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(tabIdx);
				openProjects.Add(tabPanel.SelectedProject);
			}

			Dictionary<UserSelectedProjectSettings, List<LatestChangeType>> projectToLatestChangeTypes = new Dictionary<UserSelectedProjectSettings, List<LatestChangeType>>();
			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				WorkspaceControl? workspace = TabControl.GetTabData(idx) as WorkspaceControl;
				if (workspace != null)
				{
					projectToLatestChangeTypes.Add(workspace.SelectedProject, workspace.GetCustomLatestChangeTypes());
				}
			}

			using ScheduleWindow schedule = new ScheduleWindow(_settings.ScheduleEnabled, _settings.ScheduleTime, _settings.ScheduleAnyOpenProject, _settings.ScheduleProjects, openProjects, projectToLatestChangeTypes);
			if (schedule.ShowDialog() == System.Windows.Forms.DialogResult.OK)
			{
				schedule.CopySettings(_settings);
				_settings.Save(_logger);
			}

			StartScheduleTimer();
		}

		private void StartScheduleTimer()
		{
			StopScheduleTimer();

			if (_settings.ScheduleEnabled)
			{
				DateTime currentTime = DateTime.Now;
				Random rnd = new Random();

				// add or subtract from the schedule time to distribute scheduled syncs over a little bit more time
				// this avoids everyone hitting the p4 server at exactly the same time.
				const int FudgeMinutes = 10;
				TimeSpan fudgeTime = TimeSpan.FromMinutes(rnd.Next(FudgeMinutes * -100, FudgeMinutes * 100) / 100.0);
				DateTime nextScheduleTime = new DateTime(currentTime.Year, currentTime.Month, currentTime.Day, _settings.ScheduleTime.Hours, _settings.ScheduleTime.Minutes, _settings.ScheduleTime.Seconds);
				nextScheduleTime += fudgeTime;

				if (nextScheduleTime < currentTime)
				{
					nextScheduleTime = nextScheduleTime.AddDays(1.0);
				}

				TimeSpan intervalToFirstTick = nextScheduleTime - currentTime;
				_scheduleTimer = new System.Threading.Timer(x => _mainThreadSynchronizationContext.Post((o) =>
				{
					if (!IsDisposed)
					{
						ScheduleTimerElapsed();
					}
				}, null), null, intervalToFirstTick, TimeSpan.FromDays(1));

				_logger.LogInformation("Schedule: Started ScheduleTimer for {Time} ({Time} remaining)", nextScheduleTime, intervalToFirstTick);
			}
		}

		private void CheckLauncherVersionTimer_Tick(object sender, EventArgs e)
		{
			if (!CanPerformUpdate())
			{
				return;
			}

			CheckLauncherVersionTimer.Enabled = false;

			FileReference executableFile = new FileReference(Assembly.GetExecutingAssembly()!.Location);
			FileReference installerFile = FileReference.Combine(executableFile.Directory, "UnrealGameSync.msi");
			if (!FileReference.Exists(installerFile))
			{
				return;
			}

			DateTime now = DateTime.UtcNow;
			if (now.Ticks < _settings.NextLauncherVersionCheck)
			{
				return;
			}

			int version = GetLauncherVersion();
			if (version >= s_minLauncherVersion)
			{
				return;
			}

			using (LauncherUpdateWindow update = new LauncherUpdateWindow())
			{
				if (update.ShowDialog(this) == DialogResult.Ignore)
				{
					_settings.NextLauncherVersionCheck = (now + TimeSpan.FromDays(1.0)).Ticks;
					_settings.Save(_logger);

					CheckLauncherVersionTimer.Enabled = true;
					return;
				}
			}

			using (Process childProcess = new Process())
			{
				childProcess.StartInfo.FileName = installerFile.FullName;
				childProcess.StartInfo.UseShellExecute = true;
				childProcess.Start();
			}

			ForceClose();
		}

		static int GetLauncherVersion()
		{
			try
			{
				DirectoryReference? programFiles = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.ProgramFilesX86);
				if (programFiles == null)
				{
					return 0;
				}

				FileReference launcherFile = FileReference.Combine(programFiles, "UnrealGameSync", "UnrealGameSyncLauncher.exe");
				if (!FileReference.Exists(launcherFile))
				{
					return 0;
				}

				FileVersionInfo versionInfo = FileVersionInfo.GetVersionInfo(launcherFile.FullName);
				return MakeLauncherVersion(versionInfo.FileMajorPart, versionInfo.FileMinorPart);
			}
			catch (Exception ex)
			{
				Program.CaptureException(ex);
				return 0;
			}
		}

		static int MakeLauncherVersion(int major, int minor) => (major << 16) + minor;

		private void StopScheduleTimer()
		{
			if (_scheduleTimer != null)
			{
				_scheduleTimer.Dispose();
				_scheduleTimer = null;
				_logger.LogInformation("Schedule: Stopped ScheduleTimer");
			}
			StopScheduleSettledTimer();
		}

		private void ScheduleTimerElapsed()
		{
			_logger.LogInformation("Schedule: Timer Elapsed");

			// Try to open any missing tabs. 
			int numInitialTabs = TabControl.GetTabCount();
			foreach (UserSelectedProjectSettings scheduledProject in _settings.ScheduleProjects)
			{
				_logger.LogInformation("Schedule: Attempting to open {Project}", scheduledProject);
				TryOpenProject(scheduledProject, -1, OpenProjectOptions.Quiet);
			}

			// If we did open something, leave it for a while to populate with data before trying to start the sync.
			if (TabControl.GetTabCount() > numInitialTabs)
			{
				StartScheduleSettledTimer();
			}
			else
			{
				ScheduleSettledTimerElapsed();
			}
		}

		private void StartScheduleSettledTimer()
		{
			StopScheduleSettledTimer();
			_scheduleSettledTimer = new System.Threading.Timer(x => _mainThreadSynchronizationContext.Post((o) =>
			{
				if (!IsDisposed)
				{
					ScheduleSettledTimerElapsed();
				}
			}, null), null, TimeSpan.FromSeconds(20.0), TimeSpan.FromMilliseconds(-1.0));
			_logger.LogInformation("Schedule: Started ScheduleSettledTimer");
		}

		private void StopScheduleSettledTimer()
		{
			if (_scheduleSettledTimer != null)
			{
				_scheduleSettledTimer.Dispose();
				_scheduleSettledTimer = null;

				_logger.LogInformation("Schedule: Stopped ScheduleSettledTimer");
			}
		}

		private void ScheduleSettledTimerElapsed()
		{
			_logger.LogInformation("Schedule: Starting Sync");
			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				WorkspaceControl? workspace = TabControl.GetTabData(idx) as WorkspaceControl;
				if (workspace != null)
				{
					_logger.LogInformation("Schedule: Considering {File}", workspace.SelectedFileName);
					if (_settings.ScheduleAnyOpenProject || _settings.ScheduleProjects.Any(x => x.LocalPath != null && x.LocalPath.Equals(workspace.SelectedProject.LocalPath, StringComparison.OrdinalIgnoreCase)))
					{
						_logger.LogInformation("Schedule: Starting Sync");
						workspace.ScheduleTimerElapsed();
					}
				}
			}
		}

		void TabControl_OnTabChanged(object? newTabData)
		{
			if (IsHandleCreated)
			{
				SendMessage(Handle, WmSetredraw, 0, 0);
			}

			SuspendLayout();

			if (_currentTabPanel != null)
			{
				_currentTabPanel.Deactivate();
				_currentTabPanel.Hide();
			}

			if (newTabData == null)
			{
				_currentTabPanel = null;
				_settings.LastProject = null;
				DefaultControl.Show();
			}
			else
			{
				_currentTabPanel = (IMainWindowTabPanel)newTabData;
				_settings.LastProject = _currentTabPanel.SelectedProject;
				DefaultControl.Hide();
			}

			_settings.Save(_logger);

			if (_currentTabPanel != null)
			{
				_currentTabPanel.Activate();
				_currentTabPanel.Show();
			}

			ResumeLayout();

			if (IsHandleCreated)
			{
				SendMessage(Handle, WmSetredraw, 1, 0);
			}

			Refresh();
		}

		public void RequestProjectChange(WorkspaceControl workspace, UserSelectedProjectSettings project, bool modal)
		{
			int tabIdx = TabControl.FindTabIndex(workspace);
			if (tabIdx != -1 && !workspace.IsBusy() && CanFocus)
			{
				if (modal)
				{
					TryOpenProject(project, tabIdx);
				}
				else
				{
					TryOpenProject(project, tabIdx, OpenProjectOptions.Quiet);
				}
			}
		}

		public void OpenNewProject()
		{
			OpenProjectInfo? openProjectInfo = OpenProjectWindow.ShowModal(this, null, _settings, _defaultPerforceSettings, _serviceProvider, _logger);
			if (openProjectInfo != null)
			{
				int newTabIdx = TryOpenProject(openProjectInfo, -1, OpenProjectOptions.None);
				if (newTabIdx != -1)
				{
					TabControl.SelectTab(newTabIdx);
					SaveTabSettings();
					UpdateRecentProjectsList(openProjectInfo.SelectedProject);
					ThemeManager?.ApplyThemeRecursively(this);
				}
			}
		}

		void UpdateRecentProjectsList(UserSelectedProjectSettings detectedProjectSettings)
		{
			_settings.RecentProjects.RemoveAll(x => x.LocalPath != null && x.LocalPath.Equals(detectedProjectSettings.LocalPath, StringComparison.OrdinalIgnoreCase));
			_settings.RecentProjects.Insert(0, detectedProjectSettings);

			const int MaxRecentProjects = 10;
			if (_settings.RecentProjects.Count > MaxRecentProjects)
			{
				_settings.RecentProjects.RemoveRange(MaxRecentProjects, _settings.RecentProjects.Count - MaxRecentProjects);
			}

			_settings.Save(_logger);
		}

		public void EditSelectedProject(int tabIdx)
		{
			object tabData = TabControl.GetTabData(tabIdx);
			if (tabData is WorkspaceControl workspace)
			{
				EditSelectedProject(tabIdx, workspace.SelectedProject);
			}
			else if (tabData is ErrorPanel error)
			{
				EditSelectedProject(tabIdx, error.SelectedProject);
			}
		}

		public void EditSelectedProject(WorkspaceControl workspace)
		{
			int tabIdx = TabControl.FindTabIndex(workspace);
			if (tabIdx != -1)
			{
				EditSelectedProject(tabIdx, workspace.SelectedProject);
			}
		}

		public void EditSelectedProject(ErrorPanel panel)
		{
			int tabIdx = TabControl.FindTabIndex(panel);
			if (tabIdx != -1)
			{
				EditSelectedProject(tabIdx, panel.SelectedProject);
			}
		}

		public void EditSelectedProject(int tabIdx, UserSelectedProjectSettings selectedProject)
		{
			OpenProjectInfo? openProjectInfo = OpenProjectWindow.ShowModal(this, selectedProject, _settings, _defaultPerforceSettings, _serviceProvider, _logger);
			if (openProjectInfo != null)
			{
				int newTabIdx = TryOpenProject(openProjectInfo, tabIdx, OpenProjectOptions.None);
				if (newTabIdx != -1)
				{
					TabControl.SelectTab(newTabIdx);
					SaveTabSettings();
					UpdateRecentProjectsList(openProjectInfo.SelectedProject);
				}
			}
		}

		int TryOpenProject(UserSelectedProjectSettings project, int replaceTabIdx, OpenProjectOptions options = OpenProjectOptions.None)
		{
			ILogger<OpenProjectInfo> projectLogger = _serviceProvider.GetRequiredService<ILogger<OpenProjectInfo>>();

			ModalTaskFlags taskFlags = ModalTaskFlags.None;
			if ((options & OpenProjectOptions.Quiet) != 0)
			{
				taskFlags |= ModalTaskFlags.Quiet;
			}

			PerforceSettings perforceSettings = Utility.OverridePerforceSettings(_defaultPerforceSettings, project.ServerAndPort, project.UserName);

			ModalTask<OpenProjectInfo>? settingsTask = PerforceModalTask.Execute(this, "Opening Project", "Opening project, please wait...", perforceSettings, (p, c) => OpenProjectWindow.DetectSettingsAsync(p, project, _settings, false, projectLogger, c), projectLogger, taskFlags);
			if (settingsTask == null || settingsTask.Failed)
			{
				if (settingsTask != null)
				{
					CreateErrorPanel(replaceTabIdx, project, settingsTask);
				}
				return -1;
			}

			return TryOpenProject(settingsTask.Result, replaceTabIdx, options);
		}

		int TryOpenProject(OpenProjectInfo openProjectInfo, int replaceTabIdx, OpenProjectOptions options)
		{
			_logger.LogInformation("Trying to open project {Project}", openProjectInfo.ProjectInfo.ClientFileName);

			// Check that none of the other tabs already have it open
			for (int tabIdx = 0; tabIdx < TabControl.GetTabCount(); tabIdx++)
			{
				if (replaceTabIdx != tabIdx)
				{
					WorkspaceControl? workspace = TabControl.GetTabData(tabIdx) as WorkspaceControl;
					if (workspace != null)
					{
						if (workspace.SelectedFileName == openProjectInfo.ProjectInfo.LocalFileName)
						{
							_logger.LogInformation("  Already open in tab {TabIdx}", tabIdx);
							if ((options & OpenProjectOptions.Quiet) == 0)
							{
								TabControl.SelectTab(tabIdx);
							}
							return tabIdx;
						}
						else if (openProjectInfo.ProjectInfo.LocalFileName.IsUnderDirectory(workspace.BranchDirectoryName))
						{
							if ((options & OpenProjectOptions.Quiet) == 0 && MessageBox.Show($"{workspace.SelectedFileName.GetFileNameWithoutExtension()} is already open under {workspace.BranchDirectoryName}.\n\nWould you like to close it?", "Branch already open", MessageBoxButtons.YesNo) == System.Windows.Forms.DialogResult.Yes)
							{
								_logger.LogInformation("  Another project already open in this workspace, tab {TabIdx}. Replacing.", tabIdx);
								TabControl.RemoveTab(tabIdx);
							}
							else
							{
								_logger.LogInformation("  Another project already open in this workspace, tab {TabIdx}. Aborting.", tabIdx);
								return -1;
							}
						}
					}
				}
			}

			// Hide the default control if it's visible
			DefaultControl.Hide();

			// Remove the current tab. We need to ensure the workspace has been shut down before creating a new one with the same log files, etc...
			if (replaceTabIdx != -1)
			{
				WorkspaceControl? oldWorkspace = TabControl.GetTabData(replaceTabIdx) as WorkspaceControl;
				if (oldWorkspace != null)
				{
					oldWorkspace.Hide();
					TabControl.SetTabData(replaceTabIdx, new ErrorPanel(openProjectInfo.SelectedProject));
					oldWorkspace.Dispose();
				}
			}

			// Now that we have the project settings, we can construct the tab
			WorkspaceControl newWorkspace = new WorkspaceControl(this, _dataFolder, _apiUrl, openProjectInfo, _serviceProvider, _settings);

			newWorkspace.Parent = TabPanel;
			newWorkspace.Dock = DockStyle.Fill;
			newWorkspace.Hide();

			// Add the tab
			string newTabName = GetTabName(newWorkspace, out string? newTabToolTip);
			Color? tintColor = GetTabTintColor(newWorkspace);

			if (replaceTabIdx == -1)
			{
				int newTabIdx = TabControl.InsertTab(-1, newTabName, newWorkspace, tintColor, newTabToolTip);
				ThemeManager?.ApplyThemeRecursively(newWorkspace);
				_logger.LogInformation("  Inserted tab {TabIdx}", newTabIdx);
				return newTabIdx;
			}
			else
			{
				_logger.LogInformation("  Replacing tab {TabIdx}", replaceTabIdx);
				TabControl.InsertTab(replaceTabIdx + 1, newTabName, newWorkspace, tintColor, newTabToolTip);
				ThemeManager?.ApplyThemeRecursively(newWorkspace);
				TabControl.RemoveTab(replaceTabIdx);
				return replaceTabIdx;
			}
		}

		public void StreamChanged(WorkspaceControl workspace)
		{
			_mainThreadSynchronizationContext.Post((o) =>
			{
				if (!IsDisposed)
				{
					StreamChangedCallback(workspace);
				}
			}, null);
		}

		public void StreamChangedCallback(WorkspaceControl workspace)
		{
			if (_changingWorkspacesRefCount == 0)
			{
				_changingWorkspacesRefCount++;

				for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
				{
					if (TabControl.GetTabData(idx) == workspace)
					{
						UserSelectedProjectSettings project = workspace.SelectedProject;
						if (TryOpenProject(project, idx) == -1)
						{
							TabControl.RemoveTab(idx);
						}
						break;
					}
				}

				_changingWorkspacesRefCount--;
			}
		}

		void SaveTabSettings()
		{
			_settings.OpenProjects.Clear();
			for (int tabIdx = 0; tabIdx < TabControl.GetTabCount(); tabIdx++)
			{
				IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(tabIdx)!;
				_settings.OpenProjects.Add(tabPanel.SelectedProject);
			}
			_settings.Save(_logger);
		}

		void TabControl_OnNewTabClick(Point location, MouseButtons buttons)
		{
			if (buttons == MouseButtons.Left)
			{
				OpenNewProject();
			}
		}

		/// <summary>
		/// Gets the name of a workspace's tab, as the tab label setting selects.
		/// </summary>
		/// <param name="workspace">The workspace the tab shows.</param>
		/// <param name="toolTip">The full name when the returned name is shortened, otherwise null.</param>
		/// <returns>The tab name, or the workspace's client name when the setting gives an empty one.</returns>
		string GetTabName(WorkspaceControl workspace, out string? toolTip)
		{
			toolTip = null;
			string tabName = "";
			switch (_settings.TabLabels)
			{
				case TabLabels.Stream:
					tabName = workspace.StreamName ?? tabName;
					break;
				case TabLabels.ProjectFile:
					tabName = workspace.SelectedFileName.FullName;
					break;
				case TabLabels.WorkspaceName:
					tabName = workspace.ClientName;
					break;
				case TabLabels.WorkspaceRoot:
					tabName = workspace.BranchDirectoryName.FullName;
					break;
				case TabLabels.Custom:
					string? customName = workspace.WorkspaceSettings?.CustomTabName;
					if (!String.IsNullOrEmpty(customName))
					{
						customName = TabNamePlaceholders.Expand(customName, workspace.StreamName, workspace.ClientName, workspace.BranchDirectoryName.FullName, workspace.SelectedFileName.FullName).Trim();
					}
					if (!String.IsNullOrEmpty(customName))
					{
						tabName = TabNameLabel.Shorten(customName, out toolTip);
					}
					else
					{
						tabName = workspace.StreamName ?? workspace.ClientName;
					}
					break;
				default:
					break;
			}

			// if this failes, return something sensible to avoid blank tabs
			if (String.IsNullOrEmpty(tabName))
			{
				_logger.LogInformation("No TabName for {ClientName} for setting {TabSetting}. Defaulting to client name", workspace.ClientName, _settings.TabLabels.ToString());
				tabName = workspace.ClientName;
			}

			return tabName;
		}

		string GetErrorTabName(UserSelectedProjectSettings project)
		{
			return String.Format("Error: {0}", GetTabName(project));
		}

		/// <summary>
		/// Gets the tab name for a project which failed to open. There's no Perforce connection at this point, so the
		/// tab labels setting is resolved from the selected project paths and whatever state UGS has cached in the
		/// workspace, falling back to the project file name if it can't be determined.
		/// </summary>
		string GetTabName(UserSelectedProjectSettings project)
		{
			CachedWorkspaceInfo? workspaceInfo = GetCachedWorkspaceInfo(project);

			string? tabName = null;
			switch (_settings.TabLabels)
			{
				case TabLabels.Stream:
					tabName = workspaceInfo?.StreamName;
					break;
				case TabLabels.ProjectFile:
					tabName = project.LocalPath ?? project.ClientPath;
					break;
				case TabLabels.WorkspaceName:
					if (project.ClientPath == null || !PerforceUtils.TryGetClientName(project.ClientPath, out tabName))
					{
						tabName = workspaceInfo?.ClientName;
					}
					break;
				case TabLabels.WorkspaceRoot:
					tabName = workspaceInfo?.RootDir;
					break;
				default:
					break;
			}

			if (String.IsNullOrEmpty(tabName))
			{
				if (workspaceInfo != null)
				{
					_logger.LogInformation("No TabName for {Project} for setting {TabSetting}. Defaulting to project file name", project.ToString(), _settings.TabLabels.ToString());
				}

				tabName = GetProjectFileName(project);
			}

			return tabName;
		}

		static string GetProjectFileName(UserSelectedProjectSettings project)
		{
			if (project.Type == UserSelectedProjectType.Client && project.ClientPath != null)
			{
				return project.ClientPath.Substring(project.ClientPath.LastIndexOf('/') + 1);
			}
			if (project.Type == UserSelectedProjectType.Local && project.LocalPath != null)
			{
				return project.LocalPath.Substring(project.LocalPath.LastIndexOfAny(new char[] { '/', '\\' }) + 1);
			}
			return "Unknown";
		}

		/// <summary>
		/// The parts of a workspace's cached settings and state which can be used to label a tab.
		/// </summary>
		sealed class CachedWorkspaceInfo
		{
			public static CachedWorkspaceInfo Empty { get; } = new CachedWorkspaceInfo(null, null, null);

			public string? StreamName { get; }
			public string? ClientName { get; }
			public string? RootDir { get; }

			public CachedWorkspaceInfo(string? streamName, string? clientName, string? rootDir)
			{
				StreamName = streamName;
				ClientName = clientName;
				RootDir = rootDir;
			}
		}

		/// <summary>
		/// Gets the workspace info cached for a project, or null if it hasn't been read yet.
		/// </summary>
		CachedWorkspaceInfo? GetCachedWorkspaceInfo(UserSelectedProjectSettings project)
		{
			if (project.LocalPath == null)
			{
				return CachedWorkspaceInfo.Empty;
			}

			CachedWorkspaceInfo? workspaceInfo;
			_errorTabWorkspaceInfo.TryGetValue(project.LocalPath, out workspaceInfo);

			return workspaceInfo;
		}

		/// <summary>
		/// Starts reading the workspace info for a project which failed to open, updating its error tabs once the
		/// read completes. Does nothing if it has already been read, or is already being read.
		/// </summary>
		void BeginReadCachedWorkspaceInfo(UserSelectedProjectSettings project)
		{
			string? localPath = project.LocalPath;
			if (localPath == null || _errorTabWorkspaceInfo.ContainsKey(localPath))
			{
				return;
			}

			_errorTabWorkspaceInfo[localPath] = null;

			_ = Task.Run(() =>
			{
				CachedWorkspaceInfo workspaceInfo = ReadCachedWorkspaceInfo(project);
				_mainThreadSynchronizationContext.Post((o) =>
				{
					if (!IsDisposed)
					{
						SetCachedWorkspaceInfo(localPath, workspaceInfo);
					}
				}, null);
			});
		}

		void SetCachedWorkspaceInfo(string localPath, CachedWorkspaceInfo workspaceInfo)
		{
			_errorTabWorkspaceInfo[localPath] = workspaceInfo;

			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				if (TabControl.GetTabData(idx) is ErrorPanel error && String.Equals(error.SelectedProject.LocalPath, localPath, StringComparison.OrdinalIgnoreCase))
				{
					TabControl.SetTabName(idx, GetErrorTabName(error.SelectedProject));
				}
			}
		}

		/// <summary>
		/// Reads the settings and state that UGS has cached for the workspace containing the given project.
		/// </summary>
		static CachedWorkspaceInfo ReadCachedWorkspaceInfo(UserSelectedProjectSettings project)
		{
			UserWorkspaceSettings? settings = TryLoadCachedWorkspaceSettings(project);
			if (settings == null)
			{
				return CachedWorkspaceInfo.Empty;
			}

			WorkspaceState? state;
			WorkspaceState.TryLoad(settings.RootDir, out state);

			return new CachedWorkspaceInfo(state?.StreamName, settings.ClientName, settings.RootDir.FullName);
		}

		/// <summary>
		/// Finds the settings that UGS has cached for the workspace containing the given project, by searching for a
		/// config directory in the project's parent directories.
		/// </summary>
		static UserWorkspaceSettings? TryLoadCachedWorkspaceSettings(UserSelectedProjectSettings project)
		{
			DirectoryReference? projectDir = null;
			try
			{
				projectDir = (project.LocalPath == null) ? null : new FileReference(project.LocalPath).Directory;
			}
			catch
			{
				// Guard against paths which aren't valid anymore
			}

			for (DirectoryReference? dir = projectDir; dir != null; dir = dir.ParentDirectory)
			{
				try
				{
					UserWorkspaceSettings? settings;
					if (UserWorkspaceSettings.TryLoad(dir, out settings))
					{
						return IsWorkspaceForProject(settings, project) ? settings : null;
					}
				}
				catch
				{
					// Guard against directories we can't access, eg. /Users/.ugs
				}
			}
			return null;
		}

		/// <summary>
		/// Checks that the settings found by searching a project's parent directories describe the workspace
		/// that project belongs to. The search has no natural stopping point short of the filesystem root, so a
		/// project which is no longer on disk can otherwise match an unrelated workspace that happens to be rooted in
		/// one of its ancestor directories, and be labelled with that workspace's stream, client or root.
		/// </summary>
		static bool IsWorkspaceForProject(UserWorkspaceSettings settings, UserSelectedProjectSettings project)
		{
			if (project.ClientPath != null)
			{
				return project.ClientPath.StartsWith($"//{settings.ClientName}{settings.BranchPath}/", FileReference.Comparison);
			}

			return project.LocalPath != null
				&& FileReference.Combine(settings.RootDir, settings.ProjectPath.TrimStart('/')) == new FileReference(project.LocalPath);
		}

		public void SetTabNames(TabLabels newTabNames)
		{
			if (_settings.TabLabels != newTabNames)
			{
				_settings.TabLabels = newTabNames;
				_settings.Save(_logger);

				for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
				{
					object tabData = TabControl.GetTabData(idx);
					if (tabData is WorkspaceControl workspace)
					{
						string tabName = GetTabName(workspace, out string? toolTip);
						TabControl.SetTabName(idx, tabName, toolTip);
					}
					else if (tabData is ErrorPanel error)
					{
						TabControl.SetTabName(idx, GetErrorTabName(error.SelectedProject));
					}
				}

				UpdateTintColors();
			}
		}

		private void TabMenu_OpenProject_Click(object sender, EventArgs e)
		{
			EditSelectedProject(_tabMenuTabIdx);
		}

		private void TabMenu_OpenRecentProject_Click(UserSelectedProjectSettings recentProject, int tabIdx)
		{
			TryOpenProject(recentProject, tabIdx);
			SaveTabSettings();
		}

		private void TabMenu_TabNames_Stream_Click(object sender, EventArgs e)
		{
			SetTabNames(TabLabels.Stream);
		}

		private void TabMenu_TabNames_WorkspaceName_Click(object sender, EventArgs e)
		{
			SetTabNames(TabLabels.WorkspaceName);
		}

		private void TabMenu_TabNames_WorkspaceRoot_Click(object sender, EventArgs e)
		{
			SetTabNames(TabLabels.WorkspaceRoot);
		}

		private void TabMenu_TabNames_ProjectFile_Click(object sender, EventArgs e)
		{
			SetTabNames(TabLabels.ProjectFile);
		}

		private void TabMenu_TabNames_Custom_Click(object sender, EventArgs e)
		{
			if (_tabMenuTabIdx < 0 || _tabMenuTabIdx >= TabControl.GetTabCount())
			{
				return;
			}

			WorkspaceControl? workspace = TabControl.GetTabData(_tabMenuTabIdx) as WorkspaceControl;
			if (workspace == null)
			{
				return;
			}

			UserWorkspaceSettings workspaceSettings = workspace.WorkspaceSettings;
			// The fallback GetTabName() uses for an unnamed tab. Passed separately from the stored name so the
			// dialog can show it as a placeholder without treating it as something the user chose.
			string automaticName = workspace.StreamName ?? workspace.ClientName;
			Color? currentColor = UserWorkspaceSettings.ParseCustomTabColor(workspaceSettings.CustomTabColor);

			using (CustomTabWindow dialog = new CustomTabWindow(workspaceSettings.CustomTabName, automaticName, currentColor))
			{
				if (dialog.ShowDialog(this) == DialogResult.OK)
				{
					workspaceSettings.CustomTabName = dialog.CustomName;
					workspaceSettings.CustomTabColor = UserWorkspaceSettings.FormatCustomTabColor(dialog.TabColor);
					workspaceSettings.Save(_logger);

					SetTabNames(TabLabels.Custom);

					int tabIdx = TabControl.FindTabIndex(workspace);
					if (tabIdx != -1)
					{
						string tabName = GetTabName(workspace, out string? toolTip);
						TabControl.SetTabName(tabIdx, tabName, toolTip);
						// Not dialog.TabColor: resetting the colour leaves that null, which would strip the tab of
						// the workspace tint it would otherwise have rather than falling back to it.
						TabControl.SetTint(tabIdx, GetTabTintColor(workspace));
					}
				}
			}
		}

		/// <summary>
		/// The tint for a tab: the panel's own color, overridden by the user's custom color while custom
		/// tab labels are active.
		/// </summary>
		private Color? GetTabTintColor(IMainWindowTabPanel tabPanel)
		{
			if (_settings.TabLabels == TabLabels.Custom && tabPanel is WorkspaceControl workspace)
			{
				Color? customColor = UserWorkspaceSettings.ParseCustomTabColor(workspace.WorkspaceSettings?.CustomTabColor);
				if (customColor.HasValue)
				{
					return customColor;
				}
			}
			return tabPanel.TintColor;
		}

		private void TabMenu_RecentProjects_ClearList_Click(object sender, EventArgs e)
		{
			_settings.RecentProjects.Clear();
			_settings.Save(_logger);
		}

		private void TabMenu_Closed(object sender, ToolStripDropDownClosedEventArgs e)
		{
			TabControl.UnlockHover();
		}

		private void RecentMenu_ClearList_Click(object sender, EventArgs e)
		{
			_settings.RecentProjects.Clear();
			_settings.Save(_logger);
		}

		public void UpdateProgress()
		{
			TaskbarState state = TaskbarState.NoProgress;
			float progress = -1.0f;

			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(idx)!;

				Tuple<TaskbarState, float> desiredTaskbarState = tabPanel.DesiredTaskbarState;
				if (desiredTaskbarState.Item1 == TaskbarState.Error)
				{
					state = TaskbarState.Error;
					TabControl.SetHighlight(idx, Tuple.Create(Theme.ErrorColor, 1.0f));
				}
				else if (desiredTaskbarState.Item1 == TaskbarState.Paused && state != TaskbarState.Error)
				{
					state = TaskbarState.Paused;
					TabControl.SetHighlight(idx, Tuple.Create(Theme.WarningColor, 1.0f));
				}
				else if (desiredTaskbarState.Item1 == TaskbarState.Normal && state != TaskbarState.Error && state != TaskbarState.Paused)
				{
					state = TaskbarState.Normal;
					progress = Math.Max(progress, desiredTaskbarState.Item2);
					TabControl.SetHighlight(idx, Tuple.Create(Theme.SuccessColor, desiredTaskbarState.Item2));
				}
				else
				{
					TabControl.SetHighlight(idx, null);
				}
			}

			if (IsHandleCreated)
			{
				if (state == TaskbarState.Normal)
				{
					Taskbar.SetState(Handle, TaskbarState.Normal);
					Taskbar.SetProgress(Handle, (ulong)(progress * 1000.0f), 1000);
				}
				else
				{
					Taskbar.SetState(Handle, state);
				}
			}
		}

		public void UpdateSyncFilterFiles()
		{
			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				(TabControl.GetTabData(idx) as WorkspaceControl)?.UpdateSyncFilterFile();
			}
		}

		public void UpdateTintColors()
		{
			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(idx)!;
				TabControl.SetTint(idx, GetTabTintColor(tabPanel));
			}
		}

		public void UpdateTabState()
		{
			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(idx)!;
				TabControl.SetTabState(idx, tabPanel.TabState);
			}
		}

		public void ModifyApplicationSettings()
		{
			ApplicationSettingsWindow.Result result = ApplicationSettingsWindow.ShowModal(this, _defaultPerforceSettings, _originalExecutableFileName, _settings, ToolUpdateMonitor, _serviceProvider.GetRequiredService<ILogger<ApplicationSettingsWindow>>());
			if (result == ApplicationSettingsWindow.Result.Restart)
			{
				_updateMonitor.TriggerUpdate(UpdateType.UserInitiated, false);
			}
			else if (result == ApplicationSettingsWindow.Result.RestartAndConfigureUpdate)
			{
				_updateMonitor.TriggerUpdate(UpdateType.UserInitiated, true);
			}
			else if (result == ApplicationSettingsWindow.Result.Quit)
			{
				ForceClose();
			}

			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				IMainWindowTabPanel tabPanel = (IMainWindowTabPanel)TabControl.GetTabData(idx)!;
				tabPanel.UpdateSettings();
			}
		}

		private bool IsValidWindowBounds(Rectangle windowBounds)
		{
			// Saved bounds are raw physical pixels; per-monitor DPI rescaling on restore can compound them
			// across sessions into a window far larger than any monitor. Reject anything that could not
			// fit on the current desktop.
			Rectangle virtualScreen = SystemInformation.VirtualScreen;
			return windowBounds.Width >= MinimumSize.Width && windowBounds.Height >= MinimumSize.Height
				&& windowBounds.Width <= virtualScreen.Width && windowBounds.Height <= virtualScreen.Height;
		}

		private void MainWindow_Load(object sender, EventArgs e)
		{
			if (_settings.WindowBounds != null)
			{
				Rectangle windowBounds = _settings.WindowBounds.Value;
				if (IsValidWindowBounds(windowBounds))
				{
					foreach (Screen screen in Screen.AllScreens)
					{
						if (windowBounds.IntersectsWith(screen.Bounds))
						{
							Location = windowBounds.Location;
							Size = windowBounds.Size;
							break;
						}
					}
				}
			}

			FormWindowState newWindowState;
			if (Enum.TryParse(_settings.WindowState, true, out newWindowState))
			{
				WindowState = newWindowState;
			}

			ClampToWorkingArea();
		}

		protected override void OnDpiChanged(DpiChangedEventArgs e)
		{
			base.OnDpiChanged(e);
			ClampToWorkingArea();
		}

		private void ClampToWorkingArea()
		{
			if (WindowState != FormWindowState.Normal)
			{
				return;
			}

			// Screen.FromControl() picks a single "best" screen even while straddling two monitors, which
			// would make the clamp below fight a drag in progress. Leave straddling windows alone; the next
			// settle onto one screen, DPI change, or restart will reconcile them.
			if (Screen.AllScreens.Count(screen => screen.Bounds.IntersectsWith(Bounds)) > 1)
			{
				return;
			}

			// Incremental DPI rescaling drifts MinimumSize upwards until it blocks resizing, and can inflate
			// the window beyond the monitor. Recompute the minimum size from the design-time value for the
			// current DPI, and keep it and the window size bounded by the monitor's working area.
			Rectangle workingArea = Screen.FromControl(this).WorkingArea;
			Size minimumSize = new Size(
				Math.Min(s_designMinimumSize.Width * DeviceDpi / 96, workingArea.Width),
				Math.Min(s_designMinimumSize.Height * DeviceDpi / 96, workingArea.Height));
			if (MinimumSize != minimumSize)
			{
				MinimumSize = minimumSize;
			}
			if (Width > workingArea.Width || Height > workingArea.Height)
			{
				Size = new Size(Math.Min(Width, workingArea.Width), Math.Min(Height, workingArea.Height));
			}
			if (!Bounds.IntersectsWith(workingArea))
			{
				Location = new Point(
					Math.Max(workingArea.Left, Math.Min(Left, workingArea.Right - Width)),
					Math.Max(workingArea.Top, Math.Min(Top, workingArea.Bottom - Height)));
			}
		}

		bool ShowNotificationForIssue(IssueData issue)
		{
			return issue.Projects.Any(x => ShowNotificationsForProject(x));
		}

		bool ShowNotificationsForProject(string project)
		{
			return String.IsNullOrEmpty(project) || _settings.NotifyProjects.Count == 0 || _settings.NotifyProjects.Any(x => x.Equals(project, StringComparison.OrdinalIgnoreCase));
		}

		public void UpdateAlertWindows()
		{
			if (!DeploymentSettings.Instance.EnableAlerts)
			{
				return;
			}

			HashSet<IssueData> allIssues = new HashSet<IssueData>();
			foreach (IssueMonitor issueMonitor in _workspaceIssueMonitors.Select(x => x._issueMonitor))
			{
				List<IssueData> issues = issueMonitor.GetIssues();
				foreach (IssueData issue in issues)
				{
					IssueAlertReason reason = 0;
					if (issue.FixChange == 0 && !issue.ResolvedAt.HasValue)
					{
						if (issue.Owner == null)
						{
							if (issue.Notify)
							{
								reason |= IssueAlertReason.Normal;
							}
							if (ShowNotificationForIssue(issue) && _settings.NotifyUnassignedMinutes >= 0 && issue.RetrievedAt - issue.CreatedAt >= TimeSpan.FromMinutes(_settings.NotifyUnassignedMinutes))
							{
								reason |= IssueAlertReason.UnassignedTimer;
							}
						}
						else if (!issue.AcknowledgedAt.HasValue)
						{
							if (String.Equals(issue.Owner, issueMonitor.UserName, StringComparison.OrdinalIgnoreCase))
							{
								reason |= IssueAlertReason.Owner;
							}
							else if (ShowNotificationForIssue(issue) && _settings.NotifyUnacknowledgedMinutes >= 0 && issue.RetrievedAt - issue.CreatedAt >= TimeSpan.FromMinutes(_settings.NotifyUnacknowledgedMinutes))
							{
								reason |= IssueAlertReason.UnacknowledgedTimer;
							}
						}
						if (ShowNotificationForIssue(issue) && _settings.NotifyUnresolvedMinutes >= 0 && issue.RetrievedAt - issue.CreatedAt >= TimeSpan.FromMinutes(_settings.NotifyUnresolvedMinutes))
						{
							reason |= IssueAlertReason.UnresolvedTimer;
						}

						IssueAlertReason prevReason;
						if (issueMonitor.IssueIdToAlertReason.TryGetValue(issue.Id, out prevReason))
						{
							reason &= ~prevReason;
						}
					}

					IssueAlertWindow? alertWindow = _alertWindows.FirstOrDefault(x => x.IssueMonitor == issueMonitor && x.Issue.Id == issue.Id);
					if (alertWindow == null)
					{
						if (reason != 0)
						{
							ShowAlertWindow(issueMonitor, issue, reason);
						}
					}
					else
					{
						if (reason != 0)
						{
							alertWindow.SetIssue(issue, reason);
						}
						else
						{
							CloseAlertWindow(alertWindow);
						}
					}
				}
				allIssues.UnionWith(issues);
			}

			// Close any alert windows which don't have an active issues
			for (int idx = 0; idx < _alertWindows.Count; idx++)
			{
				IssueAlertWindow alertWindow = _alertWindows[idx];
				if (!allIssues.Contains(alertWindow.Issue))
				{
					alertWindow.IssueMonitor.IssueIdToAlertReason.Remove(alertWindow.Issue.Id);
					CloseAlertWindow(alertWindow);
					idx--;
				}
			}
		}

		void IssueMonitor_OnUpdateAsync()
		{
			_mainThreadSynchronizationContext.Post((o) => IssueMonitor_OnUpdate(), null);
		}

		void IssueMonitor_OnUpdate()
		{
			UpdateAlertWindows();
		}

		void ShowAlertWindow(IssueMonitor issueMonitor, IssueData issue, IssueAlertReason reason)
		{
			IssueAlertWindow alert = new IssueAlertWindow(issueMonitor, issue, reason);
			alert.AcceptBtn.Click += (s, e) => AcceptIssue(alert);
			alert.DeclineBtn.Click += (s, e) => DeclineIssue(alert);
			alert.DetailsBtn.Click += (s, e) => ShowIssueDetails(alert);

			SetAlertWindowPositions();
			_alertWindows.Add(alert);
			SetAlertWindowPosition(_alertWindows.Count - 1);

			alert.Show(this);

			UpdateAlertPositionsTimer.Enabled = true;
		}

		void AcceptIssue(IssueAlertWindow alert)
		{
			IssueData issue = alert.Issue;

			IssueAlertReason reason;
			alert.IssueMonitor.IssueIdToAlertReason.TryGetValue(issue.Id, out reason);
			alert.IssueMonitor.IssueIdToAlertReason[issue.Id] = reason | alert.Reason;

			IssueUpdateData update = new IssueUpdateData();
			update.Id = issue.Id;
			update.Owner = alert.IssueMonitor.UserName;
			update.NominatedBy = null;
			update.Acknowledged = true;
			alert.IssueMonitor.PostUpdate(update);

			CloseAlertWindow(alert);
		}

		void DeclineIssue(IssueAlertWindow alert)
		{
			IssueData issue = alert.Issue;

			IssueAlertReason reason;
			alert.IssueMonitor.IssueIdToAlertReason.TryGetValue(issue.Id, out reason);
			alert.IssueMonitor.IssueIdToAlertReason[issue.Id] = reason | alert.Reason;

			CloseAlertWindow(alert);
		}

		void ShowIssueDetails(IssueAlertWindow alert)
		{
			for (int idx = 0; idx < TabControl.GetTabCount(); idx++)
			{
				WorkspaceControl? workspace = TabControl.GetTabData(idx) as WorkspaceControl;
				if (workspace != null && workspace.GetIssueMonitor() == alert.IssueMonitor)
				{
					workspace.ShowIssueDetails(alert.Issue);
					break;
				}
			}
		}

		void CloseAlertWindow(IssueAlertWindow alert)
		{
			alert.Close();
			alert.Dispose();

			_alertWindows.Remove(alert);

			for (int idx = 0; idx < _alertWindows.Count; idx++)
			{
				SetAlertWindowPosition(idx);
			}

			if (_alertWindows.Count == 0)
			{
				UpdateAlertPositionsTimer.Enabled = false;
			}
		}

		private void SetAlertWindowPosition(int idx)
		{
			_alertWindows[idx].Location = new Point(_primaryWorkArea.Right - 40 - _alertWindows[idx].Size.Width, _primaryWorkArea.Height - 40 - (idx + 1) * (_alertWindows[idx].Size.Height + 15));
		}

		private void SetAlertWindowPositions()
		{
			if (Screen.PrimaryScreen != null)
			{
				Rectangle newPrimaryWorkArea = Screen.PrimaryScreen.WorkingArea;
				if (newPrimaryWorkArea != _primaryWorkArea)
				{
					_primaryWorkArea = newPrimaryWorkArea;
					for (int idx = 0; idx < _alertWindows.Count; idx++)
					{
						SetAlertWindowPosition(idx);
					}
				}
			}
		}

		private void UpdateAlertPositionsTimer_Tick(object sender, EventArgs e)
		{
			SetAlertWindowPositions();
		}

		public IssueMonitor CreateIssueMonitor(string? apiUrl, string userName)
		{
			WorkspaceIssueMonitor? workspaceIssueMonitor = _workspaceIssueMonitors.FirstOrDefault(x => String.Equals(x._issueMonitor.ApiUrl, apiUrl, StringComparison.OrdinalIgnoreCase) && String.Equals(x._issueMonitor.UserName, userName, StringComparison.OrdinalIgnoreCase));
			if (workspaceIssueMonitor == null)
			{
				string serverId = apiUrl != null ? Regex.Replace(apiUrl, @"^.*://", "") : "noserver";
				serverId = Regex.Replace(serverId, "[^a-zA-Z.]", "+");

				FileReference logFileName = FileReference.Combine(_dataFolder, String.Format("IssueMonitor-{0}-{1}.log", serverId, userName));

				IssueMonitor issueMonitor = new IssueMonitor(apiUrl, userName, TimeSpan.FromSeconds(60.0), _serviceProvider);
				issueMonitor.OnIssuesChanged += IssueMonitor_OnUpdateAsync;

				workspaceIssueMonitor = new WorkspaceIssueMonitor(issueMonitor);
				_workspaceIssueMonitors.Add(workspaceIssueMonitor);
			}

			workspaceIssueMonitor._refCount++;

			if (workspaceIssueMonitor._refCount == 1 && _allowCreatingHandle)
			{
				workspaceIssueMonitor._issueMonitor.Start();
			}

			return workspaceIssueMonitor._issueMonitor;
		}

		public void ReleaseIssueMonitor(IssueMonitor issueMonitor)
		{
			int index = _workspaceIssueMonitors.FindIndex(x => x._issueMonitor == issueMonitor);
			if (index != -1)
			{
				WorkspaceIssueMonitor workspaceIssueMonitor = _workspaceIssueMonitors[index];
				workspaceIssueMonitor._refCount--;

				if (workspaceIssueMonitor._refCount == 0)
				{
					for (int idx = _alertWindows.Count - 1; idx >= 0; idx--)
					{
						IssueAlertWindow alertWindow = _alertWindows[idx];
						if (alertWindow.IssueMonitor == issueMonitor)
						{
							CloseAlertWindow(alertWindow);
						}
					}
					issueMonitor.OnIssuesChanged -= IssueMonitor_OnUpdateAsync;
					issueMonitor.Release();

					_workspaceIssueMonitors.RemoveAt(index);
				}
			}
		}
	}
}
