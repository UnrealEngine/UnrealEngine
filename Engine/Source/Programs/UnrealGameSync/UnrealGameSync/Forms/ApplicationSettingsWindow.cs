// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;

namespace UnrealGameSync
{
	partial class ApplicationSettingsWindow : ThemedForm
	{
		public enum Result
		{
			Cancel,
			Ok,
			Quit,
			Restart,
			RestartAndConfigureUpdate,
		}

		static class PerforceTestConnectionTask
		{
			public static async Task RunAsync(IPerforceConnection perforce, string depotPath, CancellationToken cancellationToken)
			{
				string checkFilePath = String.Format("{0}/Release/UnrealGameSync.exe", depotPath);

				List<FStatRecord> fileRecords = await perforce.FStatAsync(checkFilePath, cancellationToken).ToListAsync(cancellationToken);
				if (fileRecords.Count == 0)
				{
					throw new UserErrorException($"Unable to find {checkFilePath}");
				}
			}
		}

		readonly string _originalExecutableFileName;
		readonly UserSettings _settings;
		readonly ILogger _logger;

		readonly int _initialAutomationPortNumber;
		readonly ProtocolHandlerState _initialProtocolHandlerState;

		readonly ToolUpdateMonitor _toolUpdateMonitor;
		readonly Tuple<bool, string> _toolUpdateStatus;

		Result _result = Result.Ok;

		// All tools, including those hidden by the search filter
		readonly List<ToolItem> _toolItems = new List<ToolItem>();

		class ToolItem
		{
			public Guid Id => Definition.Id;

			public ToolInfo Definition { get; }
			public List<ToolItem> RequiresTools { get; } = new List<ToolItem>();

			public bool Enabled { get; set; }
			public int DependencyRefCount { get; set; }

			// Set when selecting the tool would need a new install of a tool that is now installed from Unreal Toolbox
			public ToolInfo? ToolboxBlocker { get; }

			public ToolItem(ToolInfo definition, bool enabled, ToolInfo? toolboxBlocker)
			{
				Definition = definition;
				Enabled = enabled;
				ToolboxBlocker = toolboxBlocker;
			}

			public CheckState GetCheckState()
			{
				if (Enabled)
				{
					return CheckState.Checked;
				}
				// A blocked tool is never installed, so it does not show as selected even when a selected tool depends on it
				else if (DependencyRefCount > 0 && ToolboxBlocker == null)
				{
					return CheckState.Indeterminate;
				}
				else
				{
					return CheckState.Unchecked;
				}
			}

			public override string ToString()
			{
				return Definition.Description;
			}

			public bool MatchesFilter(string filter)
			{
				return Definition.Name.Contains(filter, StringComparison.OrdinalIgnoreCase) || Definition.Description.Contains(filter, StringComparison.OrdinalIgnoreCase);
			}
		}

		private ApplicationSettingsWindow(IPerforceSettings defaultPerforceSettings, string originalExecutableFileName, UserSettings settings, ToolUpdateMonitor toolUpdateMonitor, ILogger<ApplicationSettingsWindow> logger)
		{
			InitializeComponent();
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));

			_originalExecutableFileName = originalExecutableFileName;
			_settings = settings;
			_toolUpdateMonitor = toolUpdateMonitor;
			_toolUpdateStatus = toolUpdateMonitor.LastStatus;
			_logger = logger;

			LauncherSettings launcherSettings = new LauncherSettings();
			launcherSettings.Read();

			_initialAutomationPortNumber = AutomationServer.GetPortNumber();
			_initialProtocolHandlerState = ProtocolHandlerUtils.GetState();

			AutomaticallyRunAtStartupCheckBox.Checked = IsAutomaticallyRunAtStartup();
			KeepInTrayCheckBox.Checked = settings.KeepInTray;
			ConfirmCloseTabCheckBox.Checked = settings.ConfirmCloseTab;
			FilterProjectsByWorkspaceCheckBox.Checked = settings.FilterProjectsByWorkspace;
			IpSpecificTicketsCheckBox.Checked = settings.EffectiveUseIpSpecificTickets;
			EnableLoreModeCheckBox.Checked = settings.Global.EnableLoreMode;

			foreach (KeyValuePair<string, string> themeIdNamePair in settings.ThemeList)
			{
				ThemeComboBox.Items.Add(themeIdNamePair);

				if (_settings.Theme?.ThemeId == themeIdNamePair.Key)
				{
					ThemeComboBox.SelectedItem = themeIdNamePair;
				}
			}

