// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using System.Windows.Forms;
using UnrealGameSync.Controls;
using UnrealGameSync.Forms;

namespace UnrealGameSync
{
	partial class SyncFilter : ThemedForm
	{
		private class PresetItem
		{
			public string Name { get; set; } = String.Empty;

			public string Suffix { get; set; } = String.Empty;

			/// <summary>Dropdown text of the entry that clears the preset.</summary>
			public const string NoPresetText = "(none)";

			public override string ToString()
			{
				if (String.IsNullOrWhiteSpace(Name))
				{
					return NoPresetText;
				}
				if (String.IsNullOrWhiteSpace(Suffix))
				{
					return Name;
				}

				return $"{Name} {Suffix}";
			}
		}

		private class CheckListItem
		{
			public string Name => GetName();
			public Guid UniqueId { get; set; } = Guid.Empty;
			public string CategoryName { get; set; } = String.Empty;
			/// <summary>Set by the applied preset, which must change before the user can toggle the row.</summary>
			public bool Locked { get; set; } = false;
			public string Preset { get; set; } = String.Empty;
			public bool Enabled { get; set; } = false;
			public bool IsReadOnly { get; set; } = false;
			public List<string> Paths { get; set; } = new List<string>();
			/// <summary>Name of the checked category that conflicts with this one, empty when the row is free.</summary>
			public string ConflictsWith { get; set; } = String.Empty;
			public bool ConflictLocked => !String.IsNullOrEmpty(ConflictsWith);
			/// <summary>The blocker is this row's only conflict partner, so "uncheck it" is the whole story.</summary>
			public bool ConflictIsOnlyPartner { get; set; } = false;
			/// <summary>Workspace tab only: the row differs from the global layer and is drawn bold as an override.</summary>
			public bool Overridden { get; set; } = false;
			/// <summary>
			/// The state the user (or the preset) gave this row, which is what gets persisted.
			/// The displayed state may be Indeterminate on top of it.
			/// </summary>
			public bool OwnChecked { get; set; } = false;
			/// <summary>
			/// Name of the nearest checked category whose Requires closure reaches this row,
			/// empty when the row stands on its own state.
			/// </summary>
			public string RequiredBy { get; set; } = String.Empty;
			public bool RequiredOn => !String.IsNullOrEmpty(RequiredBy);
			/// <summary>
			/// Name of a checked row that also requires this own-checked row,
			/// making the override redundant until that row is unchecked.
			/// </summary>
			public string AlsoRequiredBy { get; set; } = String.Empty;
			public string Description { get; set; } = String.Empty;
			public string ToolTip => GetToolTip();

			public override string ToString()
			{
				return GetName();
			}

			private string GetName()
			{
				// The drawing style says what kind of row it is and the tag says who set it.
				// Long sentences live in the tooltip.
				StringBuilder name = new StringBuilder(CategoryName);
				if (IsReadOnly)
				{
					name.Append(" (Disabled)");
				}
				if (Locked)
				{
					name.Append(" [preset]");
				}
				else if (ConflictLocked)
				{
					name.Append(ConflictIsOnlyPartner ? $" [uncheck \"{ConflictsWith}\" first]" : $" [blocked by \"{ConflictsWith}\"]");
				}
				else if (RequiredOn)
				{
					name.Append($" [on via \"{RequiredBy}\"]");
				}
				else if (!String.IsNullOrEmpty(AlsoRequiredBy))
				{
					name.Append($" [also on via \"{AlsoRequiredBy}\"]");
				}
				return name.ToString();
			}

			private string GetToolTip()
			{
				StringBuilder text = new StringBuilder();
				if (Locked)
				{
					text.Append($"Set by preset \"{Preset}\"; change the preset to edit this row.\n\n");
				}
				if (ConflictLocked)
				{
					text.Append($"Blocked by \"{ConflictsWith}\", which is checked. Uncheck it to make this row available.\n\n");
				}
				if (RequiredOn)
				{
					text.Append($"Turned on because \"{RequiredBy}\" is checked. Uncheck \"{RequiredBy}\" to control this row.\n\n");
				}
				if (Overridden)
				{
					text.Append("Set for this workspace (differs from All Workspaces); right-click to reset it to the All Workspaces value.\n\n");
				}
				if (!String.IsNullOrEmpty(AlsoRequiredBy))
				{
					text.Append($"Also on through \"{AlsoRequiredBy}\", so this setting has no effect on the sync until \"{AlsoRequiredBy}\" is unchecked.\n\n");
				}
				if (!String.IsNullOrWhiteSpace(Description))
				{
					text.Append(Description);
				}
				else if (Paths.Count > 0)
				{
					text.Append(String.Join('\n', Paths));
				}
				else
				{
					text.Append("Groups other categories; it has no paths of its own.");
				}
				return text.ToString();
			}
		}

		private readonly UserWorkspaceSettings _userWorkspaceSettings;
		private readonly UserProjectSettings _userProjectSettings;
		private readonly Dictionary<Guid, WorkspaceSyncCategory> _uniqueIdToCategory;
		private readonly string _currentPreset;
		private readonly string _defaultPreset;
		private readonly bool _forceDefaultPreset;
		private readonly IDictionary<string, Preset> _availablePresets;
		private readonly ConfigSection? _perforceSection;
		private readonly ISet<string> _baseContentPaths;
		private readonly Dictionary<Guid, HashSet<Guid>> _conflicts;
		private readonly ContextMenuStrip _workspaceCategoriesMenu = new ContextMenuStrip();
		private readonly ToolStripMenuItem _resetToGlobalItem = new ToolStripMenuItem("Reset to the All Workspaces value");
		private int _menuItemIndex = -1;
		private readonly ToolTip _toolTip = new ToolTip();

		/// <summary>
		/// Set while the dialog changes check states itself (mirroring the global tab, resolving conflicts, resetting a row).
		/// No prompts and no re-entrant refresh while it is set.
		/// </summary>
		private bool _programmaticCheck;
		private bool _refreshPending;
		/// <summary>The sync filter the applied settings produce, the reference the status line compares the current selection against.</summary>
		private readonly string[] _appliedFilterLines;

		/// <summary>
		/// Sets _programmaticCheck for the duration of a using block and restores the previous value, so nested scopes compose.
		/// </summary>
		private readonly struct ProgrammaticCheckScope : IDisposable
		{
			private readonly SyncFilter _owner;
			private readonly bool _previous;

			public ProgrammaticCheckScope(SyncFilter owner)
			{
				_owner = owner;
				_previous = owner._programmaticCheck;
				owner._programmaticCheck = true;
			}

			public void Dispose()
			{
				_owner._programmaticCheck = _previous;
			}
		}

		public FilterSettings GlobalFilter;
		public FilterSettings WorkspaceFilter;

		/// <summary>
		/// True when the dialog was closed with "Save and sync now",
		/// asking the owner to reconcile the workspace against the new filter right away.
		/// "Save" leaves it false.
		/// </summary>
		public bool ApplyRequested { get; private set; }

