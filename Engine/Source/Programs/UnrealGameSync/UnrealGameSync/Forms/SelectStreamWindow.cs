// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Data;
using System.Diagnostics.CodeAnalysis;
using System.Drawing;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using EpicGames.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealGameSync
{
	partial class SelectStreamWindow : ThemedForm
	{
		static class EnumerateStreamsTask
		{
			public static async Task<List<StreamsRecord>> RunAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
			{
				return await perforce.GetStreamsAsync(null, cancellationToken);
			}
		}

		class StreamNode
		{
			public string Stream;
			public string Name;
			public string? Parent;
			public StreamsRecord? Record;
			public List<StreamNode> ChildNodes = new List<StreamNode>();

			public StreamNode(StreamsRecord record)
				: this(record.Stream, record.Name, record.Parent, record)
			{
			}

			private StreamNode(string stream, string name, string? parent, StreamsRecord? record)
			{
				Stream = stream;
				Name = name;
				Parent = parent;
				Record = record;
			}

			// Whether this node stands in for a stream that the user doesn't have permission to read
			public bool IsPlaceholder => Record == null;

			// Creates a node standing in for a stream that the user doesn't have permission to read.
			// We fall back to the last part of its depot path
			public static StreamNode CreatePlaceholder(string stream)
			{
				return new StreamNode(stream, GetStreamLeafName(stream), null, null);
			}

			public StreamNode CloneWithoutChildren()
			{
				return new StreamNode(Stream, Name, Parent, Record);
			}

			public void Sort()
			{
				ChildNodes = ChildNodes.OrderBy(x => x.Name).ToList();
				foreach (StreamNode childNode in ChildNodes)
				{
					childNode.Sort();
				}
			}
		}

		class StreamDepot
		{
			public string Name;
			public List<StreamNode> RootNodes = new List<StreamNode>();

			public StreamDepot(string name)
			{
				Name = name;
			}

			public void Sort()
			{
				RootNodes = RootNodes.OrderBy(x => x.Name).ToList();
				foreach (StreamNode rootNode in RootNodes)
				{
					rootNode.Sort();
				}
			}
		}

		private string? _selectedStream;
		private readonly List<StreamDepot> _depots = new List<StreamDepot>();

		private SelectStreamWindow(List<StreamsRecord> streams, string? streamName)
		{
			InitializeComponent();
			Font = new System.Drawing.Font("Segoe UI", 8.25F, System.Drawing.FontStyle.Regular, System.Drawing.GraphicsUnit.Point, ((byte)(0)));

			_selectedStream = streamName;

			// Set up the image list
			ImageList perforceImageList = new ImageList();
			perforceImageList.ImageSize = new Size(16, 16);
			perforceImageList.ColorDepth = ColorDepth.Depth32Bit;
			perforceImageList.Images.AddStrip(Properties.Resources.Perforce);
			StreamsTreeView.ImageList = perforceImageList;
			StreamsTreeView.ShowNodeToolTips = true;

			// Build a map of stream names to their nodes
			Dictionary<string, StreamNode> identifierToNode = new Dictionary<string, StreamNode>(StringComparer.InvariantCultureIgnoreCase);
			foreach (StreamsRecord stream in streams)
			{
				if (stream.Stream != null && stream.Name != null)
				{
					identifierToNode[stream.Stream] = new StreamNode(stream);
				}
			}

			// Create placeholder nodes to represent the parent streams we don't have access to, 
			// so we can still access any child streams we do have permission to access
			if (DeploymentSettings.Instance.ShowStreamsWithRestrictedParents)
			{
				foreach (StreamNode node in identifierToNode.Values.ToArray())
				{
					string? parentStream = node.Parent;
					if (!String.IsNullOrEmpty(parentStream) && !parentStream.Equals("none", StringComparison.OrdinalIgnoreCase) && !identifierToNode.ContainsKey(parentStream)
						&& !IsRestrictedStream(node.Stream))
					{
						identifierToNode[parentStream] = StreamNode.CreatePlaceholder(parentStream);
					}
				}
			}

			// Create all the depots
			Dictionary<string, StreamDepot> nameToDepot = new Dictionary<string, StreamDepot>(StringComparer.InvariantCultureIgnoreCase);
			foreach (StreamNode node in identifierToNode.Values)
			{
				if (node.Parent == null || node.Parent.Equals("none", StringComparison.OrdinalIgnoreCase))
				{
					string? depotName;
					if (PerforceUtils.TryGetDepotName(node.Stream, out depotName))
					{
						StreamDepot? depot;
						if (!nameToDepot.TryGetValue(depotName, out depot))
						{
							depot = new StreamDepot(depotName);
							nameToDepot.Add(depotName, depot);
						}
						depot.RootNodes.Add(node);
					}
				}
				else
				{
					StreamNode? parentNode;
					if (identifierToNode.TryGetValue(node.Parent, out parentNode))
					{
						parentNode.ChildNodes.Add(node);
					}
				}
			}

			// Sort the tree
			_depots = nameToDepot.Values.OrderBy(x => x.Name).ToList();
			foreach (StreamDepot depot in _depots)
			{
				depot.Sort();
			}

			// Update the contents of the tree
			PopulateTree();
			UpdateOkButton();
		}

		private static void GetExpandedNodes(TreeNodeCollection nodes, List<TreeNode> expandedNodes)
		{
			foreach (TreeNode? node in nodes)
			{
				if (node != null)
				{
					expandedNodes.Add(node);
					if (node.IsExpanded)
					{
						GetExpandedNodes(node.Nodes, expandedNodes);
					}
				}
			}
		}

		private void MoveSelection(int delta)
		{
			if (StreamsTreeView.SelectedNode != null)
			{
				List<TreeNode> expandedNodes = new List<TreeNode>();
				GetExpandedNodes(StreamsTreeView.Nodes, expandedNodes);

				int idx = expandedNodes.IndexOf(StreamsTreeView.SelectedNode);
				if (idx != -1)
				{
					int nextIdx = idx + delta;
					if (nextIdx < 0)
					{
						nextIdx = 0;
					}
					if (nextIdx >= expandedNodes.Count)
					{
						nextIdx = expandedNodes.Count - 1;
					}
					StreamsTreeView.SelectedNode = expandedNodes[nextIdx];
				}
			}
		}

		protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
		{
			if (keyData == Keys.Up)
			{
				MoveSelection(-1);
				return true;
			}
			else if (keyData == Keys.Down)
			{
				MoveSelection(+1);
				return true;
			}
			return base.ProcessCmdKey(ref msg, keyData);
		}

		// Get the last part of a stream's depot path
		private static string GetStreamLeafName(string stream)
		{
			int index = stream.LastIndexOf('/');
			if (index == -1 || index == stream.Length - 1)
			{
				return stream;
			}
			return stream.Substring(index + 1);
		}

		// Check whether this is a restricted stream which we should never create placeholder parent nodes for.
		// This is used when ShowStreamsWithRestrictedParents is set.
		private static bool IsRestrictedStream(string stream)
		{
			string name = GetStreamLeafName(stream);
			return DeploymentSettings.Instance.StreamPrefixesToExcludeWhenParentRestricted.Any(x => name.StartsWith(x, StringComparison.OrdinalIgnoreCase));
		}

		private static bool IncludeNodeInFilter(StreamNode node, string[] filter)
		{
			return filter.All(x => node.Stream.Contains(x, StringComparison.InvariantCultureIgnoreCase) || node.Name.Contains(x, StringComparison.InvariantCultureIgnoreCase));
		}

		private static bool TryFilterTree(StreamNode node, string[] filter, [NotNullWhen(true)] out StreamNode? newNode)
		{
			StreamNode filteredNode = node.CloneWithoutChildren();
			foreach (StreamNode childNode in node.ChildNodes)
			{
				StreamNode? filteredChildNode;
				if (TryFilterTree(childNode, filter, out filteredChildNode))
				{
					filteredNode.ChildNodes.Add(filteredChildNode);
				}
			}

			if (filteredNode.ChildNodes.Count > 0 || IncludeNodeInFilter(filteredNode, filter))
			{
				newNode = filteredNode;
				return true;
			}
			else
			{
				newNode = null;
				return false;
			}
		}

		private void PopulateTree()
		{
			StreamsTreeView.BeginUpdate();
			StreamsTreeView.Nodes.Clear();

			string[] filter = FilterTextBox.Text.Split(new char[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);

			List<StreamDepot> filteredDepots = _depots;
			if (filter.Length > 0)
			{
				filteredDepots = new List<StreamDepot>();
				foreach (StreamDepot depot in _depots)
				{
					StreamDepot filteredDepot = new StreamDepot(depot.Name);
					foreach (StreamNode rootNode in depot.RootNodes)
					{
						StreamNode? filteredRootNode;
						if (TryFilterTree(rootNode, filter, out filteredRootNode))
						{
							filteredDepot.RootNodes.Add(filteredRootNode);
						}
					}
					if (filteredDepot.RootNodes.Count > 0)
					{
						filteredDepots.Add(filteredDepot);
					}
				}
			}

			bool expandAll = filter.Length > 0;
			foreach (StreamDepot depot in filteredDepots)
			{
				TreeNode depotTreeNode = new TreeNode(depot.Name);
				depotTreeNode.ImageIndex = 1;
				depotTreeNode.SelectedImageIndex = 1;
				StreamsTreeView.Nodes.Add(depotTreeNode);

				bool expand = expandAll;
				foreach (StreamNode rootNode in depot.RootNodes)
				{
					expand |= AddStreamNodeToTree(rootNode, filter, depotTreeNode, expandAll);
				}
				if (expand)
				{
					depotTreeNode.Expand();
				}
			}

			if (StreamsTreeView.SelectedNode == null && filter.Length > 0 && StreamsTreeView.Nodes.Count > 0)
			{
				for (TreeNode node = StreamsTreeView.Nodes[0]; ; node = node.Nodes[0])
				{
					StreamNode? stream = node.Tag as StreamNode;
					if (stream != null && !stream.IsPlaceholder && IncludeNodeInFilter(stream, filter))
					{
						StreamsTreeView.SelectedNode = node;
						break;
					}
					if (node.Nodes.Count == 0)
					{
						break;
					}
				}
			}

			if (StreamsTreeView.SelectedNode != null)
			{
				StreamsTreeView.SelectedNode.EnsureVisible();
			}
			else if (StreamsTreeView.Nodes.Count > 0)
			{
				StreamsTreeView.Nodes[0].EnsureVisible();
			}
			StreamsTreeView.EndUpdate();

			UpdateOkButton();
		}

		private bool AddStreamNodeToTree(StreamNode stream, string[] filter, TreeNode parentTreeNode, bool expandAll)
		{
			TreeNode streamTreeNode = new TreeNode(stream.Name);
			streamTreeNode.ImageIndex = 0;
			streamTreeNode.SelectedImageIndex = 0;
			streamTreeNode.Tag = stream;
			if (stream.IsPlaceholder)
			{
				// Dim it and explain why it can't be picked; it only exists to host the streams underneath it
				streamTreeNode.ForeColor = Theme.DimmedText;
				streamTreeNode.ToolTipText = String.Format("{0}\nYou do not have permission to read this stream.", stream.Stream);
			}
			parentTreeNode.Nodes.Add(streamTreeNode);

			if (stream.Stream == _selectedStream && IncludeNodeInFilter(stream, filter))
			{
				StreamsTreeView.SelectedNode = streamTreeNode;
			}

			bool expand = expandAll;
			foreach (StreamNode childNode in stream.ChildNodes)
			{
				expand |= AddStreamNodeToTree(childNode, filter, streamTreeNode, expandAll);
			}
			if (expand)
			{
				streamTreeNode.Expand();
			}
			return expand || (_selectedStream == stream.Stream);
		}

		public static bool ShowModal(IWin32Window owner, IPerforceSettings perforce, string? streamName, IServiceProvider serviceProvider, [NotNullWhen(true)] out string? newStreamName)
		{
			ILogger logger = serviceProvider.GetRequiredService<ILogger<SelectStreamWindow>>();

			ModalTask<List<StreamsRecord>>? streamsTask = PerforceModalTask.Execute(owner, "Finding streams", "Finding streams, please wait...", perforce, EnumerateStreamsTask.RunAsync, logger);
			if (streamsTask == null || !streamsTask.Succeeded)
			{
				newStreamName = null;
				return false;
			}

			using SelectStreamWindow selectStream = new SelectStreamWindow(streamsTask.Result, streamName);
			if (selectStream.ShowDialog(owner) == DialogResult.OK && selectStream._selectedStream != null)
			{
				newStreamName = selectStream._selectedStream;
				return true;
			}
			else
			{
				newStreamName = null;
				return false;
			}
		}

		private void FilterTextBox_TextChanged(object sender, EventArgs e)
		{
			PopulateTree();
		}

		private void UpdateOkButton()
		{
			OkBtn.Enabled = (GetSelectedStream() != null);
		}

		private string? GetSelectedStream()
		{
			string? newSelectedStream = null;
			if (StreamsTreeView.SelectedNode != null)
			{
				// Placeholders stand in for streams the user can't read, so they aren't valid selections
				if (StreamsTreeView.SelectedNode.Tag is StreamNode streamNode && !streamNode.IsPlaceholder)
				{
					newSelectedStream = streamNode.Stream;
				}
			}
			return newSelectedStream;
		}

		private void UpdateSelectedStream()
		{
			_selectedStream = GetSelectedStream();
		}

		private void StreamsTreeView_AfterSelect(object sender, TreeViewEventArgs e)
		{
			if (e.Action != TreeViewAction.Unknown)
			{
				UpdateSelectedStream();
			}
			UpdateOkButton();
		}

		private void OkBtn_Click(object sender, EventArgs e)
		{
			UpdateSelectedStream();

			if (_selectedStream != null)
			{
				DialogResult = DialogResult.OK;
				Close();
			}
		}

		private void CancelBtn_Click(object sender, EventArgs e)
		{
			DialogResult = DialogResult.Cancel;
			Close();
		}
	}
}