			HordeServerTextBox.Text = launcherSettings.HordeServer;
			HordeServerTextBox.Select(HordeServerTextBox.TextLength, 0);
			HordeServerTextBox.CueBanner = launcherSettings.HordeServer ?? String.Empty;

			ServerTextBox.Text = launcherSettings.PerforceServerAndPort;
			ServerTextBox.Select(ServerTextBox.TextLength, 0);
			ServerTextBox.CueBanner = $"Default ({defaultPerforceSettings.ServerAndPort})";

			UserNameTextBox.Text = launcherSettings.PerforceUserName;
			UserNameTextBox.Select(UserNameTextBox.TextLength, 0);
			UserNameTextBox.CueBanner = $"Default ({defaultPerforceSettings.UserName})";

			ParallelSyncThreadsSpinner.Value = Math.Max(Math.Min(settings.SyncOptions.NumThreads ?? PerforceSyncOptions.DefaultNumThreads, ParallelSyncThreadsSpinner.Maximum), ParallelSyncThreadsSpinner.Minimum);

			if (_initialAutomationPortNumber > 0)
			{
				EnableAutomationCheckBox.Checked = true;
				AutomationPortTextBox.Enabled = true;
				AutomationPortTextBox.Text = _initialAutomationPortNumber.ToString();
			}
			else
			{
				EnableAutomationCheckBox.Checked = false;
				AutomationPortTextBox.Enabled = false;
				AutomationPortTextBox.Text = AutomationServer.DefaultPortNumber.ToString();
			}

			if (_initialProtocolHandlerState == ProtocolHandlerState.Installed)
			{
				EnableProtocolHandlerCheckBox.CheckState = CheckState.Checked;
			}
			else if (_initialProtocolHandlerState == ProtocolHandlerState.NotInstalled)
			{
				EnableProtocolHandlerCheckBox.CheckState = CheckState.Unchecked;
			}
			else
			{
				EnableProtocolHandlerCheckBox.CheckState = CheckState.Indeterminate;
			}

