// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using System.Collections.Generic;
using System.IO;
using UnrealBuildTool;

namespace Gauntlet.SelfTest
{
	internal class FakeTargetDevice : ITargetDevice
	{
		public string Name { get; }
		public UnrealTargetPlatform? Platform { get; }
		public CommandUtils.ERunOptions RunOptions { get; set; }
		public bool IsAvailable => true;
		public bool IsConnected { get; private set; } = true;
		public bool IsOn => true;
		public string LocalCachePath => string.Empty;
		public Dictionary<EIntendedBaseCopyDirectory, string> DirectoryMappings { get; } = new Dictionary<EIntendedBaseCopyDirectory, string>();
		public string ArtifactPath { get; set; } = string.Empty;
		public string Output { get; set; } = string.Empty;

		public List<UnrealAppConfig> InstalledBuilds { get; } = new List<UnrealAppConfig>();
		public List<FakeAppInstance> Launched { get; } = new List<FakeAppInstance>();

		public FakeTargetDevice(string InName, UnrealTargetPlatform InPlatform)
		{
			Name = InName;
			Platform = InPlatform;
		}

		public bool Connect()
		{
			IsConnected = true;
			return true;
		}

		public bool Disconnect(bool bForce = false)
		{
			IsConnected = false;
			return true;
		}

		public bool PowerOn() => true;

		public bool PowerOff() => true;

		public bool Reboot() => true;

		public Dictionary<EIntendedBaseCopyDirectory, string> GetPlatformDirectoryMappings() => DirectoryMappings;

		public IAppInstall InstallApplication(UnrealAppConfig AppConfiguration)
		{
			InstallBuild(AppConfiguration);
			return CreateAppInstall(AppConfiguration);
		}

		public IAppInstance Run(IAppInstall App)
		{
			if (!string.IsNullOrEmpty(ArtifactPath))
			{
				string LogDirectory = Path.Combine(ArtifactPath, "Logs");
				Directory.CreateDirectory(LogDirectory);
				File.WriteAllText(Path.Combine(LogDirectory, Name + ".log"), Output);
			}

			FakeAppInstance Instance = new FakeAppInstance(this, (App as FakeAppInstall)?.CommandLine ?? "", ArtifactPath, Output);
			Launched.Add(Instance);
			return Instance;
		}

		public void FullClean()
		{
		}

		public void CleanArtifacts(UnrealAppConfig AppConfiguration = null)
		{
		}

		public void InstallBuild(UnrealAppConfig AppConfiguration)
		{
			InstalledBuilds.Add(AppConfiguration);
		}

		public IAppInstall CreateAppInstall(UnrealAppConfig C)
		{
			return new FakeAppInstall(C.Name, this, C.CommandLine);
		}

		public void CopyAdditionalFiles(IEnumerable<UnrealFileToCopy> FilesToCopy)
		{
		}

		public void Dispose()
		{
		}

		public override string ToString() => Name;
	}

	internal class FakeAppInstall : IAppInstall
	{
		public string Name { get; }
		public ITargetDevice Device { get; }
		public string CommandLine { get; }

		public FakeAppInstall(string InName, ITargetDevice InDevice, string InCommandLine)
		{
			Name = InName;
			Device = InDevice;
			CommandLine = InCommandLine;
		}

		public IAppInstance Run() => Device.Run(this);
	}

	internal class FakeAppInstance : IAppInstance
	{
		public bool HasExited { get; private set; }
		public bool WasKilled { get; private set; }
		public int ExitCode { get; private set; }
		public string StdOut { get; }
		public string CommandLine { get; }
		public string ArtifactPath { get; }
		public ITargetDevice Device { get; }

		public FakeAppInstance(ITargetDevice InDevice, string InCommandLine, string InArtifactPath, string InOutput)
		{
			Device = InDevice;
			CommandLine = InCommandLine;
			ArtifactPath = InArtifactPath;
			StdOut = InOutput;
		}

		public ILogStreamReader GetLogReader() => new DynamicStringReader(() => StdOut);

		public ILogStreamReader GetLogBufferReader() => new DynamicStringReader(() => StdOut);

		public bool WriteOutputToFile(string FilePath)
		{
			if (string.IsNullOrEmpty(StdOut))
			{
				return false;
			}

			Directory.CreateDirectory(Path.GetDirectoryName(FilePath));
			File.WriteAllText(FilePath, StdOut);
			return true;
		}

		public void Kill(bool GenerateDumpOnKill = false)
		{
			if (!HasExited)
			{
				WasKilled = true;
				HasExited = true;
			}
		}

		public int WaitForExit()
		{
			HasExited = true;
			return ExitCode;
		}

		// Simulates the app exiting on its own
		public void Exit(int InExitCode)
		{
			ExitCode = InExitCode;
			HasExited = true;
		}
	}
}