		public SyncFilter(
			UserWorkspaceSettings userWorkspaceSettings,
			UserProjectSettings userProjectSettings,
			Dictionary<Guid, WorkspaceSyncCategory> uniqueIdToCategory,
			string roleName,
			string defaultPreset,
			bool forceDefaultPreset,
			IDictionary<string, Preset> roles,
			ISet<string> baseContentPaths,
			FilterSettings globalFilter,
			FilterSettings workspaceFilter,
			ConfigSection? perforceSection,
			bool defaultToWorkspaceView)
		{
			InitializeComponent(defaultToWorkspaceView);
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));

			_userWorkspaceSettings = userWorkspaceSettings;
			_userProjectSettings = userProjectSettings;
			_uniqueIdToCategory = uniqueIdToCategory;
			// The sync filter is built from the project setting, so that is what the dropdown shows.
			// The workspace copy passed as roleName is only a fallback for settings written before the project setting existed.
			_currentPreset = String.IsNullOrEmpty(userProjectSettings.Preset) && !userProjectSettings.PresetSetByUser ? roleName : userProjectSettings.Preset;
			_defaultPreset = defaultPreset;
			_forceDefaultPreset = forceDefaultPreset;
			_availablePresets = roles;
			_perforceSection = perforceSection;
			_baseContentPaths = baseContentPaths;
			_conflicts = BuildConflictMap(uniqueIdToCategory);

			GlobalFilter = globalFilter;
			WorkspaceFilter = workspaceFilter;

			Dictionary<Guid, bool> syncCategories = WorkspaceSyncCategory.GetDefault(_uniqueIdToCategory.Values);

			GlobalControl.SyncAllProjects.Checked = GlobalFilter.AllProjects ?? false;
			GlobalControl.SyncLocalProjects.Checked = GlobalFilter.LocalProjects ?? false;
			GlobalControl.IncludeAllProjectsInSolution.Checked = GlobalFilter.AllProjectsInSln ?? false;
			GlobalControl.GenerateUprojectSpecificSolution.Checked = GlobalFilter.UprojectSpecificSln ?? false;

			_availablePresets.TryGetValue(_currentPreset, out Preset? role);
			List<string> roleViews = role != null ? role.Views.ToList() : new List<string>();

			WorkspaceSyncCategory.ApplyDelta(syncCategories, GlobalFilter.GetCategories());
			GlobalControl.SetView(GlobalFilter.View.ToArray());
			SetExcludedCategories(GlobalControl.CategoriesCheckList, _uniqueIdToCategory, null, syncCategories);

			WorkspaceSyncCategory.ApplyDelta(syncCategories, WorkspaceFilter.GetCategories());
			WorkspaceControl.SetView(_currentPreset, roleViews.ToArray(), WorkspaceFilter.View.ToArray());
			SetExcludedCategories(WorkspaceControl.CategoriesCheckList, _uniqueIdToCategory, role, syncCategories);

			SetPresetData(WorkspaceControl.PresetComboBox, _currentPreset, _availablePresets.Keys);
			UpdatePresetBanner(role);

			if (_forceDefaultPreset)
			{
				WorkspaceControl.PresetComboBox.Enabled = false;
			}
			else
			{
				WorkspaceControl.PresetComboBox.Enabled = true;
				WorkspaceControl.PresetComboBox.SelectedValueChanged += PresetComboBox_SelectedValueChanged;
			}

			WorkspaceControl.CategoriesCheckList.ItemCheck += WorkspaceControl_CategoriesCheckList_ItemCheck;

			WorkspaceControl.SyncAllProjects.Checked = WorkspaceFilter.AllProjects ?? GlobalFilter.AllProjects ?? false;
			WorkspaceControl.SyncLocalProjects.Checked = WorkspaceFilter.LocalProjects ?? GlobalFilter.LocalProjects ?? false;
			WorkspaceControl.IncludeAllProjectsInSolution.Checked = WorkspaceFilter.AllProjectsInSln ?? GlobalFilter.AllProjectsInSln ?? false;
			WorkspaceControl.GenerateUprojectSpecificSolution.Checked = WorkspaceFilter.UprojectSpecificSln ?? GlobalFilter.UprojectSpecificSln ?? false;

			GlobalControl.CategoriesCheckList.ItemCheck += GlobalControl_CategoriesCheckList_ItemCheck;
			GlobalControl.SyncAllProjects.CheckStateChanged += GlobalControl_SyncAllProjects_CheckStateChanged;
			GlobalControl.SyncLocalProjects.CheckStateChanged += GlobalControl_SyncLocalProjects_CheckStateChanged;
			GlobalControl.IncludeAllProjectsInSolution.CheckStateChanged += GlobalControl_IncludeAllProjectsInSolution_CheckStateChanged;
			GlobalControl.GenerateUprojectSpecificSolution.CheckStateChanged += GlobalControl_GenerateUprojectSpecificSolution_CheckStateChanged;

			WorkspaceControl.CategoriesCheckList.GetItemStyle = item => item is CheckListItem row ? StyleOf(row) : CategoryRowStyle.Plain;
			GlobalControl.CategoriesCheckList.GetItemStyle = item => item is CheckListItem row ? StyleOf(row) : CategoryRowStyle.Plain;
			WorkspaceControl.InspectButton.Click += InspectButton_Click;
			_toolTip.SetToolTip(SaveAndSyncButton, "Saves, then reconciles the workspace now: enumerates every file and removes what the filter excludes (minutes on large workspaces). Save only stores the filter.\nThe removal is confirmed in a window first unless Options > Always Delete Files is on.");

			// Right-click on the workspace tab: drop the workspace override so the row follows the global layer again.
			_workspaceCategoriesMenu.Items.Add(_resetToGlobalItem);
			_resetToGlobalItem.Click += ResetToGlobalItem_Click;
			WorkspaceControl.CategoriesCheckList.MouseUp += WorkspaceCategoriesCheckList_MouseUp;

			WorkspaceControl.SyncBaseContentCheckBox.Size = new System.Drawing.Size(0,0);
			WorkspaceControl.SyncBaseContentCheckBox.AutoCheck = false;
			WorkspaceControl.SyncBaseContentCheckBox.Visible = true;

			WorkspaceControl.ViewDataGrid.ReadOnly = false;

