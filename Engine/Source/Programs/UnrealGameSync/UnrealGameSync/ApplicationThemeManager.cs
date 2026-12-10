// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Drawing;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Windows.Forms;
using Microsoft.Win32;
using UnrealGameSync.Controls;

namespace UnrealGameSync
{
	public sealed class InvertibleImage : IDisposable
	{
		readonly bool _disposeImage;
		Image? _standardImage;
		Image? _invertedImage;

		public InvertibleImage(Image image, bool disposeImage)
		{
			_disposeImage = disposeImage;
			_standardImage = image;

			InitInvertedImage();
		}

		public Image? ResolveImage()
		{
			bool isInverted = ProgramApplicationContext.GetTheme().ShouldInvertColorBrightness;
			return isInverted ? _invertedImage : _standardImage;
		}
		
		public void Dispose()
		{
			if (_disposeImage && _standardImage != null)
			{
				_standardImage.Dispose();
			}
			_standardImage = null;

			_invertedImage?.Dispose();
			_invertedImage = null;
		}
		
		private void InitInvertedImage()
		{
			if (_standardImage != null)
			{
				Bitmap invertedLogoBitmap = new Bitmap(_standardImage);

				for (int x = 0; x < invertedLogoBitmap.Width; ++x)
				{
					for (int y = 0; y < invertedLogoBitmap.Height; ++y)
					{
						invertedLogoBitmap.SetPixel(x, y, ApplicationTheme.InvertColorBrightness(invertedLogoBitmap.GetPixel(x, y)));
					}
				}

				_invertedImage = invertedLogoBitmap;
			}
		}
	}
	
	public class InvertibleColor
	{
		public Color StandardColor { get; init; }
		public Color InvertedColor { get; init; }

		public InvertibleColor(Color color)
		{
			StandardColor = color;
			InvertedColor = ApplicationTheme.InvertColorBrightness(color);
		}

		public Color ResolveColor()
		{
			bool isInverted = ProgramApplicationContext.GetTheme().ShouldInvertColorBrightness;
			return isInverted ? InvertedColor : StandardColor;
		}
	}
	
	interface ICustomThemeHandler
	{
		public void ApplyTheme(ApplicationThemeManager themeManager);
	}

	public sealed class ApplicationThemeManager : IDisposable
	{
#pragma warning disable CA1822 // Make property static
		public ApplicationTheme Theme => ProgramApplicationContext.GetTheme();
#pragma warning restore CA1822
		
		readonly InvertibleImage _dropListIcon = new InvertibleImage(global::UnrealGameSync.Properties.Resources.DropList, false);

		public ApplicationThemeManager()
		{
			//UpdateDefaultTheme();
		}
		
		public void Dispose()
		{
			_dropListIcon.Dispose();
		}
		
		[DllImport("dwmapi.dll")]
		private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int attrValue, int attrSize);

		[DllImport("uxtheme.dll", CharSet = CharSet.Unicode)]
		private static extern int SetWindowTheme(IntPtr hWnd, string? pszSubAppName, string? pszSubIdList);
		
		[System.Diagnostics.CodeAnalysis.SuppressMessage("CodeQuality", "IDE0051:Remove unused private members", Justification = "Not currently used")]
		private static void UpdateDefaultTheme()
		{
			// Set the default theme based on the user's system settings
			int? lightThemeValue = (int?)Registry.GetValue("HKEY_CURRENT_USER\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", "AppsUseLightTheme", -1);
			bool isDarkDefault = (lightThemeValue ?? -1) == 0;

			ApplicationTheme.DefaultThemeId = isDarkDefault ? ApplicationTheme.DarkThemeId : ApplicationTheme.LightThemeId;
		}
		
