// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// Exits the application
		/// </summary>
		void ExitApplication();
	}
}
