// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Drawing;
using System.Linq;
using System.Text;
using System.Windows.Forms;
using UnrealGameSync.Controls;

namespace UnrealGameSync
{
	/// <summary>
	/// Shows the chain behind the current category selection: what the applied preset turns on and off,
	/// what the user changed on top of it, what each enabled category also turns on through Requires (transitively),
	/// and which paths end up included or excluded.
	/// Answers "why is X synced or excluded" without reading the config files.
	/// Hidden categories are an implementation detail of the config that emitted them
	/// (content is partitioned into groups so unions of categories work), so by default their paths are folded
	/// into the nearest visible category and only "Show generator groups" renders them as nodes.
	/// </summary>
	class SyncFilterInspectWindow : ThemedForm
	{
		/// <summary>What one node shows for a category: its paths (own, plus folded hidden groups when enabled), the
		/// visible categories it requires, and the hidden groups it folded (their names and descriptions feed the filter).</summary>
		private sealed class CategoryView
		{
			public List<string> Paths { get; } = new List<string>();
			public List<WorkspaceSyncCategory> Required { get; } = new List<WorkspaceSyncCategory>();
			public List<string> FoldedTexts { get; } = new List<string>();
			public int FoldedGroups { get; set; }
			public List<Guid> UnknownIds { get; } = new List<Guid>();
		}

		private sealed record Decision(WorkspaceSyncCategory Category, bool Enabled, bool FromPreset);

		private readonly Dictionary<Guid, WorkspaceSyncCategory> _categories;
		private readonly string _presetName;
		private readonly Preset? _preset;
		private readonly Dictionary<Guid, bool> _effectiveState;

		private readonly TextBoxWithCueBanner _filterBox = new TextBoxWithCueBanner();
		private readonly TreeView _tree = new TreeView();
		private readonly CheckBox _showHiddenBox = new CheckBox();
		private readonly DimmedLabel _summaryLabel = new DimmedLabel();
		private readonly Button _copyButton = new Button();
		private readonly Button _closeButton = new Button();
		private readonly ToolTip _toolTip = new ToolTip();
		private readonly System.Windows.Forms.Timer _filterTimer = new System.Windows.Forms.Timer();

		public SyncFilterInspectWindow(Dictionary<Guid, WorkspaceSyncCategory> categories, string presetName, Preset? preset, Dictionary<Guid, bool> effectiveState)
		{
			_categories = categories;
			_presetName = presetName;
			_preset = preset;
			_effectiveState = effectiveState;

			Text = "Inspect Sync Filter";
			Font = new Font("Segoe UI", 8.25F, FontStyle.Regular, GraphicsUnit.Point, ((byte)(0)));
			StartPosition = FormStartPosition.Manual;
			ClientSize = new Size(900, 700);
			MinimumSize = new Size(520, 360);
			ShowInTaskbar = false;
			MinimizeBox = false;

			TableLayoutPanel layout = new TableLayoutPanel();
			layout.Dock = DockStyle.Fill;
			layout.Padding = new Padding(10);
			layout.ColumnCount = 1;
			layout.RowCount = 3;
			layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));
			layout.RowStyles.Add(new RowStyle(SizeType.Percent, 100.0f));
			layout.RowStyles.Add(new RowStyle(SizeType.AutoSize));

			// The filter is what people type into first, so it gets the top row and the full width.
			_filterBox.CueBanner = "Filter by category, plugin or path (e.g. BRCosmetics)";
			_filterBox.Dock = DockStyle.Fill;
			_filterBox.Margin = new Padding(3, 3, 3, 8);
			_filterBox.TextChanged += (sender, args) =>
			{
				_filterTimer.Stop();
				_filterTimer.Start();
			};
			layout.Controls.Add(_filterBox, 0, 0);

			_tree.Dock = DockStyle.Fill;
			_tree.HideSelection = false;
			_tree.FullRowSelect = true;
			_tree.Indent = 16;
			_tree.ItemHeight = Font.Height + 4;
			_tree.ShowNodeToolTips = true;
			_tree.BorderStyle = BorderStyle.FixedSingle;
			layout.Controls.Add(_tree, 0, 1);

