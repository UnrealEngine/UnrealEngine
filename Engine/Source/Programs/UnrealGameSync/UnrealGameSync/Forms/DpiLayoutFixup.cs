// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Drawing;
using System.Windows.Forms;

namespace UnrealGameSync
{
	/// <summary>
	/// Repairs anchored layouts after WinForms rescales a window for a new monitor DPI.
	///
	/// UGS runs per-monitor DPI aware. Every window is first laid out at the system DPI (the primary monitor's scale), then rescaled when
	/// its handle is created on, or it is moved to, a monitor with a different scale. During that rescale WinForms moves and resizes the
	/// children before their parent has its new size, and records each anchored child's distance to the right and bottom edges against
	/// the parent's old size. Once the parent takes its new size, those stale distances push Right- and Bottom-anchored controls outside
	/// the window, or squash Left|Right and Top|Bottom anchored controls to nothing. This is why buttons and fields disappear on a
	/// monitor with a lower scale than the primary one, even when UGS is started there.
	///
	/// The fix records every anchored control's bounds and its parent's client size before the rescale. After it, each control is placed
	/// again at its old edge distances multiplied by the DPI ratio, measured from the parent's new client size. Setting the bounds also
	/// makes WinForms record the correct anchor distances, so later resizes of the window keep working.
	/// </summary>
	/// <summary>
	/// Implemented by forms and controls that position some of their children in code (for example in a SizeChanged handler). The DPI
	/// layout repair restores every anchored control from its snapshot, which replaces those positions, so it calls this afterwards to let
	/// the control lay them out again.
	/// </summary>
	interface IDpiLayoutFixupAware
	{
		void OnDpiLayoutRestored();
	}

	static class DpiLayoutFixup
	{
		public sealed class Snapshot
		{
			internal readonly List<(Control Control, Rectangle Bounds, Size ParentClientSize, bool SizeOnly)> Items = new List<(Control, Rectangle, Size, bool)>();
			internal readonly int Dpi;
			internal readonly Size RootClientSize;

			internal Snapshot(int dpi, Size rootClientSize)
			{
				Dpi = dpi;
				RootClientSize = rootClientSize;
			}
		}

		/// <summary>
		/// Records the layout of the anchored controls under the given root, which is currently laid out for the given DPI.
		/// </summary>
		public static Snapshot Capture(Control root, int dpi)
		{
			Snapshot snapshot = new Snapshot(dpi, root.ClientSize);
			CaptureChildren(root, snapshot);
			return snapshot;
		}

		static void CaptureChildren(Control parent, Snapshot snapshot)
		{
			bool usesAnchorLayout = UsesAnchorLayout(parent);
			foreach (Control? child in parent.Controls)
			{
				if (child == null)
				{
					continue;
				}
				if (child.Dock == DockStyle.None)
				{
					if (usesAnchorLayout)
					{
						snapshot.Items.Add((child, child.Bounds, parent.ClientSize, false));
					}
					else if (child is ContainerControl && !child.AutoSize && parent is TableLayoutPanel or FlowLayoutPanel)
					{
						// A layout panel positions the container, but keeps whatever size it has, which may have been scaled twice
						snapshot.Items.Add((child, child.Bounds, parent.ClientSize, true));
					}
				}
				CaptureChildren(child, snapshot);
			}
		}

		/// <summary>
		/// Only containers that position their children through anchors are repaired. Layout panels, docked controls and controls that
		/// position their own children (split containers, tab controls, up-down controls, tool strips and so on) already lay out from
		/// scratch at the new size, or are better left to their own logic.
		/// </summary>
		static bool UsesAnchorLayout(Control parent)
		{
			if (parent is TableLayoutPanel || parent is FlowLayoutPanel || parent is SplitContainer)
			{
				return false;
			}
			return parent is Form || parent is Panel || parent is GroupBox || parent is UserControl;
		}

		/// <summary>
		/// Creates the handles of all nested container controls (user controls, up-down controls, split containers and so on).
		///
		/// A container control rescales itself for the DPI of its window when its handle is created. Containers that have no handle yet when
		/// their form is rescaled (because the form was just created, or the container is hidden) are therefore scaled by the form and then
		/// a second time when they first appear, which moves and resizes them by the DPI ratio twice. Giving them handles straight away makes
		/// that second rescale happen now, where the snapshot can undo it, and lets them follow later DPI changes like every other control.
		/// </summary>
		public static void CreateNestedContainerHandles(Control root)
		{
			if (!root.IsHandleCreated)
			{
				return;
			}
			foreach (Control? child in root.Controls)
			{
				// Parents need a handle before their children, so also create the handles of controls that have a container below them
				if (child != null && (child is ContainerControl || ContainsContainerControl(child)))
				{
					if (!child.IsHandleCreated)
					{
						_ = child.Handle;
					}
					CreateNestedContainerHandles(child);
				}
			}
		}