		private void ApplyDarkMode(Control control)
		{
			if (!control.IsHandleCreated)
			{
				return;
			}
			
			if (Theme.UseDarkMode)
			{
				string darkTheme = "darkmode_explorer";

				switch (control)
				{
					// special case for the custom list since this makes the group header legible (but the scrollbar is white)
					// where without this, "darkmode_explorer" will make the group header a dark blue (but have a dark scrollbox)
					case CustomListViewControl:
						darkTheme = "darkmode_itemsview";
						break;
					// Properly themes the full dropdown
					case ComboBox:
						darkTheme = "darkmode_cfd";
						break;
				}
				
				SetWindowTheme(control.Handle, darkTheme, null);
			}
			else
			{
				SetWindowTheme(control.Handle, null, null);
			}

			if (Environment.OSVersion.Version.Major >= 10 && Environment.OSVersion.Version.Build >= 17763)
			{
				const int DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1 = 19;
				const int DWMWA_USE_IMMERSIVE_DARK_MODE = 20;

				int attribute = (Environment.OSVersion.Version.Build >= 18985) ? DWMWA_USE_IMMERSIVE_DARK_MODE : DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1;
				int useImmersiveDarkMode = Theme.UseDarkMode ? 1 : 0;

				DwmSetWindowAttribute(control.Handle, attribute, ref useImmersiveDarkMode, sizeof(int));
			}
		}

		public void ApplyThemeRecursively()
		{
			foreach (Form form in Application.OpenForms)
			{
				ApplyThemeRecursively(form);
			}
		}

		private void ControlHandleCreated(object? sender, EventArgs args)
		{
			if (sender is Control control)
			{
				ApplyThemeRecursively(control);
			}
		}

		private void ControlEnabledChanged(object? sender, EventArgs args)
		{
			if (sender is Control control)
			{
				ApplyThemeRecursively(control);
			}
		}

		private void ControlAdded(object? sender, ControlEventArgs args)
		{
			if (args.Control != null)
			{
				ApplyThemeRecursively(args.Control);
			}
		}

		private void ControlHandleDestroyed(object? sender, EventArgs args)
		{
			if (sender is Control control)
			{
				UnitialiseControl(control);
			}
		}

		private void ToolStripDropDownClosed(object? sender, EventArgs args)
		{
			if (sender is ToolStripDropDown menu)
			{
				UninitialiseToolStripDropDown(menu);
			}
		}

		private void UninitialiseToolStripDropDown(ToolStripDropDown dropDown)
		{
			dropDown.Closed -= ToolStripDropDownClosed;
			UnitialiseControl(dropDown);

			foreach (ToolStripDropDownItem item in dropDown.Items.OfType<ToolStripDropDownItem>())
			{
				UninitialiseToolStripDropDown(item.DropDown);
			}
		}

		private void UnitialiseControl(Control control)
		{
			if (_registeredControls.Remove(control))
			{
				control.HandleCreated -= ControlHandleCreated;
				control.EnabledChanged -= ControlEnabledChanged;
				control.ControlAdded -= ControlAdded;
				control.HandleDestroyed -= ControlHandleDestroyed;

				foreach (Control childControl in control.Controls)
				{
					UnitialiseControl(childControl);
				}
			}
		}

		private readonly HashSet<Control> _registeredControls = new HashSet<Control>();

		public void ApplyThemeRecursively(Control control)
		{
			// Don't touch DataGridView's editing controls. Setting BorderStyle triggers
			// RecreateHandle which races the grid's set_Text on .NET 10 (accessibility
			// event walks the handle synchronously → Win32 1400). DataGridView themes
			// its own editor via DefaultCellStyle in the `case DataGridView` arm below.
			if (control is IDataGridViewEditingControl)
			{
				return;
			}

			bool isDataGridView = control is DataGridView;

			if (!_registeredControls.Contains(control))
			{
				_registeredControls.Add(control);

				control.HandleCreated += ControlHandleCreated;
				control.HandleDestroyed += ControlHandleDestroyed;
				control.EnabledChanged += ControlEnabledChanged;

				// DataGridView adds its editing panel/control mid-edit-init; theming them
				// from ControlAdded races with that init (same hazard as above).
				if (!isDataGridView)
				{
					control.ControlAdded += ControlAdded;
				}

				if (control is ToolStripDropDown menu)
				{
					menu.Closed += ToolStripDropDownClosed;
				}
			}

			if (control is ICustomThemeHandler themeHandler)
			{
				themeHandler.ApplyTheme(this);
			}
			else
			{
				DefaultApplyThemeToControl(control);
			}

			if (!isDataGridView)
			{
				ApplyThemeRecursively(control.Controls);
			}
		}

		public void ApplyThemeRecursively(Control.ControlCollection controls)
		{
			foreach (Control control in controls)
			{
				ApplyThemeRecursively(control);
			}
		}