			if (_userWorkspaceSettings.ProjectPath.EndsWith(".uefnproject", StringComparison.OrdinalIgnoreCase))
			{
				WorkspaceControl.SyncBaseContentCheckBox.Checked = _userWorkspaceSettings.SyncBaseContent;
				SetReadonlyFlag(WorkspaceControl.CategoriesCheckList, !_userWorkspaceSettings.SyncBaseContent);

				if (!_userWorkspaceSettings.SyncBaseContent)
				{
					WorkspaceControl.ViewDataGrid.ReadOnly = true;
				}

				if (baseContentPaths.Any())
				{
					WorkspaceControl.SyncBaseContentCheckBox.CheckStateChanged += SyncBaseContentCheckBox_CheckStateChanged;

					string baseContentPathsStr = String.Join('\n', baseContentPaths);

					if (_userWorkspaceSettings.SyncBaseContent)
					{
						WorkspaceControl.SyncBaseContentCheckBox.AutoCheck = false;
						WorkspaceControl.SyncBaseContentToolTipTitle = "Sync Base Content";
						WorkspaceControl.SyncBaseContentToolTipContent =
							$"The following paths are synced.\n{baseContentPathsStr}";
					}
					else
					{
						WorkspaceControl.SyncBaseContentCheckBox.AutoCheck = true;
						WorkspaceControl.SyncBaseContentToolTipTitle = "Sync Base Content";
						WorkspaceControl.SyncBaseContentToolTipContent =
							"Allow wider content such as Fortnite assets to be synced rather than just UEFN project content.\n"+
							"Warning: Once enabled this cannot be unchecked, meaning you will need to create a new workspace to return to only syncing UEFN project content.\n" +
							$"The following paths will be synced.\n{baseContentPathsStr}";
					}
				}
				else
				{
					WorkspaceControl.SyncBaseContentCheckBox.AutoCheck = false;
					WorkspaceControl.SyncBaseContentToolTipTitle = "Sync Base Content";
					WorkspaceControl.SyncBaseContentToolTipContent =
						$"There is not path in the configuration, Sync Base Content is disabled.";
				}
			}
			else
			{
				WorkspaceControl.SyncBaseContentToolTipTitle = "Sync Base Content";
				WorkspaceControl.SyncBaseContentToolTipContent = "Sync Base Content is only relevant for FNE projects.";
				WorkspaceControl.SyncBaseContentCheckBox.AutoCheck = false;
				WorkspaceControl.SyncBaseContentCheckBox.Visible = false;
			}

			// The reference for the status line is the filter as applied, taken before conflicts are resolved below.
			_appliedFilterLines = ComputeFilterLines();
			GlobalControl.ViewChanged += (_, _) => UpdateFilterChangeStatus();
			WorkspaceControl.ViewChanged += (_, _) => UpdateFilterChangeStatus();

