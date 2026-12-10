// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Controls;

namespace UnrealToolbox
{
	/// <summary>
	/// Pages exposed by the Toolbox shell
	/// </summary>
	public enum ToolboxPage
	{
		/// <summary>
		/// Tools catalog
		/// </summary>
		Tools,

		/// <summary>
		/// General settings
		/// </summary>
		GeneralSettings,

		/// <summary>
		/// About page
		/// </summary>
		About
	}

	/// <summary>
	/// Interface for the tray app host application
	/// </summary>
	interface IToolboxPluginHost
	{
		/// <summary>
		/// Notifies the host that a status change has ocurred
		/// </summary>
		void UpdateStatus();

		/// <summary>
		/// Opens the Toolbox shell to a page
		/// </summary>
		void OpenToolboxPage(ToolboxPage page);

		/// <summary>
		/// Opens Tools with the UGS source filter selected
		/// </summary>
		void OpenToolsForUgs();

		/// <summary>
		/// Opens Tools showing a single catalog item
		/// </summary>
		void OpenTool(IToolCatalogItem item) => OpenToolboxPage(ToolboxPage.Tools);

		/// <summary>Runs the shared application close flow and shows Force Close confirmation when required.</summary>
		Task<bool> CloseToolAsync(IToolCatalogItem item, CancellationToken cancellationToken = default) => Task.FromResult(false);

		/// <summary>
		/// Opens the Toolbox settings window at a registered plugin's settings page. The type must be the plugin's
		/// exact implementation type, and the plugin must provide a settings page.
		/// </summary>
		/// <param name="pluginType">The registered plugin implementation type whose settings page should open.</param>
		void OpenPluginSettings(Type pluginType);

		/// <summary>
		/// Shows plugin-provided content in a window branded as part of Unreal Toolbox (shared app icon, title, and
		/// styles). The host owns the window's creation, chrome, and lifetime; the plugin supplies only the content
		/// and a title. Returns a handle the plugin uses to re-focus or close the window it asked for.
		/// </summary>
		IToolboxWindow ShowWindow(Control content, string title);

		/// <summary>
		/// Opens the OS file browser at the given path. The host owns OS file-browser dispatch; the plugin supplies
		/// only the path.
		/// </summary>
		/// <exception cref="ArgumentException">The path is null or empty.</exception>
		/// <exception cref="FileNotFoundException">The path does not exist on disk.</exception>
		/// <exception cref="PlatformNotSupportedException">The current OS has no known file-browser dispatch.</exception>
		/// <exception cref="ProcessStartException">The OS file-browser process could not be started.</exception>
		void RevealInFileBrowser(string path);

		/// <summary>
		/// Exits the application
		/// </summary>
		void ExitApplication();
	}

	/// <summary>
	/// A window the host has opened on a plugin's behalf via <see cref="IToolboxPluginHost.ShowWindow"/>. The plugin
	/// holds this only to bring the window forward or close it — the host owns the window itself.
	/// </summary>
	public interface IToolboxWindow
	{
		/// <summary>Brings the window to the foreground. May be called from any thread.</summary>
		void Activate();

		/// <summary>Closes the window. May be called from any thread.</summary>
		void Close();

		/// <summary>Raised on the UI thread after the window closes, so the requester can release the content's
		/// view-model.</summary>
		event Action? Closed;
	}
}