		public void ApplyThemeRecursively(ToolStripItemCollection items)
		{
			foreach (ToolStripItem item in items)
			{
				ApplyThemeRecursively(item);
			}
		}

		public void ApplyThemeRecursively(ToolStripItem item)
		{
			item.BackColor = Theme.BackgroundColor;
			item.ForeColor = Theme.TextColor;

			if (item is ToolStripDropDownItem dropDownItem)
			{
				ApplyThemeRecursively(dropDownItem.DropDown);
			}
		}

		public void ApplyThemeRecursively(ToolTip item)
		{
			if (item.OwnerDraw)
			{
				DisableNativeToolTipTheme(item);
			}

			// Must come after DisableNativeToolTipTheme; the setters forward the colors to the native window if it exists
			item.BackColor = Theme.BackgroundColor;
			item.ForeColor = Theme.TextColor;
		}

		static readonly PropertyInfo? s_toolTipHandleProperty = typeof(ToolTip).GetProperty("Handle", BindingFlags.Instance | BindingFlags.NonPublic);
		static readonly ConditionalWeakTable<ToolTip, StrongBox<IntPtr>> s_unthemedToolTipHandles = new ConditionalWeakTable<ToolTip, StrongBox<IntPtr>>();

		/// <summary>
		/// Gets the tooltip's native window handle, which WinForms doesn't expose publicly. Returns IntPtr.Zero if it isn't
		/// available (no window yet, or the internal property changes in a future WinForms).
		/// </summary>
		public static IntPtr GetToolTipHandle(ToolTip item)
		{
			return (s_toolTipHandleProperty?.GetValue(item) is IntPtr handle) ? handle : IntPtr.Zero;
		}

		/// <summary>
		/// The native tooltip window sometimes paints its own background before the owner draw handler runs. With visual styles
		/// enabled that background comes from the system theme (near-white) and ignores BackColor, so owner-drawn dark tooltips
		/// briefly flash white when shown. Removing the visual style makes the native background use BackColor instead.
		/// </summary>
		static void DisableNativeToolTipTheme(ToolTip item)
		{
			IntPtr handle = GetToolTipHandle(item);
			if (handle == IntPtr.Zero)
			{
				return;
			}

			// Only do this once per native window; SetWindowTheme triggers a WM_THEMECHANGED repaint
			StrongBox<IntPtr> lastHandle = s_unthemedToolTipHandles.GetOrCreateValue(item);
			if (lastHandle.Value != handle && SetWindowTheme(handle, "", "") >= 0)
			{
				lastHandle.Value = handle;
			}
		}