			TableLayoutPanel bottom = new TableLayoutPanel();
			bottom.AutoSize = true;
			bottom.Dock = DockStyle.Fill;
			bottom.Margin = new Padding(0, 8, 0, 0);
			bottom.ColumnCount = 3;
			bottom.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
			bottom.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100.0f));
			bottom.ColumnStyles.Add(new ColumnStyle(SizeType.AutoSize));
			bottom.RowCount = 1;
			bottom.RowStyles.Add(new RowStyle(SizeType.AutoSize));

			_showHiddenBox.Text = "Show generator groups (debugging)";
			_showHiddenBox.AutoSize = true;
			_showHiddenBox.Checked = false;
			_showHiddenBox.Anchor = AnchorStyles.Left;
			_showHiddenBox.Margin = new Padding(3, 6, 12, 3);
			_showHiddenBox.CheckedChanged += (sender, args) => Rebuild();
			_toolTip.SetToolTip(_showHiddenBox, "Hidden content groups are folded into the category that requires them. Check this to see them as their own nodes, with their config names.");
			bottom.Controls.Add(_showHiddenBox, 0, 0);

			_summaryLabel.AutoSize = true;
			_summaryLabel.Anchor = AnchorStyles.Left | AnchorStyles.Right;
			_summaryLabel.TextAlign = ContentAlignment.MiddleLeft;
			_summaryLabel.UseMnemonic = false;
			_summaryLabel.Margin = new Padding(3, 8, 3, 3);
			bottom.Controls.Add(_summaryLabel, 1, 0);

			FlowLayoutPanel buttons = new FlowLayoutPanel();
			buttons.FlowDirection = FlowDirection.LeftToRight;
			buttons.AutoSize = true;
			buttons.WrapContents = false;
			buttons.Anchor = AnchorStyles.Right;
			buttons.Margin = new Padding(0);
			_copyButton.Text = "Copy as text";
			_copyButton.AutoSize = true;
			_copyButton.Padding = new Padding(10, 0, 10, 0);
			_copyButton.Click += CopyButton_Click;
			_closeButton.Text = "Close";
			_closeButton.AutoSize = true;
			_closeButton.Padding = new Padding(10, 0, 10, 0);
			_closeButton.Click += (sender, args) => Close();
			buttons.Controls.Add(_copyButton);
			buttons.Controls.Add(_closeButton);
			bottom.Controls.Add(buttons, 2, 0);
			layout.Controls.Add(bottom, 0, 2);

			Controls.Add(layout);
			// Esc closes, and Enter in the filter box must not, so there is no accept button.
			CancelButton = _closeButton;
			AcceptButton = null;

			_filterTimer.Interval = 250;
			_filterTimer.Tick += (sender, args) =>
			{
				_filterTimer.Stop();
				Rebuild();
			};

			Rebuild();
		}

		protected override void OnLoad(EventArgs e)
		{
			base.OnLoad(e);
			// Open a bit smaller than the owning Sync Filter dialog and offset from its corner,
			// so the list stays partly visible behind.
			if (Owner != null)
			{
				Rectangle workingArea = Screen.FromControl(Owner).WorkingArea;
				Size size = new Size(Math.Max(MinimumSize.Width, Math.Min(Width, Owner.Width - 80)), Math.Max(MinimumSize.Height, Math.Min(Height, Owner.Height - 80)));
				Point location = new Point(Owner.Left + 40, Owner.Top + 40);
				location.X = Math.Max(workingArea.Left, Math.Min(location.X, workingArea.Right - size.Width));
				location.Y = Math.Max(workingArea.Top, Math.Min(location.Y, workingArea.Bottom - size.Height));
				Size = size;
				Location = location;
			}
		}

		protected override void OnHandleCreated(EventArgs e)
		{
			base.OnHandleCreated(e);
			// TreeView is not one of the controls the theme manager restyles, so give it the input colours the lists use.
			_tree.BackColor = Theme.InputBackgroundColor;
			_tree.ForeColor = Theme.TextColor;
			_tree.LineColor = Theme.DimmedText;
		}

		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				_filterTimer.Dispose();
				_toolTip.Dispose();
				_filterBox.Dispose();
				_tree.Dispose();
				_showHiddenBox.Dispose();
				_summaryLabel.Dispose();
				_copyButton.Dispose();
				_closeButton.Dispose();
			}
			base.Dispose(disposing);
		}

		private bool ShowHidden => _showHiddenBox.Checked;

		private void Rebuild()
		{
			string filter = _filterBox.Text.Trim();
			bool filtering = filter.Length > 0;

			List<Decision> decisions = GetDecisions();

			// A disabled category excludes its own paths, and its Requires do not apply, so nothing is folded into it.
			HashSet<string> excludedPaths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (Decision decision in decisions)
			{
				if (!decision.Enabled)
				{
					excludedPaths.UnionWith(decision.Category.Paths);
				}
			}

			_tree.BeginUpdate();
			_tree.Nodes.Clear();

			TreeNode root = new TreeNode(_preset != null ? $"Current selection (preset \"{_presetName}\")" : "Current selection (no preset)");
			List<TreeNode> toExpand = new List<TreeNode> { root };

			if (_preset != null)
			{
				TreeNode presetGroup = new TreeNode($"From preset \"{_presetName}\"");
				TreeNode ownGroup = new TreeNode("Your changes");
				AddDecisionGroups(presetGroup, decisions.Where(d => d.FromPreset).ToList(), filter, toExpand);
				AddDecisionGroups(ownGroup, decisions.Where(d => !d.FromPreset).ToList(), filter, toExpand);
				if (presetGroup.Nodes.Count > 0 || !filtering)
				{
					root.Nodes.Add(presetGroup);
					toExpand.Add(presetGroup);
				}
				if (ownGroup.Nodes.Count == 0 && !filtering)
				{
					ownGroup.Nodes.Add(new TreeNode("None beyond the preset; every other row is at its All Workspaces value or config default."));
				}
				if (ownGroup.Nodes.Count > 0)
				{
					root.Nodes.Add(ownGroup);
					toExpand.Add(ownGroup);
				}
			}
			else
			{
				AddDecisionGroups(root, decisions, filter, toExpand);
				if (decisions.Count == 0)
				{
					root.Nodes.Add(new TreeNode("Nothing differs from the config defaults; every category is at its default state."));
				}
			}
			_tree.Nodes.Add(root);

			if (filtering)
			{
				_tree.ExpandAll();
			}
			else
			{
				foreach (TreeNode node in toExpand)
				{
					node.Expand();
				}
			}
			_tree.EndUpdate();

			int on = decisions.Count(x => x.Enabled);
			int off = decisions.Count - on;
			_summaryLabel.Text = $"{on} {(on == 1 ? "category" : "categories")} on, {off} off; {excludedPaths.Count:N0} {(excludedPaths.Count == 1 ? "path" : "paths")} excluded by the disabled categories."
				+ (filtering ? $"  Showing only entries matching \"{filter}\"." : String.Empty);
		}

		/// <summary>Adds "Turned on" / "Turned off" groups for the given decisions under a parent, respecting the filter.</summary>
		private void AddDecisionGroups(TreeNode parent, List<Decision> decisions, string filter, List<TreeNode> toExpand)
		{
			bool filtering = filter.Length > 0;
			TreeNode onGroup = new TreeNode("Turned on");
			TreeNode offGroup = new TreeNode("Turned off");
			foreach (Decision decision in decisions.OrderBy(x => DisplayName(x.Category), StringComparer.OrdinalIgnoreCase))
			{
				HashSet<Guid> shown = new HashSet<Guid>();
				bool matched = false;
				TreeNode? node = BuildNode(decision.Category, decision.Enabled, isDecision: true, shown, filter, ref matched);
				if (node != null)
				{
					(decision.Enabled ? onGroup : offGroup).Nodes.Add(node);
				}
			}
			if (onGroup.Nodes.Count > 0 || (!filtering && decisions.Count > 0))
			{
				parent.Nodes.Add(onGroup);
				toExpand.Add(onGroup);
			}
			if (offGroup.Nodes.Count > 0 || (!filtering && decisions.Count > 0))
			{
				parent.Nodes.Add(offGroup);
				toExpand.Add(offGroup);
			}
		}

		/// <summary>
		/// The categories the tree is about: the applied preset's own entries, plus every other category whose effective
		/// state differs from its config default (the user's own decisions rather than dozens of untouched stock rows).
		/// </summary>
		private List<Decision> GetDecisions()
		{
			List<Decision> decisions = new List<Decision>();
			HashSet<Guid> presetIds = new HashSet<Guid>();
			if (_preset != null)
			{
				foreach (KeyValuePair<Guid, RoleCategory> pair in _preset.Categories)
				{
					if (_categories.TryGetValue(pair.Key, out WorkspaceSyncCategory? category))
					{
						decisions.Add(new Decision(category, pair.Value.Enabled, FromPreset: true));
						presetIds.Add(pair.Key);
					}
				}
			}
			foreach (WorkspaceSyncCategory category in _categories.Values)
			{
				if (!presetIds.Contains(category.UniqueId) && _effectiveState.TryGetValue(category.UniqueId, out bool enabled) && enabled != category.Enable)
				{
					decisions.Add(new Decision(category, enabled, FromPreset: false));
				}
			}
			return decisions;
		}

		/// <summary>
		/// What a category node covers.
		/// Folded mode: its own paths plus the paths of every hidden group reached through Requires
		/// without crossing a visible category, with the visible categories found on the way as its Required list.
		/// Show-hidden mode: own paths only, every direct Requires entry as Required.
		/// </summary>
		private CategoryView BuildView(WorkspaceSyncCategory category, bool followRequires)
		{
			CategoryView view = new CategoryView();
			view.Paths.AddRange(category.Paths);
			if (!followRequires)
			{
				return view;
			}

			if (ShowHidden)
			{
				foreach (Guid id in category.Requires)
				{
					if (_categories.TryGetValue(id, out WorkspaceSyncCategory? required))
					{
						view.Required.Add(required);
					}
					else
					{
						view.UnknownIds.Add(id);
					}
				}
				return view;
			}

			HashSet<Guid> visited = new HashSet<Guid> { category.UniqueId };
			Stack<WorkspaceSyncCategory> pending = new Stack<WorkspaceSyncCategory>();
			pending.Push(category);
			HashSet<string> paths = new HashSet<string>(view.Paths, StringComparer.OrdinalIgnoreCase);
			while (pending.Count > 0)
			{
				WorkspaceSyncCategory current = pending.Pop();
				foreach (Guid id in current.Requires)
				{
					if (!visited.Add(id))
					{
						continue;
					}
					if (!_categories.TryGetValue(id, out WorkspaceSyncCategory? required))
					{
						view.UnknownIds.Add(id);
					}
					else if (required.Hidden)
					{
						view.FoldedGroups++;
						view.FoldedTexts.Add(required.Name);
						if (!String.IsNullOrWhiteSpace(required.Description))
						{
							view.FoldedTexts.Add(required.Description);
						}
						foreach (string path in required.Paths)
						{
							if (paths.Add(path))
							{
								view.Paths.Add(path);
							}
						}
						pending.Push(required);
					}
					else
					{
						view.Required.Add(required);
					}
				}
			}
			return view;
		}

		/// <summary>
		/// Node for a category: a decision ("[on] Name" / "[off] Name") or a required category ("Name").
		/// Children in the order people look for them: plugins, paths, what it also turns on, conflicts, description, config name.
		/// Returns null when a filter is active and nothing under the node matches.
		/// </summary>
		private TreeNode? BuildNode(WorkspaceSyncCategory category, bool enabled, bool isDecision, HashSet<Guid> shown, string filter, ref bool anyMatch)
		{
			bool filtering = filter.Length > 0;
			shown.Add(category.UniqueId);

			string display = DisplayName(category) + (category.Hidden ? " (hidden)" : String.Empty);
			TreeNode node = new TreeNode(isDecision ? $"[{(enabled ? "on" : "off")}] {display}" : display);
			node.ToolTipText = String.IsNullOrWhiteSpace(category.Description) ? $"{category.Paths.Count:N0} paths" : category.Description;

			CategoryView view = BuildView(category, followRequires: enabled);
			bool selfMatches = Matches(category.Name, filter) || Matches(category.Description, filter) || view.FoldedTexts.Any(text => Matches(text, filter));
			bool childMatches = false;

			if (view.Paths.Count > 0)
			{
				List<string> paths = filtering ? view.Paths.Where(p => Matches(p, filter)).ToList() : view.Paths;
				if (paths.Count > 0)
				{
					childMatches |= filtering;
					TreeNode? pluginsNode = BuildPluginsNode(paths);
					if (pluginsNode != null)
					{
						node.Nodes.Add(pluginsNode);
					}
					string verb = enabled ? "included" : "excluded";
					TreeNode pathsNode = new TreeNode(filtering ? $"Paths {verb} ({paths.Count:N0} of {view.Paths.Count:N0} match)" : $"Paths {verb} ({view.Paths.Count:N0})");
					if (view.FoldedGroups > 0)
					{
						pathsNode.ToolTipText = $"Includes the paths of {view.FoldedGroups:N0} hidden content {(view.FoldedGroups == 1 ? "group" : "groups")} this category requires.";
					}
					foreach (string path in paths)
					{
						pathsNode.Nodes.Add(new TreeNode(path));
					}
					node.Nodes.Add(pathsNode);
				}
			}

			if (view.Required.Count > 0 || view.UnknownIds.Count > 0)
			{
				TreeNode requiresGroup = new TreeNode("Also turns on");
				foreach (WorkspaceSyncCategory required in view.Required.OrderBy(DisplayName, StringComparer.OrdinalIgnoreCase))
				{
					if (!shown.Add(required.UniqueId))
					{
						bool repeatMatches = Matches(required.Name, filter) || Matches(required.Description, filter);
						if (!filtering || repeatMatches)
						{
							requiresGroup.Nodes.Add(new TreeNode($"{DisplayName(required)}{(required.Hidden ? " (hidden)" : String.Empty)} (shown above)"));
							childMatches |= repeatMatches;
						}
						continue;
					}
					shown.Remove(required.UniqueId); // BuildNode adds it again; keeps the bookkeeping in one place
					TreeNode? requiredNode = BuildNode(required, enabled: true, isDecision: false, shown, filter, ref childMatches);
					if (requiredNode != null)
					{
						requiresGroup.Nodes.Add(requiredNode);
					}
				}
				if (!filtering)
				{
					foreach (Guid unknown in view.UnknownIds)
					{
						requiresGroup.Nodes.Add(new TreeNode($"{unknown} (not defined in this project's config)"));
					}
				}
				if (requiresGroup.Nodes.Count > 0)
				{
					requiresGroup.Text = $"Also turns on ({CountCategoryNodes(requiresGroup)})";
					node.Nodes.Add(requiresGroup);
				}
			}

			if (isDecision && category.Conflicts.Count > 0)
			{
				string names = String.Join(", ", category.Conflicts.Select(NameOf).OrderBy(n => n, StringComparer.OrdinalIgnoreCase));
				node.Nodes.Add(new TreeNode($"Conflicts with: {names}"));
			}
			if (category.Hidden && !String.IsNullOrWhiteSpace(category.Description))
			{
				node.Nodes.Add(new TreeNode($"Config name: {category.Name}"));
			}
			else if (!String.IsNullOrWhiteSpace(category.Description))
			{
				node.Nodes.Add(new TreeNode($"Description: {category.Description}"));
			}

			if (filtering && !selfMatches && !childMatches)
			{
				return null;
			}
			anyMatch |= selfMatches || childMatches;
			return node;
		}

		/// <summary>Hidden categories carry generated names, so their Description is what a person can read.</summary>
		private static string DisplayName(WorkspaceSyncCategory category)
		{
			return category.Hidden && !String.IsNullOrWhiteSpace(category.Description) ? category.Description : category.Name;
		}

		/// <summary>Plugin names behind paths shaped like /.../&lt;Plugin&gt;/Content/...: the segment before /Content/.</summary>
		private static List<string> PluginNames(IEnumerable<string> paths)
		{
			HashSet<string> names = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (string path in paths)
			{
				int contentIndex = path.IndexOf("/Content/", StringComparison.OrdinalIgnoreCase);
				if (contentIndex <= 0)
				{
					continue;
				}
				string owner = path.Substring(0, contentIndex);
				int slash = owner.LastIndexOf('/');
				string name = slash >= 0 ? owner.Substring(slash + 1) : owner;
				if (name.Length > 0)
				{
					names.Add(name);
				}
			}
			return names.OrderBy(n => n, StringComparer.OrdinalIgnoreCase).ToList();
		}

		private static TreeNode? BuildPluginsNode(IReadOnlyList<string> paths)
		{
			List<string> plugins = PluginNames(paths);
			if (plugins.Count == 0)
			{
				return null;
			}
			TreeNode node = new TreeNode($"Plugins ({plugins.Count:N0})");
			foreach (string plugin in plugins)
			{
				node.Nodes.Add(new TreeNode(plugin));
			}
			return node;
		}

		private string NameOf(Guid id)
		{
			return _categories.TryGetValue(id, out WorkspaceSyncCategory? category) ? DisplayName(category) : id.ToString();
		}

		private static bool Matches(string? text, string filter)
		{
			return filter.Length > 0 && !String.IsNullOrEmpty(text) && text.Contains(filter, StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>Counts category nodes under an "Also turns on" group at any depth, skipping the informational children.</summary>
		private static int CountCategoryNodes(TreeNode group)
		{
			int count = 0;
			foreach (TreeNode child in group.Nodes)
			{
				if (child.Text.StartsWith("Also turns on", StringComparison.Ordinal))
				{
					count += CountCategoryNodes(child); // nested group: count what is inside, not the group itself
				}
				else if (IsCategoryNode(child))
				{
					count += 1 + CountCategoryNodes(child);
				}
			}
			return count;
		}

		private static bool IsCategoryNode(TreeNode node)
		{
			return !node.Text.StartsWith("Description:", StringComparison.Ordinal)
				&& !node.Text.StartsWith("Config name:", StringComparison.Ordinal)
				&& !node.Text.StartsWith("Conflicts with:", StringComparison.Ordinal)
				&& !node.Text.StartsWith("Plugins (", StringComparison.Ordinal)
				&& !node.Text.StartsWith("Paths ", StringComparison.Ordinal)
				&& !node.Text.StartsWith("Also turns on", StringComparison.Ordinal)
				&& !node.Text.EndsWith("(shown above)", StringComparison.Ordinal)
				&& !node.Text.EndsWith("(not defined in this project's config)", StringComparison.Ordinal);
		}

		private void CopyButton_Click(object? sender, EventArgs e)
		{
			StringBuilder text = new StringBuilder();
			foreach (TreeNode node in _tree.Nodes)
			{
				AppendNode(text, node, 0);
			}
			try
			{
				Clipboard.SetText(text.ToString());
			}
			catch (Exception ex)
			{
				MessageBox.Show(this, $"Could not copy to the clipboard: {ex.Message}", "Inspect Sync Filter", MessageBoxButtons.OK, MessageBoxIcon.Warning);
			}
		}

		private static void AppendNode(StringBuilder text, TreeNode node, int depth)
		{
			text.Append(' ', depth * 2).Append(node.Text).Append(Environment.NewLine);
			foreach (TreeNode child in node.Nodes)
			{
				AppendNode(text, child, depth + 1);
			}
		}
	}
}