		static bool ContainsContainerControl(Control control)
		{
			foreach (Control? child in control.Controls)
			{
				if (child is ContainerControl || (child != null && ContainsContainerControl(child)))
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// Places the recorded controls again for the root's current DPI. Does nothing if the DPI did not change, unless <paramref name="force"/>
		/// is set: the window may have been rescaled there and back (e.g. 96 -> 144 -> 96) in between, which breaks the layout just the same.
		/// </summary>
		public static void Apply(Control root, Snapshot snapshot, bool force = false)
		{
			int newDpi = root.DeviceDpi;
			if ((newDpi == snapshot.Dpi && !force) || snapshot.Items.Count == 0)
			{
				return;
			}

			double ratio = newDpi / (double)snapshot.Dpi;

			// Setting a child's bounds normally lays out its parent straight away, using the stale anchor distances, which can put the child
			// straight back where it was. Suspend layout of the whole tree, place everything, record the new anchors, and lay out once.
			List<Control> suspended = new List<Control>();
			SuspendLayoutRecursive(root, suspended);
			try
			{
				// Windows scales the whole window rectangle, but the frame and caption do not scale by the same ratio as the contents, so the
				// client area ends up a little larger or smaller than intended. Correct small differences only, so a size the user or the
				// window chose stays.
				if (root is Form form && form.WindowState == FormWindowState.Normal && !form.AutoSize)
				{
					Size clientSize = new Size((int)Math.Round(snapshot.RootClientSize.Width * ratio), (int)Math.Round(snapshot.RootClientSize.Height * ratio));
					if (form.ClientSize != clientSize && IsCloseTo(form.ClientSize.Width, clientSize.Width) && IsCloseTo(form.ClientSize.Height, clientSize.Height))
					{
						form.ClientSize = clientSize;
					}
				}

				// Items are in pre-order, so every parent has its final size before its children are placed inside it
				foreach ((Control control, Rectangle oldBounds, Size oldParentSize, bool sizeOnly) in snapshot.Items)
				{
					if (control.IsDisposed || control.Parent == null || control.Dock != DockStyle.None)
					{
						continue;
					}

					if (sizeOnly)
					{
						control.Size = new Size((int)Math.Round(oldBounds.Width * ratio), (int)Math.Round(oldBounds.Height * ratio));
						continue;
					}

					Size parentSize = control.Parent.ClientSize;
					AnchorStyles anchor = control.Anchor;

					// Nested containers can be scaled twice, so take the size from the snapshot too. Auto-sized controls size themselves, except that
					// text boxes and up-down controls only size their height.
					bool autoWidth = control.AutoSize && control is not (TextBoxBase or UpDownBase);
					int width = autoWidth ? control.Width : (int)Math.Round(oldBounds.Width * ratio);
					int height = control.AutoSize ? control.Height : (int)Math.Round(oldBounds.Height * ratio);

					(int x, int newWidth) = Place(oldBounds.Left, oldBounds.Width, oldParentSize.Width, parentSize.Width, width, ratio, (anchor & AnchorStyles.Left) != 0, (anchor & AnchorStyles.Right) != 0);
					(int y, int newHeight) = Place(oldBounds.Top, oldBounds.Height, oldParentSize.Height, parentSize.Height, height, ratio, (anchor & AnchorStyles.Top) != 0, (anchor & AnchorStyles.Bottom) != 0);

					Rectangle newBounds = new Rectangle(x, y, newWidth, newHeight);
					if (control.Bounds != newBounds)
					{
						control.SetBounds(newBounds.X, newBounds.Y, newBounds.Width, newBounds.Height);
					}

					// Assigning a different anchor is the only public way to make WinForms record the anchor distances from the current bounds
					if (anchor != (AnchorStyles.Top | AnchorStyles.Left))
					{
						control.Anchor = AnchorStyles.Top | AnchorStyles.Left;
						control.Anchor = anchor;
					}
				}
			}
			finally
			{
				for (int idx = suspended.Count - 1; idx >= 0; idx--)
				{
					suspended[idx].ResumeLayout(true);
				}
			}

			// Controls that position some of their children in code have had those positions replaced above; let them lay out again
			NotifyLayoutRestored(root);
		}

		static void NotifyLayoutRestored(Control control)
		{
			if (control is IDpiLayoutFixupAware aware)
			{
				aware.OnDpiLayoutRestored();
			}
			foreach (Control? child in control.Controls)
			{
				if (child != null && child.Controls.Count > 0)
				{
					NotifyLayoutRestored(child);
				}
			}
		}

		static void SuspendLayoutRecursive(Control control, List<Control> suspended)
		{
			control.SuspendLayout();
			suspended.Add(control);
			foreach (Control? child in control.Controls)
			{
				if (child != null && child.Controls.Count > 0)
				{
					SuspendLayoutRecursive(child, suspended);
				}
			}
		}

		static bool IsCloseTo(int value, int target) => Math.Abs(value - target) <= Math.Max(4, target / 20);

		static (int Position, int Size) Place(int oldPosition, int oldSize, int oldParentSize, int parentSize, int size, double ratio, bool nearAnchor, bool farAnchor)
		{
			int nearDistance = (int)Math.Round(oldPosition * ratio);
			int farDistance = (int)Math.Round((oldParentSize - oldPosition - oldSize) * ratio);
			if (nearAnchor && farAnchor)
			{
				return (nearDistance, Math.Max(0, parentSize - nearDistance - farDistance));
			}
			else if (farAnchor)
			{
				return (parentSize - farDistance - size, size);
			}
			else if (nearAnchor)
			{
				return (nearDistance, size);
			}
			else
			{
				// Not anchored on either side: WinForms moves the control by half of the parent's change in size, keeping its offset from the
				// parent's center, so keep that offset (scaled by the DPI ratio)
				double centerOffset = (oldPosition + oldSize / 2.0 - oldParentSize / 2.0) * ratio;
				return ((int)Math.Round(parentSize / 2.0 + centerOffset - size / 2.0), size);
			}
		}
	}
}