			// Saved state may already violate the declared conflicts (e.g. written by another tool),
			// so resolve them before the lists open.
			RefreshDerivedState();
		}

		private void SyncBaseContentCheckBox_CheckStateChanged(object? sender, EventArgs e)
		{
			// add popup here to confirm enabling it
			if (WorkspaceControl.SyncBaseContentCheckBox.Checked)
			{
				using SyncBaseContentConfirmationWindow form = new SyncBaseContentConfirmationWindow(String.Join('\n', _baseContentPaths));

				if (form.ShowDialog() == DialogResult.Cancel)
				{
					WorkspaceControl.SyncBaseContentCheckBox.Checked = false;
					return;
				}
			}

			bool isReadOnly = !WorkspaceControl.SyncBaseContentCheckBox.Checked;
			SetReadonlyFlag(WorkspaceControl.CategoriesCheckList, !WorkspaceControl.SyncBaseContentCheckBox.Checked);

			WorkspaceControl.ViewDataGrid.ReadOnly = isReadOnly;

			if (isReadOnly)
			{
				if (WorkspaceControl.PresetComboBox.SelectedItem is PresetItem item)
				{
					string preset = item.Name;
					_availablePresets.TryGetValue(preset, out Preset? role);

					WorkspaceControl.CategoriesCheckList.ItemCheck -= WorkspaceControl_CategoriesCheckList_ItemCheck;

					Dictionary<Guid, bool> syncCategories = WorkspaceSyncCategory.GetDefault(_uniqueIdToCategory.Values);
					WorkspaceSyncCategory.ApplyDelta(syncCategories, GlobalFilter.GetCategories());
					WorkspaceSyncCategory.ApplyDelta(syncCategories, WorkspaceFilter.GetCategories());
					SetExcludedCategories(WorkspaceControl.CategoriesCheckList, _uniqueIdToCategory, role, syncCategories);
					// update the readonly flag
					SetReadonlyFlag(WorkspaceControl.CategoriesCheckList, !WorkspaceControl.SyncBaseContentCheckBox.Checked);

					WorkspaceControl.CategoriesCheckList.ItemCheck += WorkspaceControl_CategoriesCheckList_ItemCheck;
					RefreshDerivedState();
				}
			}
			else
			{
				UpdateFilterChangeStatus();
			}
		}

		private void PresetComboBox_SelectedValueChanged(object? sender, EventArgs e)
		{
			WorkspaceControl.CategoriesCheckList.ItemCheck -= WorkspaceControl_CategoriesCheckList_ItemCheck;
			GlobalControl.CategoriesCheckList.ItemCheck -= GlobalControl_CategoriesCheckList_ItemCheck;

			if (WorkspaceControl.PresetComboBox.SelectedItem is PresetItem item)
			{
				string preset = item.Name;

				_availablePresets.TryGetValue(preset, out Preset? role);
				List<string> roleViews = role != null ? role.Views.ToList() : new List<string>();

				Dictionary<Guid, bool> syncCategories = WorkspaceSyncCategory.GetDefault(_uniqueIdToCategory.Values);

				WorkspaceControl.SetView(preset, roleViews.ToArray(), WorkspaceFilter.View.ToArray());
				// Rebuild from what the list shows right now, ini defaults, the global layer, then every row's own value,
				// so unsaved edits carry over to the new preset.
				WorkspaceSyncCategory.ApplyDelta(syncCategories, GlobalFilter.GetCategories());
				foreach (CheckListItem liveItem in WorkspaceControl.CategoriesCheckList.Items.OfType<CheckListItem>())
				{
					syncCategories[liveItem.UniqueId] = liveItem.OwnChecked;
				}
				SetExcludedCategories(WorkspaceControl.CategoriesCheckList, _uniqueIdToCategory, role, syncCategories);

				// update the readonly flag
				SetReadonlyFlag(WorkspaceControl.CategoriesCheckList, !WorkspaceControl.SyncBaseContentCheckBox.Checked);
				UpdatePresetBanner(role);
			}

			WorkspaceControl.CategoriesCheckList.ItemCheck += WorkspaceControl_CategoriesCheckList_ItemCheck;
			GlobalControl.CategoriesCheckList.ItemCheck += GlobalControl_CategoriesCheckList_ItemCheck;
			RefreshDerivedState();
		}

		private void GlobalControl_CategoriesCheckList_ItemCheck(object? sender, ItemCheckEventArgs e)
		{
			if (sender is not CheckedListBox listBox || listBox.Items[e.Index] is not CheckListItem item)
			{
				return;
			}

			if (!AllowItemCheck(listBox, item, e))
			{
				return;
			}

			// Both lists sort by display text and the workspace rows carry state tags, so the same category can sit at different indices.
			int workspaceIndex = FindItemIndex(WorkspaceControl.CategoriesCheckList, item.UniqueId);
			if (workspaceIndex < 0 || WorkspaceControl.CategoriesCheckList.Items[workspaceIndex] is not CheckListItem workspaceItem || workspaceItem.IsReadOnly || workspaceItem.ConflictLocked)
			{
				return;
			}

			// The workspace row inherits the global value, so the saved delta stays empty for it.
			// A preset-locked row keeps the preset's display and only its own value follows.
			using (new ProgrammaticCheckScope(this))
			{
				workspaceItem.OwnChecked = e.NewValue == CheckState.Checked;
				if (!workspaceItem.Locked)
				{
					WorkspaceControl.CategoriesCheckList.SetItemCheckState(workspaceIndex, e.NewValue);
				}
			}
		}

		private void WorkspaceControl_CategoriesCheckList_ItemCheck(object? sender, ItemCheckEventArgs e)
		{
			if (sender is CheckedListBox listBox && listBox.Items[e.Index] is CheckListItem item)
			{
				AllowItemCheck(listBox, item, e);
			}
		}

		/// <summary>
		/// Shared gate for both lists: refuses toggles on rows the user does not own, asks before a check that drags
		/// other categories on through Requires, and schedules the conflict / override refresh after a user toggle.
		/// Returns false when the toggle was refused.
		/// </summary>
		private bool AllowItemCheck(CheckedListBox listBox, CheckListItem item, ItemCheckEventArgs e)
		{
			// Rows on through Requires refuse user toggles but must accept the programmatic Indeterminate state that marks them.
			// ApplyRequiresDisplay sets RequiredBy before it sets the state, so the gate has to let that through.
			if (item.Locked || item.IsReadOnly || item.ConflictLocked || (item.RequiredOn && !_programmaticCheck))
			{
				e.NewValue = e.CurrentValue;
				return false;
			}

			if (!_programmaticCheck && e.NewValue == CheckState.Checked && e.CurrentValue != CheckState.Checked)
			{
				// A conflicting row the preset holds on cannot be turned off from here, so the check itself must be refused.
				CheckListItem? presetBlocker = FindCheckedItems(listBox).FirstOrDefault(other => other.Locked && Conflicts(item.UniqueId, other.UniqueId));
				if (presetBlocker != null)
				{
					MessageBox.Show(this, $"\"{item.CategoryName}\" conflicts with \"{presetBlocker.CategoryName}\", which the preset \"{presetBlocker.Preset}\" keeps enabled.\r\n\r\nChange the preset, or choose {PresetItem.NoPresetText} and set the rows yourself.", "Sync Filter", MessageBoxButtons.OK, MessageBoxIcon.Information);
					e.NewValue = e.CurrentValue;
					return false;
				}

				List<string> alsoEnabled = CategoriesDraggedOnBy(listBox, item.UniqueId);
				if (alsoEnabled.Count > 0)
				{
					DialogResult answer = MessageBox.Show(this, BuildRequiresWarning(item.CategoryName, alsoEnabled), "Sync Filter", MessageBoxButtons.YesNo, MessageBoxIcon.Question);
					if (answer != DialogResult.Yes)
					{
						e.NewValue = e.CurrentValue;
						return false;
					}
				}
			}

			if (!_programmaticCheck)
			{
				item.OwnChecked = e.NewValue == CheckState.Checked;
				ScheduleRefreshDerivedState();
			}
			return true;
		}

		private void GlobalControl_SyncAllProjects_CheckStateChanged(object? sender, EventArgs e)
		{
			WorkspaceControl.SyncAllProjects.Checked = GlobalControl.SyncAllProjects.Checked;
		}

		private void GlobalControl_SyncLocalProjects_CheckStateChanged(object? sender, EventArgs e)
		{
			WorkspaceControl.SyncLocalProjects.Checked = GlobalControl.SyncLocalProjects.Checked;
		}

		private void GlobalControl_IncludeAllProjectsInSolution_CheckStateChanged(object? sender, EventArgs e)
		{
			WorkspaceControl.IncludeAllProjectsInSolution.Checked = GlobalControl.IncludeAllProjectsInSolution.Checked;
		}

		private void GlobalControl_GenerateUprojectSpecificSolution_CheckStateChanged(object? sender, EventArgs e)
		{
			WorkspaceControl.GenerateUprojectSpecificSolution.Checked = GlobalControl.GenerateUprojectSpecificSolution.Checked;
		}

		/// <summary>Conflicts declared on either side in the config are treated as symmetric.</summary>
		private static Dictionary<Guid, HashSet<Guid>> BuildConflictMap(Dictionary<Guid, WorkspaceSyncCategory> uniqueIdToCategory)
		{
			Dictionary<Guid, HashSet<Guid>> conflicts = new Dictionary<Guid, HashSet<Guid>>();
			foreach (WorkspaceSyncCategory category in uniqueIdToCategory.Values)
			{
				foreach (Guid other in category.Conflicts)
				{
					if (other == category.UniqueId || !uniqueIdToCategory.ContainsKey(other))
					{
						continue;
					}
					if (!conflicts.TryGetValue(category.UniqueId, out HashSet<Guid>? forward))
					{
						conflicts[category.UniqueId] = forward = new HashSet<Guid>();
					}
					forward.Add(other);
					if (!conflicts.TryGetValue(other, out HashSet<Guid>? backward))
					{
						conflicts[other] = backward = new HashSet<Guid>();
					}
					backward.Add(category.UniqueId);
				}
			}
			return conflicts;
		}

		private bool Conflicts(Guid a, Guid b)
		{
			return _conflicts.TryGetValue(a, out HashSet<Guid>? others) && others.Contains(b);
		}

		/// <summary>Preset ownership wins over a conflict, a conflict over Requires, Requires over an override.</summary>
		private static CategoryRowStyle StyleOf(CheckListItem row)
		{
			if (row.Locked)
			{
				return CategoryRowStyle.PresetLocked;
			}
			if (row.ConflictLocked)
			{
				return CategoryRowStyle.ConflictLocked;
			}
			if (row.RequiredOn)
			{
				return CategoryRowStyle.RequiredOn;
			}
			return row.Overridden ? CategoryRowStyle.Emphasized : CategoryRowStyle.Plain;
		}

		private static int FindItemIndex(CheckedListBox listBox, Guid uniqueId)
		{
			for (int idx = 0; idx < listBox.Items.Count; idx++)
			{
				if (listBox.Items[idx] is CheckListItem item && item.UniqueId == uniqueId)
				{
					return idx;
				}
			}
			return -1;
		}

		private static IEnumerable<CheckListItem> FindCheckedItems(CheckedListBox listBox)
		{
			for (int idx = 0; idx < listBox.Items.Count; idx++)
			{
				if (listBox.GetItemCheckState(idx) == CheckState.Checked && listBox.Items[idx] is CheckListItem item)
				{
					yield return item;
				}
			}
		}

		/// <summary>
		/// Text of the Requires warning: visible categories one per line, hidden ones (implementation groups a project
		/// generates, not user-facing) as a single count, so the box stays readable when a category drags in dozens.
		/// </summary>
		private string BuildRequiresWarning(string categoryName, List<string> alsoEnabled)
		{
			HashSet<string> hiddenNames = new HashSet<string>(_uniqueIdToCategory.Values.Where(c => c.Hidden).Select(c => c.Name), StringComparer.OrdinalIgnoreCase);
			List<string> visible = alsoEnabled.Where(n => !hiddenNames.Contains(n)).OrderBy(n => n, StringComparer.OrdinalIgnoreCase).ToList();
			int hidden = alsoEnabled.Count - visible.Count;
			const int MaxNames = 12;
			StringBuilder text = new StringBuilder();
			text.Append($"Checking \"{categoryName}\" will also turn on (shown half-checked):\r\n");
			foreach (string name in visible.Take(MaxNames))
			{
				text.Append($"\r\n    {name}");
			}
			if (visible.Count > MaxNames)
			{
				text.Append($"\r\n    ({visible.Count - MaxNames} more)");
			}
			if (hidden > 0)
			{
				text.Append($"\r\n    plus the content groups it depends on ({hidden})");
			}
			text.Append("\r\n\r\nContinue?");
			return text.ToString();
		}

		/// <summary>
		/// Everything the given rows turn on through Requires, transitively, excluding the rows themselves.
		/// Breadth-first from each row in order, so the value is the name of the nearest requirer and the first row to reach a category wins.
		/// Same closure as GlobalSettingsFile.EnableFilter, with the requirer kept for the row tags.
		/// </summary>
		private Dictionary<Guid, string> RequiredByClosure(IEnumerable<CheckListItem> roots)
		{
			Dictionary<Guid, string> requiredBy = new Dictionary<Guid, string>();
			foreach (CheckListItem root in roots)
			{
				Queue<Guid> pending = new Queue<Guid>();
				HashSet<Guid> seen = new HashSet<Guid> { root.UniqueId };
				pending.Enqueue(root.UniqueId);
				while (pending.Count > 0)
				{
					Guid current = pending.Dequeue();
					if (!_uniqueIdToCategory.TryGetValue(current, out WorkspaceSyncCategory? category))
					{
						continue;
					}
					foreach (Guid required in category.Requires)
					{
						if (seen.Add(required))
						{
							requiredBy.TryAdd(required, root.CategoryName);
							pending.Enqueue(required);
						}
					}
				}
			}
			return requiredBy;
		}

		/// <summary>
		/// Names of the categories that checking <paramref name="uniqueId"/> would turn on beyond what the list already enables:
		/// hidden ones by their name, visible ones only when currently unchecked.
		/// Force-enabling something the user switched off is the surprise the warning exists for.
		/// </summary>
		private List<string> CategoriesDraggedOnBy(CheckedListBox listBox, Guid uniqueId)
		{
			HashSet<Guid> alreadyEnabled = new HashSet<Guid>(FindCheckedItems(listBox).Select(x => x.UniqueId));
			alreadyEnabled.UnionWith(RequiredByClosure(FindCheckedItems(listBox)).Keys);

			CheckListItem candidate = listBox.Items.OfType<CheckListItem>().First(x => x.UniqueId == uniqueId);
			IEnumerable<Guid> closure = RequiredByClosure(new[] { candidate }).Keys;

			List<string> names = new List<string>();
			foreach (Guid id in closure)
			{
				if (!alreadyEnabled.Contains(id) && _uniqueIdToCategory.TryGetValue(id, out WorkspaceSyncCategory? category))
				{
					names.Add(category.Name);
				}
			}
			names.Sort(StringComparer.OrdinalIgnoreCase);
			return names;
		}

		private void ScheduleRefreshDerivedState()
		{
			// ItemCheck fires before the state changes, so refresh once the toggle has landed and coalesce bursts.
			if (_refreshPending || IsDisposed)
			{
				return;
			}
			_refreshPending = true;
			BeginInvoke(() =>
			{
				_refreshPending = false;
				if (!IsDisposed)
				{
					RefreshDerivedState();
				}
			});
		}

		private void RefreshDerivedState()
		{
			ResolveConflicts(GlobalControl.CategoriesCheckList);
			ResolveConflicts(WorkspaceControl.CategoriesCheckList);
			ApplyRequiresDisplay(GlobalControl.CategoriesCheckList);
			ApplyRequiresDisplay(WorkspaceControl.CategoriesCheckList);
			RefreshOverrideFlags();
			GlobalControl.CategoriesCheckList.Invalidate();
			WorkspaceControl.CategoriesCheckList.Invalidate();
			UpdateFilterChangeStatus();
		}

		/// <summary>
		/// Enforces the declared conflicts on one list.
		/// Of two checked conflicting rows a preset-locked one wins, then the earlier one in list order, and the loser is unchecked.
		/// Locked rows are never losers.
		/// Unchecked rows that conflict with a checked one are marked,
		/// so they draw dimmed and refuse toggles until the blocker is unchecked.
		/// </summary>
		private void ResolveConflicts(CheckedListBox listBox)
		{
			if (_conflicts.Count == 0)
			{
				return;
			}

			using (new ProgrammaticCheckScope(this))
			{
				List<CheckListItem> winners = new List<CheckListItem>();
				HashSet<Guid> presetChecked = new HashSet<Guid>(FindCheckedItems(listBox).Where(x => x.Locked).Select(x => x.UniqueId));
				for (int idx = 0; idx < listBox.Items.Count; idx++)
				{
					if (listBox.Items[idx] is not CheckListItem item || listBox.GetItemCheckState(idx) != CheckState.Checked)
					{
						continue;
					}
					if (item.Locked)
					{
						// The preset owns the row and the check gate refuses to toggle it.
						// Two locked rows in conflict both stay on.
						winners.Add(item);
						continue;
					}
					bool losesToPreset = presetChecked.Any(presetId => Conflicts(item.UniqueId, presetId));
					bool losesToEarlier = winners.Any(winner => Conflicts(item.UniqueId, winner.UniqueId));
					if (losesToPreset || losesToEarlier)
					{
						item.OwnChecked = false;
						listBox.SetItemChecked(idx, false);
						continue;
					}
					winners.Add(item);
				}

				for (int idx = 0; idx < listBox.Items.Count; idx++)
				{
					if (listBox.Items[idx] is not CheckListItem item)
					{
						continue;
					}
					if (listBox.GetItemCheckState(idx) == CheckState.Checked)
					{
						item.ConflictsWith = String.Empty;
						continue;
					}
					CheckListItem? blocker = winners.FirstOrDefault(winner => Conflicts(item.UniqueId, winner.UniqueId));
					item.ConflictsWith = blocker?.CategoryName ?? String.Empty;
					item.ConflictIsOnlyPartner = blocker != null && _conflicts.TryGetValue(item.UniqueId, out HashSet<Guid>? partners) && partners.Count == 1;
				}
			}
		}

		/// <summary>
		/// Shows what Requires does to the list.
		/// A row the user did not check but that a checked row enables transitively is displayed Indeterminate and locked,
		/// named after the nearest checked requirer.
		/// Rows the user checked stay Checked and everything else falls back to its own state,
		/// so unchecking the requirer releases the row.
		/// Preset-set and conflict-locked rows keep their state.
		/// </summary>
		private void ApplyRequiresDisplay(CheckedListBox listBox)
		{
			// Preset-locked rows count as the preset shows them, free rows as the user set them.
			List<CheckListItem> effectiveOn = new List<CheckListItem>();
			for (int idx = 0; idx < listBox.Items.Count; idx++)
			{
				if (listBox.Items[idx] is CheckListItem item && !item.ConflictLocked && (item.Locked ? listBox.GetItemCheckState(idx) == CheckState.Checked : item.OwnChecked))
				{
					effectiveOn.Add(item);
				}
			}
			Dictionary<Guid, string> requiredBy = RequiredByClosure(effectiveOn);

			using (new ProgrammaticCheckScope(this))
			{
				for (int idx = 0; idx < listBox.Items.Count; idx++)
				{
					if (listBox.Items[idx] is not CheckListItem item || item.Locked || item.IsReadOnly || item.ConflictLocked)
					{
						continue;
					}
					CheckState wanted;
					if (item.OwnChecked)
					{
						item.RequiredBy = String.Empty;
						item.AlsoRequiredBy = requiredBy.TryGetValue(item.UniqueId, out string? alsoRequirer) ? alsoRequirer : String.Empty;
						wanted = CheckState.Checked;
					}
					else if (requiredBy.TryGetValue(item.UniqueId, out string? requirer))
					{
						item.AlsoRequiredBy = String.Empty;
						item.RequiredBy = requirer;
						wanted = CheckState.Indeterminate;
					}
					else
					{
						item.AlsoRequiredBy = String.Empty;
						item.RequiredBy = String.Empty;
						wanted = CheckState.Unchecked;
					}
					if (listBox.GetItemCheckState(idx) != wanted)
					{
						listBox.SetItemCheckState(idx, wanted);
					}
				}
			}
		}

		/// <summary>
		/// A workspace row is an override when it differs from the global tab: GetSettings saves the workspace filter as a
		/// delta against the global one, so equal means inherited.
		/// </summary>
		private void RefreshOverrideFlags()
		{
			Dictionary<Guid, bool> globalState = new Dictionary<Guid, bool>();
			CheckedListBox globalList = GlobalControl.CategoriesCheckList;
			for (int idx = 0; idx < globalList.Items.Count; idx++)
			{
				if (globalList.Items[idx] is CheckListItem item)
				{
					globalState[item.UniqueId] = globalList.GetItemCheckState(idx) == CheckState.Checked;
				}
			}

			CheckedListBox workspaceList = WorkspaceControl.CategoriesCheckList;
			for (int idx = 0; idx < workspaceList.Items.Count; idx++)
			{
				if (workspaceList.Items[idx] is CheckListItem item)
				{
					bool checkedHere = workspaceList.GetItemCheckState(idx) == CheckState.Checked;
					item.Overridden = !item.Locked && !item.IsReadOnly && !item.ConflictLocked && globalState.TryGetValue(item.UniqueId, out bool globalValue) && globalValue != checkedHere;
				}
			}
		}

		private void WorkspaceCategoriesCheckList_MouseUp(object? sender, MouseEventArgs e)
		{
			if (e.Button != MouseButtons.Right)
			{
				return;
			}
			CheckedListBox listBox = WorkspaceControl.CategoriesCheckList;
			int index = listBox.IndexFromPoint(e.Location);
			if (index < 0 || index >= listBox.Items.Count || listBox.Items[index] is not CheckListItem item)
			{
				return;
			}
			_menuItemIndex = index;
			_resetToGlobalItem.Enabled = !item.Locked && !item.IsReadOnly && !item.ConflictLocked && item.Overridden;
			_resetToGlobalItem.Text = item.Overridden ? "Reset to the All Workspaces value" : "Reset to the All Workspaces value (already the same)";
			_workspaceCategoriesMenu.Show(listBox, e.Location);
		}

		private void ResetToGlobalItem_Click(object? sender, EventArgs e)
		{
			CheckedListBox workspaceList = WorkspaceControl.CategoriesCheckList;
			if (_menuItemIndex < 0 || _menuItemIndex >= workspaceList.Items.Count || workspaceList.Items[_menuItemIndex] is not CheckListItem item)
			{
				return;
			}
			CheckedListBox globalList = GlobalControl.CategoriesCheckList;
			for (int idx = 0; idx < globalList.Items.Count; idx++)
			{
				if (globalList.Items[idx] is CheckListItem globalItem && globalItem.UniqueId == item.UniqueId)
				{
					using (new ProgrammaticCheckScope(this))
					{
						item.OwnChecked = globalList.GetItemCheckState(idx) == CheckState.Checked;
						workspaceList.SetItemCheckState(_menuItemIndex, item.OwnChecked ? CheckState.Checked : CheckState.Unchecked);
					}
					break;
				}
			}
			RefreshDerivedState();
		}

		/// <summary>
		/// Banner under the dropdown: the description of the category the preset turns on
		/// (the first enabled entry with a description), then what else it turns on and what it turns off,
		/// category-kind prefixes stripped.
		/// Lists are capped to a few names, with the full lists in the label's tooltip.
		/// </summary>
		private void UpdatePresetBanner(Preset? role)
		{
			Label banner = WorkspaceControl.PresetBannerLabel;
			if (role == null)
			{
				banner.Text = String.Empty;
				_toolTip.SetToolTip(banner, String.Empty);
				return;
			}

			List<WorkspaceSyncCategory> on = new List<WorkspaceSyncCategory>();
			List<WorkspaceSyncCategory> off = new List<WorkspaceSyncCategory>();
			foreach (KeyValuePair<Guid, RoleCategory> pair in role.Categories)
			{
				if (_uniqueIdToCategory.TryGetValue(pair.Key, out WorkspaceSyncCategory? category))
				{
					(pair.Value.Enabled ? on : off).Add(category);
				}
			}

			// "GFP opt-in: Vehicle cosmetics" reads as "Vehicle cosmetics" once the line already says what the list is about.
			static string Short(string name)
			{
				int separator = name.IndexOf(": ", StringComparison.Ordinal);
				return separator > 0 && separator + 2 < name.Length ? name.Substring(separator + 2) : name;
			}

			static string Join(IEnumerable<string> names, int max)
			{
				List<string> list = names.ToList();
				string text = String.Join(", ", list.Take(max));
				return list.Count > max ? $"{text} ({list.Count - max} more)" : text;
			}

			const int MaxNames = 4;
			WorkspaceSyncCategory? main = on.FirstOrDefault(c => !String.IsNullOrWhiteSpace(c.Description));
			List<string> alsoOn = on.Where(c => c != main).Select(c => Short(c.Name)).OrderBy(n => n, StringComparer.OrdinalIgnoreCase).ToList();
			List<string> turnedOff = off.Select(c => Short(c.Name)).OrderBy(n => n, StringComparer.OrdinalIgnoreCase).ToList();

			List<string> lines = new List<string>();
			List<string> fullLines = new List<string>();
			if (main != null)
			{
				lines.Add(main.Description);
				fullLines.Add(main.Description);
			}
			if (alsoOn.Count > 0)
			{
				lines.Add($"Turns on: {Join(alsoOn, MaxNames)}.");
				fullLines.Add($"Turns on: {String.Join(", ", alsoOn)}.");
			}
			if (turnedOff.Count > 0)
			{
				lines.Add($"Turns off: {Join(turnedOff, MaxNames)}.");
				fullLines.Add($"Turns off: {String.Join(", ", turnedOff)}.");
			}
			if (role.Views.Count > 0)
			{
				lines.Add($"Adds {role.Views.Count} custom view line(s).");
				fullLines.Add($"Adds {role.Views.Count} custom view line(s).");
			}
			banner.Text = String.Join("\n", lines);
			_toolTip.SetToolTip(banner, String.Join("\n", fullLines));
		}

		private void SetPresetData(ComboBox presetComboBox, string currentPreset, IEnumerable<string> availablePresets)
		{
			presetComboBox.BeginUpdate();
			presetComboBox.Items.Clear();

			// A blank entry that clears the preset, since a DropDownList cannot otherwise return to "no preset".
			PresetItem noPreset = new PresetItem();
			presetComboBox.Items.Add(noPreset);
			if (String.IsNullOrWhiteSpace(currentPreset))
			{
				presetComboBox.SelectedItem = noPreset;
			}
			foreach (string presetName in availablePresets)
			{
				string suffix = String.Empty;
				if (!String.IsNullOrWhiteSpace(_defaultPreset) && presetName.Equals(_defaultPreset, StringComparison.OrdinalIgnoreCase))
				{
					suffix = "(Default)";
				}

				PresetItem item = new PresetItem()
				{
					Name = presetName,
					Suffix = suffix
				};
				presetComboBox.Items.Add(item);
				int itemWidth = TextRenderer.MeasureText(item.ToString(), presetComboBox.Font).Width + SystemInformation.VerticalScrollBarWidth;
				presetComboBox.DropDownWidth = Math.Max(presetComboBox.DropDownWidth, itemWidth);

				if (presetName.Equals(currentPreset, StringComparison.OrdinalIgnoreCase))
				{
					presetComboBox.SelectedItem = item;
				}
			}

			presetComboBox.EndUpdate();
		}

		private static void SetExcludedCategories(
			CheckedListBox listBox,
			Dictionary<Guid, WorkspaceSyncCategory> uniqueIdToFilter,
			Preset? role,
			Dictionary<Guid, bool> categoryIdToSetting)
		{
			listBox.BeginUpdate();
			listBox.Items.Clear();

			foreach (WorkspaceSyncCategory filter in uniqueIdToFilter.Values)
			{
				if (filter.Hidden)
				{
					continue;
				}

				CheckState state = CheckState.Checked;
				if (!categoryIdToSetting[filter.UniqueId])
				{
					state = CheckState.Unchecked;
				}

				CheckListItem item = new CheckListItem()
				{
					UniqueId = filter.UniqueId,
					CategoryName = filter.Name,
					Locked = false,
					Preset = String.Empty,
					Enabled = filter.Enable,
					Paths = filter.Paths,
					Description = filter.Description
				};

				if (role != null && role.Categories.TryGetValue(filter.UniqueId, out RoleCategory? category))
				{
					item.Preset = role.Name;
					item.Locked = true;
					item.Enabled = category.Enabled;
					state = category.Enabled ? CheckState.Checked : CheckState.Unchecked;
				}

				// Own state is what the user (or the global layer) set, not what the preset shows: it survives preset changes.
				item.OwnChecked = categoryIdToSetting[filter.UniqueId];
				listBox.Items.Add(item, state);
			}

			listBox.EndUpdate();
		}

		private void SetReadonlyFlag(CheckedListBox list, bool isReadOnly)
		{
			if (!_userWorkspaceSettings.ProjectPath.EndsWith(".uefnproject", StringComparison.OrdinalIgnoreCase))
			{
				return;
			}

			foreach (CheckListItem item in list.Items.OfType<CheckListItem>())
			{
				item.IsReadOnly = isReadOnly;
			}
		}

		private void GetSettings(out FilterSettings newGlobalFilter, out FilterSettings newWorkspaceFilter)
		{
			Dictionary<Guid, bool> defaultSyncCategories = WorkspaceSyncCategory.GetDefault(_uniqueIdToCategory.Values);

			newGlobalFilter = new FilterSettings();
			newGlobalFilter.View.AddRange(GlobalControl.GetView());
			newGlobalFilter.AllProjects = GlobalControl.SyncAllProjects.Checked;
			newGlobalFilter.LocalProjects = GlobalControl.SyncLocalProjects.Checked;
			newGlobalFilter.AllProjectsInSln = GlobalControl.IncludeAllProjectsInSolution.Checked;
			newGlobalFilter.UprojectSpecificSln = GlobalControl.GenerateUprojectSpecificSolution.Checked;

			Dictionary<Guid, bool> globalSyncCategories = GetCategorySettings(GlobalControl.CategoriesCheckList, GlobalFilter.GetCategories(), includeLockedItems: false);
			newGlobalFilter.SetCategories(WorkspaceSyncCategory.GetDelta(defaultSyncCategories, globalSyncCategories));

			newWorkspaceFilter = new FilterSettings();
			newWorkspaceFilter.View.AddRange(WorkspaceControl.GetView());
			newWorkspaceFilter.AllProjects = (WorkspaceControl.SyncAllProjects.Checked == newGlobalFilter.AllProjects) ? (bool?)null : WorkspaceControl.SyncAllProjects.Checked;
			newWorkspaceFilter.LocalProjects = (WorkspaceControl.SyncLocalProjects.Checked == newGlobalFilter.LocalProjects) ? (bool?)null : WorkspaceControl.SyncLocalProjects.Checked;
			newWorkspaceFilter.AllProjectsInSln = (WorkspaceControl.IncludeAllProjectsInSolution.Checked == newGlobalFilter.AllProjectsInSln) ? (bool?)null : WorkspaceControl.IncludeAllProjectsInSolution.Checked;
			newWorkspaceFilter.UprojectSpecificSln = (WorkspaceControl.GenerateUprojectSpecificSolution.Checked == newGlobalFilter.UprojectSpecificSln) ? (bool?)null : WorkspaceControl.GenerateUprojectSpecificSolution.Checked;

			// Rows a preset sets are left out of the workspace filter, like the global list above,
			// since the preset overrides both layers at filter time.
			Dictionary<Guid, bool> workspaceSyncCategories = GetCategorySettings(WorkspaceControl.CategoriesCheckList, WorkspaceFilter.GetCategories(), includeLockedItems: false);
			newWorkspaceFilter.SetCategories(WorkspaceSyncCategory.GetDelta(globalSyncCategories, workspaceSyncCategories));
		}

		private Dictionary<Guid, bool> GetCategorySettings(CheckedListBox listBox, IEnumerable<KeyValuePair<Guid, bool>> originalSettings, bool includeLockedItems = true)
		{
			Dictionary<Guid, bool> result = new Dictionary<Guid, bool>();
			for (int idx = 0; idx < listBox.Items.Count; idx++)
			{
				if (listBox.Items[idx] is CheckListItem item)
				{
					if (item.Locked && includeLockedItems == false)
					{
						// The preset owns the display, while the user's own value is what belongs in the saved filter.
						result[item.UniqueId] = item.OwnChecked;
						continue;
					}

					Guid uniqueId = item.UniqueId;
					if (!result.ContainsKey(uniqueId))
					{
						result[uniqueId] = listBox.GetItemCheckState(idx) == CheckState.Checked;
					}
				}
			}
			foreach (KeyValuePair<Guid, bool> originalSetting in originalSettings)
			{
				if (!_uniqueIdToCategory.ContainsKey(originalSetting.Key))
				{
					result[originalSetting.Key] = originalSetting.Value;
				}
			}
			return result;
		}

		// The category list is what grows with the project, so the form takes the working height of the screen
		// and the custom view stays a fixed strip.
		protected override void OnLoad(EventArgs e)
		{
			base.OnLoad(e);
			System.Drawing.Rectangle workingArea = Screen.FromControl(Owner ?? this).WorkingArea;
			int targetHeight = Math.Max(MinimumSize.Height, workingArea.Height - 40);
			if (targetHeight != Height)
			{
				Height = targetHeight;
			}
			Location = new System.Drawing.Point(
				Math.Max(workingArea.Left, workingArea.Left + (workingArea.Width - Width) / 2),
				Math.Max(workingArea.Top, workingArea.Top + (workingArea.Height - Height) / 2));
			const int CustomViewHeight = 200;
			foreach (SplitContainer split in new[] { WorkspaceControl.SplitContainer, GlobalControl.SplitContainer })
			{
				int distance = split.Height - split.SplitterWidth - CustomViewHeight;
				if (distance > split.Panel1MinSize && split.Height - distance - split.SplitterWidth >= split.Panel2MinSize)
				{
					split.SplitterDistance = distance;
				}
			}
		}

		/// <summary>
		/// Validates and captures the dialog state into GlobalFilter / WorkspaceFilter and the preset settings.
		/// Returns false when the user chose not to continue.
		/// </summary>
		private bool TryAcceptSettings()
		{
			GetSettings(out FilterSettings newGlobalFilter, out FilterSettings newWorkspaceFilter);

			if (newGlobalFilter.View.Any(x => x.Contains("//", StringComparison.Ordinal)) || newWorkspaceFilter.View.Any(x => x.Contains("//", StringComparison.Ordinal)))
			{
				if (MessageBox.Show(this, "Custom views should be relative to the stream root (eg. -/Engine/...).\r\n\r\nFull depot paths (eg. //depot/...) will not match any files.\r\n\r\nAre you sure you want to continue?", "Invalid view", MessageBoxButtons.OKCancel) != System.Windows.Forms.DialogResult.OK)
				{
					return false;
				}
			}

			GlobalFilter = newGlobalFilter;
			WorkspaceFilter = newWorkspaceFilter;

			if (WorkspaceControl.SyncBaseContentCheckBox.Checked)
			{
				_userWorkspaceSettings.SyncBaseContent = true;
			}

			if (WorkspaceControl.PresetComboBox.SelectedItem is PresetItem item)
			{
				string preset = item.Name;
				if (!_userProjectSettings.Preset.Equals(preset, StringComparison.OrdinalIgnoreCase))
				{
					_userProjectSettings.Preset = preset;
					_userProjectSettings.PresetSetByUser = true;
				}
				// The workspace copy is kept in step with the project setting, which drives the filter,
				// for tools that read settings.json.
				_userWorkspaceSettings.Preset = preset;
			}
			return true;
		}

		/// <summary>
		/// Opens the tree of what the applied preset (or, without one, the current selection) turns on and off,
		/// what each enabled category pulls in through Requires, and which paths are kept or excluded.
		/// </summary>
		private void InspectButton_Click(object? sender, EventArgs e)
		{
			string presetName = WorkspaceControl.PresetComboBox.SelectedItem is PresetItem selected ? selected.Name : String.Empty;
			Preset? preset = null;
			if (!String.IsNullOrWhiteSpace(presetName))
			{
				_availablePresets.TryGetValue(presetName, out preset);
			}
			Dictionary<Guid, bool> effectiveState = GetCategorySettings(WorkspaceControl.CategoriesCheckList, WorkspaceFilter.GetCategories());
			// A row on through another row's Requires shows Indeterminate, which GetCategorySettings reads as off.
			// The filter has it on.
			for (int idx = 0; idx < WorkspaceControl.CategoriesCheckList.Items.Count; idx++)
			{
				if (WorkspaceControl.CategoriesCheckList.Items[idx] is CheckListItem item && item.RequiredOn)
				{
					effectiveState[item.UniqueId] = true;
				}
			}
			using SyncFilterInspectWindow window = new SyncFilterInspectWindow(_uniqueIdToCategory, presetName, preset, effectiveState);
			window.ShowDialog(this);
		}

		private void OkButton_Click(object sender, EventArgs e)
		{
			if (TryAcceptSettings())
			{
				DialogResult = DialogResult.OK;
			}
		}

		private void SaveAndSyncButton_Click(object sender, EventArgs e)
		{
			if (TryAcceptSettings())
			{
				ApplyRequested = true;
				DialogResult = DialogResult.OK;
			}
		}

		private void CancButton_Click(object sender, EventArgs e)
		{
			DialogResult = DialogResult.Cancel;
		}

		/// <summary>
		/// The sync filter the dialog's current state would produce once saved: base content paths when enabled, then the
		/// combined categories and custom view lines under the selected preset.
		/// These are the lines the sync stage hashes.
		/// </summary>
		private string[] ComputeFilterLines()
		{
			GetSettings(out FilterSettings newGlobalFilter, out FilterSettings newWorkspaceFilter);
			string presetName = WorkspaceControl.PresetComboBox.SelectedItem is PresetItem selected ? selected.Name : _currentPreset;

			List<string> filter = new List<string>();
			if (WorkspaceControl.SyncBaseContentCheckBox.Checked)
			{
				filter.AddRange(_baseContentPaths);
			}
			filter.AddRange(GlobalSettingsFile.GetCombinedSyncFilter(_uniqueIdToCategory, presetName, _availablePresets, newGlobalFilter, newWorkspaceFilter, _perforceSection));
			return filter.ToArray();
		}

		/// <summary>
		/// Says whether the current selection changes the applied sync filter, so a tick that another row already covers
		/// (its classes are on through Requires) does not read as a pending change.
		/// </summary>
		private void UpdateFilterChangeStatus()
		{
			string[] lines = ComputeFilterLines();
			if (lines.SequenceEqual(_appliedFilterLines, StringComparer.Ordinal))
			{
				FilterStatusLabel.Text = "No change to the applied sync filter.";
				return;
			}
			HashSet<string> before = new HashSet<string>(_appliedFilterLines, StringComparer.Ordinal);
			HashSet<string> after = new HashSet<string>(lines, StringComparer.Ordinal);
			int added = after.Count(x => !before.Contains(x));
			int removed = before.Count(x => !after.Contains(x));
			FilterStatusLabel.Text = added + removed > 0
				? $"Sync filter changes: {added} filter line(s) added, {removed} removed."
				: "Sync filter changes: same lines in a different order.";
		}

		private void ShowCombinedView_Click(object sender, EventArgs e)
		{
			List<string> filter = ComputeFilterLines().ToList();
			if (filter.Count == 0)
			{
				filter.Add("All files will be synced.");
			}

#pragma warning disable CA2000 // Dispose objects before losing scope
			CombinedViewsWindow combinedViewsWindow = new CombinedViewsWindow(filter);
#pragma warning restore CA2000

			combinedViewsWindow.FormBorderStyle = FormBorderStyle.FixedDialog;
			combinedViewsWindow.ShowDialog();
		}
	}
}
