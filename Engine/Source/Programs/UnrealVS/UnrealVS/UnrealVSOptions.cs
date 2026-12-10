// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.Shell;
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Runtime.InteropServices;

namespace UnrealVS
{
	[Guid(GuidList.UnrealVSOptionsString)]
	public class UnrealVsOptions : DialogPage
	{
		public event EventHandler OnOptionsChanged;
		readonly Dictionary<PropertyDescriptor, EventHandler> _changeHandlers = new Dictionary<PropertyDescriptor, EventHandler>();
		bool _loading;
		bool _legacyUiActive;

		static UnrealVsOptions() => UnrealVSSettingsProvider.Register(typeof(UnrealVsOptions));

		public UnrealVsOptions()
		{
			foreach (PropertyDescriptor property in TypeDescriptor.GetProperties(this))
			{
				if (property.Attributes[typeof(UnrealVSSettingAttribute)] == null) { continue; }
				object previous = property.GetValue(this);
				EventHandler handler = (sender, args) =>
				{
					object current = property.GetValue(this);
					if (Equals(previous, current)) { return; }
					previous = current;
					// Native DialogPage applies modern/store changes on the UI thread.
					// Legacy dialog edits still notify only on Apply, not on edit or Cancel.
					if (!_loading && !_legacyUiActive) { OnOptionsChanged?.Invoke(this, EventArgs.Empty); }
				};
				property.AddValueChanged(this, handler);
				_changeHandlers.Add(property, handler);
			}
		}

		[UnrealVSSetting("unrealVS.general.hideNonGameStartupProjects")]
		[DefaultValue(false)]
		[Category("General")]
		[DisplayName("Hide Non-UProject Startup Entries")]
		[Description("Shows only entries with a matching .uproject file in the startup project list")]
		public bool HideNonGameStartupProjects { get; set; }

		[UnrealVSSetting("unrealVS.perforce.allowUnrealVSCheckoutOnEdit")]
		[DefaultValue(false)]
		[Category("Unreal.P4")]
		[DisplayName("Enable Auto Checkout on Save")]
		[Description("Uses P4 ini / environment settings to automatically checkout files on save, use 'RunUAT P4WriteConfig' to initialize those settings")]
		public bool AllowUnrealVSCheckoutOnEdit { get; set; }

		[UnrealVSSetting("unrealVS.perforce.allowUnrealVSOverrideDiffSettings")]
		[DefaultValue(false)]
		[Category("Unreal.P4")]
		[DisplayName("Override VS Compare Options")]
		[Description("Unreal VS will override built in diff settings to the ideal for code, does not alter P4")]
		public bool AllowUnrealVSOverrideDiffSettings { get; set; }

		[UnrealVSSetting("unrealVS.perforce.useP4VDiff")]
		[DefaultValue(false)]
		[Category("Unreal.P4")]
		[DisplayName("Use P4V Diff")]
		[Description("Uses P4V to diff files")]
		public bool UseP4VDiff { get; set; }

		[UnrealVSSetting("unrealVS.perforce.allowUnrealVSP4")]
		[DefaultValue(false)]
		[Category("Unreal.P4")]
		[DisplayName("Allow Perforce operations")]
		[Description("Uses P4 ini / environment settings to call P4 functionality, use 'RunUAT P4WriteConfig' to initialize those settings")]
		public bool AllowUnrealVSP4 { get; set; }

		[UnrealVSSetting("unrealVS.perforce.allowAsyncP4Checkout")]
		[DefaultValue(false)]
		[Category("Unreal.P4")]
		[DisplayName("Allow Async Checkout")]
		[Description("Switches checkout (on edit or manual) to an async method, note if the p4 operation fails the local file will still be writable")]
		public bool AllowAsyncP4Checkout { get; set; }

		[UnrealVSSetting("unrealVS.perforce.forceOutputWindow")]
		[DefaultValue(false)]
		[Category("Unreal.P4")]
		[DisplayName("Force P4 Output Window to Active")]
		[Description("When set, normal P4 operations will force the output window to the surface")]
		public bool ForceOutputWindow { get; set; }

		[UnrealVSSetting("unrealVS.perforce.allowReconcileToMarkForEdit")]
		[DefaultValue(false)]
		[Category("Unreal.P4")]
		[DisplayName("Allow Reconcile to Mark for Edit")]
		[Description("Switches Reconcile from preview mode to marking files for edit in the default CL")]
		public bool AllowReconcileToMarkForEdit { get; set; }

		[UnrealVSSetting("unrealVS.perforce.reconcileExtensions")]
		[DefaultValue("c*;h*;ini;uproject;uplugin")]
		[Category("Unreal.P4")]
		[DisplayName("Reconcile Extensions")]
		[Description("Reconcile will attempt to resolve these extensions (including wildcards)")]
		public string ReconcileExtensions { get; set; } = "c*;h*;ini;uproject;uplugin";

		[UnrealVSSetting("unrealVS.general.includeFolderInUE5SolutionName")]
		[DefaultValue(true)]
		[Category("General")]
		[DisplayName("Prefix UE Solution Name with Folder")]
		[Description("Will include name of folder that UE.sln is located in to Visual Studio window title.")]
		public bool IncludeFolderInUE5SolutionName { get; set; } = true;

		[UnrealVSSetting("unrealVS.fileBrowser.keepOpenAfterSelection")]
		[DefaultValue(true)]
		[Category("File Browser")]
		[DisplayName("Keep Open After Selection")]
		[Description("When enabled, the File Browser window stays open after opening a file instead of closing automatically.")]
		public bool FileBrowserKeepOpenAfterSelection { get; set; } = true;

		[UnrealVSSetting("unrealVS.watch.quickAddEnabled")]
		[DefaultValue(true)]
		[Category("Watch")]
		[DisplayName("Enable Watch Quick-Add")]
		[Description("Shows the UE Watch Expressions button in the Watch window toolbar.")]
		public bool WatchQuickAddEnabled { get; set; } = true;

		[UnrealVSSetting("unrealVS.watch.additionalFiles")]
		[DefaultValue("")]
		[Category("Watch")]
		[DisplayName("Additional Watch Files")]
		[Description("Semicolon-separated list of paths to additional watch.json files merged into the Watch Quick-Add dropdown. On conflict, the most recently modified file wins.")]
		public string WatchQuickAddAdditionalFiles { get; set; } = "";

		public override void LoadSettingsFromStorage()
		{
			bool previous = _loading;
			_loading = true;
			try { base.LoadSettingsFromStorage(); }
			finally { _loading = previous; }
		}

		protected override void OnActivate(CancelEventArgs e)
		{
			base.OnActivate(e);
			_legacyUiActive = !e.Cancel;
		}

		protected override void OnClosed(EventArgs e)
		{
			try { base.OnClosed(e); }
			finally { _legacyUiActive = false; }
		}

		protected override void OnApply(PageApplyEventArgs e)
		{
			base.OnApply(e);

			if (e.ApplyBehavior == ApplyKind.Apply && OnOptionsChanged != null)
			{
				OnOptionsChanged(this, EventArgs.Empty);
			}
		}

		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				foreach (KeyValuePair<PropertyDescriptor, EventHandler> handler in _changeHandlers)
				{
					handler.Key.RemoveValueChanged(this, handler.Value);
				}
				_changeHandlers.Clear();
			}
			base.Dispose(disposing);
		}
	}


}