			if (_toolUpdateStatus.Item1)
			{
				Dictionary<Guid, ToolItem> idToToolItem = new Dictionary<Guid, ToolItem>();
				IReadOnlyList<ToolInfo> tools = toolUpdateMonitor.GetTools();
				Dictionary<Guid, ToolInfo> toolboxBlockedTools = ToolUpdateMonitor.FindToolboxBlockedTools(tools, toolUpdateMonitor.GetEnabledTools().Select(x => x.Id).ToHashSet());
				foreach (ToolInfo tool in tools.OrderBy(x => x.Name))
				{
					// A blocked tool is never shown as selected, so saving drops a selection UGS cannot act on
					toolboxBlockedTools.TryGetValue(tool.Id, out ToolInfo? toolboxBlocker);
					ToolItem toolItem = new ToolItem(tool, toolboxBlocker == null && settings.EnabledTools.Contains(tool.Id), toolboxBlocker);
					idToToolItem[tool.Id] = toolItem;
					_toolItems.Add(toolItem);
				}

				HashSet<ToolItem> dependsOnToolItems = new HashSet<ToolItem>();
				foreach (ToolItem toolItem in _toolItems)
				{
					dependsOnToolItems.Clear();
					FindDependencies(toolItem, dependsOnToolItems, idToToolItem);
					toolItem.RequiresTools.AddRange(dependsOnToolItems);

					if (toolItem.Enabled)
					{
						foreach (ToolItem requiredTool in toolItem.RequiresTools)
						{
							requiredTool.DependencyRefCount++;
						}
					}
				}

				PopulateCustomToolsListBox();

				CustomToolsListBox.Enabled = true;
			}
			else
			{
				string message = Regex.Replace(_toolUpdateStatus.Item2, "\n.*$", "...");
				CustomToolsListBox.Items.Add(message);
				CustomToolsListBox.Enabled = _toolUpdateStatus.Item1;
				CustomToolsSearchTextBox.Enabled = false;
			}
		}

		protected override void OnLoad(EventArgs e)
		{
			base.OnLoad(e);

			// Allow vertical resizing only: the custom tools list can be made taller, or shrunk to about one row so the dialog fits a short screen.
			// Set here rather than in the designer so the limits use the DPI-scaled size.
			MinimumSize = new System.Drawing.Size(Size.Width, Size.Height - CustomToolsListBox.Height + CustomToolsListBox.ItemHeight);
			MaximumSize = new System.Drawing.Size(Size.Width, Int16.MaxValue);

			// Shrink the dialog if it is taller than the screen, so the buttons at the bottom stay reachable
			System.Drawing.Rectangle workingArea = Screen.FromControl(this).WorkingArea;
			if (Height > workingArea.Height)
			{
				SetBounds(Left, workingArea.Top, Width, workingArea.Height);
			}
		}

		protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
		{
			if (CustomToolsSearchTextBox.Focused)
			{
				// Enter would press Ok and close the dialog mid-search
				if (keyData == Keys.Enter)
				{
					return true;
				}

				// Escape clears the search text instead of closing the dialog
				if (keyData == Keys.Escape && CustomToolsSearchTextBox.TextLength > 0)
				{
					CustomToolsSearchTextBox.Clear();
					return true;
				}
			}
			return base.ProcessCmdKey(ref msg, keyData);
		}

		void PopulateCustomToolsListBox()
		{
			string filter = CustomToolsSearchTextBox.Text.Trim();

			// Adding a checked item raises ItemCheck; suppress the handler so it does not toggle the tool
			_recursiveItemCheck = true;
			CustomToolsListBox.BeginUpdate();
			try
			{
				CustomToolsListBox.Items.Clear();
				foreach (ToolItem toolItem in _toolItems)
				{
					if (filter.Length == 0 || toolItem.MatchesFilter(filter))
					{
						CustomToolsListBox.Items.Add(toolItem, toolItem.GetCheckState());
					}
				}
			}
			finally
			{
				CustomToolsListBox.EndUpdate();
				_recursiveItemCheck = false;
			}
		}

		private void CustomToolsSearchTextBox_TextChanged(object sender, EventArgs e)
		{
			if (_toolUpdateStatus.Item1)
			{
				PopulateCustomToolsListBox();
			}
		}

		static void FindDependencies(ToolItem toolItem, HashSet<ToolItem> dependsOnToolItems, Dictionary<Guid, ToolItem> idToToolItem)
		{
			foreach (Guid dependsOnToolId in toolItem.Definition.DependsOnToolIds)
			{
				ToolItem? dependsOnToolItem;
				if (idToToolItem.TryGetValue(dependsOnToolId, out dependsOnToolItem) && dependsOnToolItems.Add(dependsOnToolItem))
				{
					FindDependencies(dependsOnToolItem, dependsOnToolItems, idToToolItem);
				}
			}
		}

		public static Result ShowModal(IWin32Window owner, IPerforceSettings defaultPerforceSettings, string originalExecutableFileName, UserSettings settings, ToolUpdateMonitor toolUpdateMonitor, ILogger<ApplicationSettingsWindow> logger)
		{
			using ApplicationSettingsWindow applicationSettings = new ApplicationSettingsWindow(defaultPerforceSettings, originalExecutableFileName, settings, toolUpdateMonitor, logger);
			applicationSettings.ShowDialog(owner);
			return applicationSettings._result;
		}

		private static bool IsAutomaticallyRunAtStartup()
		{
			RegistryKey? key = Registry.CurrentUser.OpenSubKey("SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run");
			return (key?.GetValue("UnrealGameSync") != null);
		}

		private void UpdateSettingsBtn_Click(object sender, EventArgs e)
		{
			if (Path.GetFileName(_originalExecutableFileName).Contains("Launcher", StringComparison.OrdinalIgnoreCase))
			{
				if (MessageBox.Show("To configure update settings, quit UnrealGameSync and relaunch from the start menu while holding down the shift key.\n\nWould you like to quit now?", "Restart Required", MessageBoxButtons.YesNo) == DialogResult.Yes)
				{
					ApplySettings(Result.Quit);
				}
			}
			else
			{
				if (MessageBox.Show("UnrealGameSync must be restarted to configure update settings.\n\nWould you like to restart now?", "Restart Required", MessageBoxButtons.OKCancel) == DialogResult.OK)
				{
					ApplySettings(Result.RestartAndConfigureUpdate);
				}
			}
		}

		private void OkBtn_Click(object sender, EventArgs e)
		{
			ApplySettings(Result.Ok);
		}

		private void ApplySettings(Result result)
		{
			LauncherSettings originalLauncherSettings = new LauncherSettings();
			originalLauncherSettings.Read();

			// Update the settings
			LauncherSettings launcherSettings = new LauncherSettings(originalLauncherSettings);

			launcherSettings.HordeServer = HordeServerTextBox.Text.Trim();
			if (launcherSettings.HordeServer.Length == 0)
			{
				launcherSettings.HordeServer = null;
			}

			launcherSettings.PerforceServerAndPort = ServerTextBox.Text.Trim();
			if (launcherSettings.PerforceServerAndPort.Length == 0)
			{
				launcherSettings.PerforceServerAndPort = null;
			}

			launcherSettings.PerforceUserName = UserNameTextBox.Text.Trim();
			if (launcherSettings.PerforceUserName.Length == 0)
			{
				launcherSettings.PerforceUserName = null;
			}

			int automationPortNumber;
			if (!EnableAutomationCheckBox.Checked || !Int32.TryParse(AutomationPortTextBox.Text, out automationPortNumber))
			{
				automationPortNumber = -1;
			}

			string themeId = (ThemeComboBox.SelectedItem != null) ? ((KeyValuePair<string, string>)ThemeComboBox.SelectedItem).Key : "";
			bool didThemeChange = (_settings.Theme == null || _settings.Theme.ThemeId != themeId);
			
			if (!String.Equals(launcherSettings.HordeServer, originalLauncherSettings.HordeServer, StringComparison.OrdinalIgnoreCase) ||
				!String.Equals(launcherSettings.PerforceServerAndPort, originalLauncherSettings.PerforceServerAndPort, StringComparison.OrdinalIgnoreCase) ||
				!String.Equals(launcherSettings.PerforceUserName, originalLauncherSettings.PerforceUserName, StringComparison.OrdinalIgnoreCase) ||
				automationPortNumber != _initialAutomationPortNumber ||
				didThemeChange)
			{
				if (result == Result.Ok)
				{
					if (MessageBox.Show("UnrealGameSync must be restarted to apply these settings.\n\nWould you like to restart now?", "Restart Required", MessageBoxButtons.OKCancel) != DialogResult.OK)
					{
						return;
					}
					else
					{
						result = Result.Restart;
					}
				}

				launcherSettings.Save();
				AutomationServer.SetPortNumber(automationPortNumber);
			}

			RegistryKey key = Registry.CurrentUser.CreateSubKey("SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run");
			if (AutomaticallyRunAtStartupCheckBox.Checked)
			{
				key.SetValue("UnrealGameSync", String.Format("\"{0}\" -RestoreState", _originalExecutableFileName));
			}
			else
			{
				key.DeleteValue("UnrealGameSync", false);
			}

			if (_settings.KeepInTray != KeepInTrayCheckBox.Checked || _settings.ConfirmCloseTab != ConfirmCloseTabCheckBox.Checked || _settings.SyncOptions.NumThreads != ParallelSyncThreadsSpinner.Value || _settings.FilterProjectsByWorkspace != FilterProjectsByWorkspaceCheckBox.Checked)
			{
				int numThreads = (int)ParallelSyncThreadsSpinner.Value;
				_settings.SyncOptions.NumThreads = (numThreads != PerforceSyncOptions.DefaultNumThreads) ? (int?)numThreads : null;
				_settings.KeepInTray = KeepInTrayCheckBox.Checked;
				_settings.ConfirmCloseTab = ConfirmCloseTabCheckBox.Checked;
				_settings.FilterProjectsByWorkspace = FilterProjectsByWorkspaceCheckBox.Checked;
				_settings.Save(_logger);
			}

			if (_settings.EffectiveUseIpSpecificTickets != IpSpecificTicketsCheckBox.Checked)
			{
				_settings.UseIpSpecificTickets = IpSpecificTicketsCheckBox.Checked;
				_settings.Save(_logger);
				PerforceModalTask.UpdateLoginOptions(_settings);
			}

			if (didThemeChange)
			{
				_settings.Theme = _settings.LoadTheme(themeId);
				_settings.Save(_logger);
			}

			if (_settings.Global.EnableLoreMode != EnableLoreModeCheckBox.Checked)
			{
				_settings.Global.EnableLoreMode = EnableLoreModeCheckBox.Checked;
				_settings.Save(_logger);
			}

			if (_toolUpdateStatus.Item1)
			{
				List<Guid> newEnabledTools = new List<Guid>();
				foreach (ToolItem item in _toolItems)
				{
					if (item.Enabled)
					{
						newEnabledTools.Add(item.Definition.Id);
					}
				}
				if (!newEnabledTools.SequenceEqual(_settings.EnabledTools))
				{
					_settings.EnabledTools.Clear();
					_settings.EnabledTools.UnionWith(newEnabledTools);
					_settings.Save(_logger);
					_toolUpdateMonitor.UpdateNow();
				}
			}

			if (EnableProtocolHandlerCheckBox.CheckState == CheckState.Checked)
			{
				if (_initialProtocolHandlerState != ProtocolHandlerState.Installed)
				{
					ProtocolHandlerUtils.Install();
				}
			}
			else if (EnableProtocolHandlerCheckBox.CheckState == CheckState.Unchecked)
			{
				if (_initialProtocolHandlerState != ProtocolHandlerState.NotInstalled)
				{
					ProtocolHandlerUtils.Uninstall();
				}
			}

			_result = result;
			Close();
		}

		private void CancelBtn_Click(object sender, EventArgs e)
		{
			_result = Result.Cancel;
			Close();
		}

		private void EnableAutomationCheckBox_CheckedChanged(object sender, EventArgs e)
		{
			AutomationPortTextBox.Enabled = EnableAutomationCheckBox.Checked;
		}

		private void AdvancedBtn_Click(object sender, EventArgs e)
		{
			using PerforceSyncSettingsWindow window = new PerforceSyncSettingsWindow(_settings, _logger);
			window.ShowDialog();
		}

		bool _recursiveItemCheck = false;

		private void CustomToolsListBox_ItemCheck(object sender, ItemCheckEventArgs e)
		{
			if (!_recursiveItemCheck)
			{
				_recursiveItemCheck = true;
				ToolItem toolItem = (ToolItem)CustomToolsListBox.Items[e.Index];

				bool newEnabled = (e.CurrentValue == CheckState.Unchecked || e.CurrentValue == CheckState.Indeterminate);
				if (newEnabled && toolItem.ToolboxBlocker != null)
				{
					BeginInvoke(() => ShowToolboxInstall(toolItem));
				}
				else if (newEnabled != toolItem.Enabled)
				{
					toolItem.Enabled = newEnabled;

					foreach (ToolItem requiredTool in toolItem.RequiresTools)
					{
						if (toolItem.Enabled)
						{
							requiredTool.DependencyRefCount++;
						}
						else
						{
							requiredTool.DependencyRefCount--;
						}

						// The required tool may be hidden by the search filter
						int requiredToolIndex = CustomToolsListBox.Items.IndexOf(requiredTool);
						if (requiredToolIndex >= 0)
						{
							CheckState newCheckState = requiredTool.GetCheckState();
							if (newCheckState != CustomToolsListBox.GetItemCheckState(requiredToolIndex))
							{
								CustomToolsListBox.SetItemCheckState(requiredToolIndex, newCheckState);
							}
						}
					}
				}

				e.NewValue = toolItem.GetCheckState();
				_recursiveItemCheck = false;
			}
		}

		// The tool is never installed here, so the row opens it in Unreal Toolbox, or the Toolbox installer if Toolbox is missing
		void ShowToolboxInstall(ToolItem toolItem)
		{
			ToolInfo toolboxTool = toolItem.ToolboxBlocker!;
			if (toolboxTool.Id != toolItem.Definition.Id)
			{
				MessageBox.Show(this, $"{toolItem.Definition.Description} requires {toolboxTool.Description}, which is now installed from Unreal Toolbox, so UGS cannot install it. Its tool definition needs to drop that dependency or move to Unreal Toolbox too.", "Unreal Toolbox", MessageBoxButtons.OK);
				return;
			}

			string? url = IsToolboxRegistered() ? toolboxTool.Toolbox!.GetUrl().AbsoluteUri : DeploymentSettings.Instance.ToolboxInstallUrl;
			if (String.IsNullOrEmpty(url))
			{
				MessageBox.Show(this, $"{toolboxTool.Description} is now installed from Unreal Toolbox. Install Unreal Toolbox to get it.", "Unreal Toolbox", MessageBoxButtons.OK);
				return;
			}

			try
			{
				Utility.OpenUrl(url);
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Unable to open {Url}", url);
				MessageBox.Show(this, $"Unable to open {url}\n\n{ex.Message}", "Unreal Toolbox", MessageBoxButtons.OK);
			}
		}

		// HKEY_CLASSES_ROOT merges per-user and per-machine registrations
		static bool IsToolboxRegistered()
		{
			using RegistryKey? key = Registry.ClassesRoot.OpenSubKey(ToolboxMapping.UrlScheme);
			return key != null;
		}
	}
}