		public void DefaultApplyThemeToControl(Control control)
		{
			// Defence-in-depth — this method is public; see ApplyThemeRecursively.
			if (control is IDataGridViewEditingControl)
			{
				return;
			}

			control.BackColor = Theme.BackgroundColor;
			control.ForeColor = Theme.ForegroundColor;
			ApplyDarkMode(control);

			switch (control)
			{
				case UpDownBase upDownControl:
					upDownControl.BorderStyle = Theme.UseFlatControls ? BorderStyle.None : BorderStyle.Fixed3D;
					break;
				case LinkLabel linkLabel:
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					linkLabel.LinkColor = Theme.LinkColor;
					linkLabel.ActiveLinkColor = Theme.LinkColorActive;
					break;
				case Label:
				case GroupBox:
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					break;
				case Button button:
					control.BackColor = Theme.InputBackgroundColor;
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;

					button.FlatStyle = Theme.UseFlatControls ? FlatStyle.Flat : FlatStyle.Standard;
					button.FlatAppearance.BorderColor = Theme.InputBorderColor;

					if ("dropdown".Equals(button.Tag))
					{
						button.Image = _dropListIcon.ResolveImage();
					}
					break;
				case TextBox textBox:
					control.BackColor = Theme.InputBackgroundColor;
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					textBox.BorderStyle = Theme.UseFlatControls ? BorderStyle.FixedSingle : BorderStyle.Fixed3D;
					break;
				case ComboBox comboBox:
					control.BackColor = Theme.InputBackgroundColor;
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;

					if (control.Focused == false && comboBox.DropDownStyle != ComboBoxStyle.DropDownList)
					{
						comboBox.SelectionLength = 0;
					}

					break;
				case ReadOnlyCheckbox readOnlyCheckbox:
					readOnlyCheckbox.ForeColor = readOnlyCheckbox.ReadOnly ? Theme.DimmedText : Theme.TextColor;
					break;
				case CheckBox checkBox:
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					control.ForeColor = checkBox.AutoCheck ? Theme.TextColor : Theme.DimmedText;
					break;
				case ListBox:
					control.BackColor = Theme.InputBackgroundColor;
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					break;
				case ToolStrip toolStrip:
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					if (toolStrip.Renderer is not ThemedToolStripRenderer)
					{
						toolStrip.Renderer = new ThemedToolStripRenderer(this);
					}
					ApplyThemeRecursively(toolStrip.Items);
					break;
				case ListView:
					control.BackColor = Theme.InputBackgroundColor;
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					break;
				case Panel panel:
					panel.BorderStyle = BorderStyle.None;
					break;
				case TreeView:
					control.BackColor = Theme.InputBackgroundColor;
					control.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					break;
				case DataGridView dataGridView:
					dataGridView.BackgroundColor = Theme.InputBackgroundColor;
					dataGridView.DefaultCellStyle.BackColor = Theme.InputBackgroundColor;
					dataGridView.DefaultCellStyle.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					dataGridView.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
					// Header/alt-row/grid overrides only in dark mode — they regress pre-
					// existing grids under light themes that rely on the native VisualStyles
					// header (SyncFilterControl, PresetsWindow, WorkspaceSyncFilterControl).
					if (Theme.UseDarkMode)
					{
						dataGridView.ColumnHeadersDefaultCellStyle.BackColor = Theme.BackgroundColor;
						dataGridView.ColumnHeadersDefaultCellStyle.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
						dataGridView.EnableHeadersVisualStyles = false; // required for ColumnHeadersDefaultCellStyle under VisualStyles
						dataGridView.RowHeadersDefaultCellStyle.BackColor = Theme.BackgroundColor;
						dataGridView.RowHeadersDefaultCellStyle.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
						dataGridView.AlternatingRowsDefaultCellStyle.BackColor = Theme.InputBackgroundColor;
						dataGridView.AlternatingRowsDefaultCellStyle.ForeColor = control.Enabled ? Theme.TextColor : Theme.DimmedText;
						// DataGridView.GridColor rejects any non-opaque color (alpha < 255).
						if (Theme.InputBorderColor.A == 255)
						{
							dataGridView.GridColor = Theme.InputBorderColor;
						}
					}
					break;
			}
		}

		private class ThemedToolStripRenderer(ApplicationThemeManager themeManager) : ToolStripProfessionalRenderer(new ThemedColorTable(themeManager))
		{
			protected override void OnRenderImageMargin(ToolStripRenderEventArgs e)
			{
				Color imageMargeBrushColor = themeManager.Theme.BackgroundColor;
				using (Brush imageMarginBrush = new SolidBrush(imageMargeBrushColor))
				{
					e.Graphics.FillRectangle(imageMarginBrush, e.AffectedBounds);
				}
			}

			protected override void OnRenderArrow(ToolStripArrowRenderEventArgs e)
			{
				if (e.Item != null)
				{
					e.ArrowColor = e.Item.Enabled ? themeManager.Theme.TextColor : themeManager.Theme.DimmedText;
				}
				
				base.OnRenderArrow(e);
			}
			
			private class ThemedColorTable(ApplicationThemeManager themeManager) : ProfessionalColorTable
			{
				public override Color MenuItemSelectedGradientBegin => themeManager.Theme.MenuHighlightBGColor;
				public override Color MenuItemSelectedGradientEnd => themeManager.Theme.MenuHighlightBGColor;
				public override Color MenuItemBorder => themeManager.Theme.MenuHighlightBorderColor;
				public override Color CheckBackground => themeManager.Theme.MenuHighlightBGColor;
				public override Color CheckPressedBackground => themeManager.Theme.MenuHighlightBGColor;
				public override Color CheckSelectedBackground => themeManager.Theme.MenuHighlightBGColor;
				public override Color ButtonSelectedBorder => themeManager.Theme.MenuHighlightBorderColor;
			}
		}
	}
}
