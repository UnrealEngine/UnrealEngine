// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;

namespace UnrealToolbox
{
	/// <summary>
	/// Configuration for a tool that can be shown in the launcher
	/// </summary>
	public class ToolConfig
	{
		/// <summary>
		/// Popup menu item for the tool
		/// </summary>
		public ToolMenuItem? PopupMenu { get; set; }

		/// <summary>
		/// Whether the install/uninstall for this tool needs to be triggered manually
		/// </summary>
		public bool ManualInstall { get; set; }
		
		/// <summary>
		/// Whether the install/uninstall for this tool needs administrator or root privileges
		/// </summary>
		public bool RequiresElevation { get; set; } = false;
		
		/// <summary>
		/// Whether the install/uninstall process window should be hidden
		/// </summary>
		public bool Hidden { get; set; } = false;

		/// <summary>
		/// Relative path to an image displayed for this tool in the catalog UI.
		/// </summary>
		public string? Icon { get; set; }

		/// <summary>
		/// Command to run when installing
		/// </summary>
		public ToolCommand? InstallCommand { get; set; }

		/// <summary>
		/// Command to run when uninstalling
		/// </summary>
		public ToolCommand? UninstallCommand { get; set; }

		/// <summary>
		/// Command to run when launching the tool
		/// </summary>
		public ToolCommand? RunCommand { get; set; }

		/// <summary>
		/// Host-extension requirements related to this tool that Toolbox can surface or manage.
		/// </summary>
		public List<ToolExtensionConfig>? ToolExtensions { get; set; }
	}

	/// <summary>
	/// Host-extension requirement related to a tool, such as a packaged extension, plugin, or shell hook.
	/// </summary>
	public class ToolExtensionConfig
	{
		/// <summary>
		/// External host or runtime for this extension.
		/// </summary>
		public string Host { get; set; } = String.Empty;

		/// <summary>
		/// Extension kind within the host.
		/// </summary>
		public string Kind { get; set; } = String.Empty;

		/// <summary>
		/// Stable extension identity within the host and kind.
		/// </summary>
		public string Id { get; set; } = String.Empty;

		/// <summary>
		/// Human-readable extension name.
		/// </summary>
		public string? DisplayName { get; set; }

		/// <summary>
		/// Description displayed in the Tool Extensions view.
		/// </summary>
		public string? Description { get; set; }

		/// <summary>
		/// Relative path to an image displayed for this extension in the Tool Extensions view.
		/// </summary>
		public string? Icon { get; set; }

		/// <summary>
		/// Required, recommended, or optional.
		/// </summary>
		public string Policy { get; set; } = "optional";

		/// <summary>
		/// Toolbox ownership level for this extension.
		/// </summary>
		public string Management { get; set; } = "informational";

		/// <summary>
		/// Expected extension version, if known.
		/// </summary>
		public string? Version { get; set; }

		/// <summary>
		/// Host-specific profile or scope, if applicable.
		/// </summary>
		public string? Profile { get; set; }

		/// <summary>
		/// Host-specific string parameters for configured adapters.
		/// </summary>
		public Dictionary<string, string>? Parameters { get; set; }

		/// <summary>
		/// Relative path to a packaged extension artifact, if applicable.
		/// </summary>
		public string? SourcePath { get; set; }

		/// <summary>
		/// Optional setup guidance URL.
		/// </summary>
		public string? SetupUrl { get; set; }

		/// <summary>
		/// Optional support URL.
		/// </summary>
		public string? SupportUrl { get; set; }
	}

	/// <summary>
	/// Menu item for the tool
	/// </summary>
	public class ToolMenuItem
	{
		/// <summary>
		/// Text to display for the menu item. If null, or a sequence of hyphens, will create a menu separator.
		/// </summary>
		public string? Label { get; set; }

		/// <summary>
		/// Command to run when the menu item is clicked. Will be executed in the root directory of the downloaded tool.
		/// </summary>
		public ToolCommand? Command { get; set; }

		/// <summary>
		/// Child menu items. Cannot be specified at the same time as a tool.
		/// </summary>
		public List<ToolMenuItem>? Children { get; set; }
	}

	/// <summary>
	/// Command to run for a menu item.
	/// </summary>
	public class ToolCommand
	{
		/// <summary>
		/// Executable to run
		/// </summary>
		public string FileName { get; set; } = "cmd.exe";

		/// <summary>
		/// Command line arguments for the tool
		/// </summary>
		public List<string>? Arguments { get; set; }

		/// <summary>
		/// Launches the command as a fire-and-forget process in the given working directory.
		/// </summary>
		public void Launch(string workingDir)
		{
			string fileName = Path.Combine(workingDir, FileName);
			if (!File.Exists(fileName))
			{
				fileName = FileName;
			}

			ProcessStartInfo startInfo = new ProcessStartInfo(fileName);
			if (Arguments != null)
			{
				foreach (string argument in Arguments)
				{
					startInfo.ArgumentList.Add(argument);
				}
			}
			startInfo.WorkingDirectory = workingDir;
			Process.Start(startInfo);
		}
	}
}
