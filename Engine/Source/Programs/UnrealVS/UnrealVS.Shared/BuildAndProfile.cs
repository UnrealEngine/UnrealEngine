// Copyright Epic Games, Inc. All Rights Reserved.

using EnvDTE;
using Microsoft.VisualStudio.Shell;
using Microsoft.VisualStudio.Shell.Interop;
using System;
using System.Collections.Generic;
using System.ComponentModel.Design;
using System.Runtime.InteropServices;

namespace UnrealVS
{
	class BuildAndProfile : IDisposable
	{
		private readonly int ProjectBuildAndProfileButtonID = 0x1071;

		private UnrealProjectBuilder ProjectBuilder = new UnrealProjectBuilder();

		public BuildAndProfile()
		{
			ThreadHelper.ThrowIfNotOnUIThread();

			var BuildAndProfileCommand = new OleMenuCommand(ProjectBuildAndProfileCallback, new CommandID(GuidList.UnrealVSCmdSet, ProjectBuildAndProfileButtonID));
			BuildAndProfileCommand.BeforeQueryStatus += ProjectBuildAndProfileQueryStatus;
			UnrealVSPackage.Instance.MenuCommandService.AddCommand(BuildAndProfileCommand);
		}

		public void Dispose()
		{
			ProjectBuilder.Dispose();
		}

		private void ProjectBuildAndProfileQueryStatus(object Sender, EventArgs Args)
		{
			ThreadHelper.ThrowIfNotOnUIThread();
			((MenuCommand)Sender).Enabled = CompileScoreHelper.IsInstalled();
		}

		private void ProjectBuildAndProfileCallback(object Sender, EventArgs Args)
		{
			ThreadHelper.ThrowIfNotOnUIThread();

			TryProjectBuildAndProfile();
		}

		private bool TryProjectBuildAndProfile()
		{
			ThreadHelper.ThrowIfNotOnUIThread();

			// Get the project clicked in the solution explorer by accessing the current selection and converting to a Project if possible.
			if (!(Utils.GetCurrentlySelectedProject() is Project SelectedProject))
			{
				return false;
			}

			List<string> ExtraArguments = new List<string>
			{
				// When profiling:
				//   Force disable UBA to force a local build.
				//   Force use of MSVC since this is specifically for CompileScore.
				//   Force a unique build environment, might also add more compile options.
				"-NoUba -NoVfs -Compiler=VisualStudio -ProfilingCompile"
			};

			return ProjectBuilder.BuildProject(SelectedProject, null, ExtraArguments, true);
		}
	}
}
