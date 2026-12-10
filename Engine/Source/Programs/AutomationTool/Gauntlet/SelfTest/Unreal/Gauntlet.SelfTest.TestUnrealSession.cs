// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using System;
using System.Collections.Generic;
using System.Data;
using System.IO;
using System.Linq;
using System.Threading;
using System.Drawing;
using UnrealBuildTool;
using EpicGames.Images;

namespace Gauntlet.SelfTest
{
	/// <summary>
	/// This test validates that the UnrealSession helper class brings everything together correctly
	/// </summary>
	[TestGroup("Unreal", 7)]
	class TestUnrealSession : TestUnrealBase
	{
		protected override bool RequiresBuild => false;

		public override void TickTest()
		{
			AccountPool.Initialize();

			AccountPool.Instance.RegisterAccount(new EpicAccount("Foo", "Bar"));

			string PlatformString = Gauntlet.Globals.Params.ParseValue("Platform", "Win64");
			UnrealTargetPlatform Platform = UnrealTargetPlatform.Parse(PlatformString);

			FakeTargetDevice ClientDevice = new FakeTargetDevice("FakeClient", Platform);
			FakeTargetDevice ServerDevice = new FakeTargetDevice("FakeServer", UnrealTargetPlatform.Win64);
			DevicePool.Instance.RegisterDevice(ClientDevice, new UnrealDeviceTargetConstraint(ClientDevice.Platform.Value));
			DevicePool.Instance.RegisterDevice(ServerDevice, new UnrealDeviceTargetConstraint(ServerDevice.Platform.Value));

			try
			{
				UnrealBuildSource Build = FakeBuildSource.Create(ProjectName, ProjectFile, UnrealPath,
					new FakeBuild(Platform, Configuration, UnrealTargetRole.Client),
					new FakeBuild(UnrealTargetPlatform.Win64, Configuration, UnrealTargetRole.Server));

				// add some common options.
				string ServerArgs = " -nomcp -log";
				string ClientArgs = " -ExecCmds=\"open 127.0.0.1\"";

				// create a new session with client & server roles
				UnrealSessionRole ClientRole = new UnrealSessionRole(UnrealTargetRole.Client, Platform, Configuration, ClientArgs)
				{
					Constraint = new UnrealDeviceTargetConstraint(Platform)
				};
				UnrealSessionRole ServerRole = new UnrealSessionRole(UnrealTargetRole.Server, UnrealTargetPlatform.Win64, Configuration, ServerArgs)
				{
					Constraint = new UnrealDeviceTargetConstraint(UnrealTargetPlatform.Win64)
				};
				UnrealSession Session = new UnrealSession(Build, new[] { ClientRole, ServerRole });

				// launch an instance of this session
				UnrealSessionInstance SessionInstance = Session.LaunchSession();
				if (CheckResult(SessionInstance != null, "Session failed to launch"))
				{
					// check these are both still running
					CheckResult(SessionInstance.ClientsRunning, "Clients exited during test");
					CheckResult(SessionInstance.ServerRunning, "Server exited during test");
					bool OneAppPerDevice = CheckResult(
						ClientDevice.Launched.Count == 1 && ServerDevice.Launched.Count == 1, "Each fake device should launch one app");

					// shutdown the session
					Session.ShutdownSession(true);

					if (OneAppPerDevice)
					{
						CheckResult(ClientDevice.Launched[0].HasExited && ServerDevice.Launched[0].HasExited, "Apps still running after shutdown");
					}
				}
			}
			finally
			{
				AccountPool.Shutdown();
				DevicePool.Shutdown();
			}

			MarkComplete();
		}
	}

	class TestUnrealSessionSaveRoleArtifacts : TestUnrealBase
	{
		protected override bool RequiresBuild => false;
		protected override bool AcceptsBuild => true;

		private bool bUseFakes => string.IsNullOrEmpty(BuildPath);
		private FakeTempFolder FakeFolder;
		private string OutputDir;

		// Cached references to mocked dependencies
		private UnrealSession Session;
		private UnrealSessionRole Client;
		private UnrealSessionRole Server;
		private UnrealTestContext Context;
		private UnrealSessionInstance Instance;

		// Maps a role type to the SessionRole's artifact (saved) directory
		private Dictionary<UnrealTargetRole, DirectoryInfo> SourceArtifactDirectories;

		// Cached references to files on the
		private string ClientCrashReporterFileName;
		private string ClientDummyFileName;
		private string ClientBuildFileName;
		private DirectoryInfo ClientBuildDirectory;

		private string ServerCrashReporterFileName;
		private string ServerDummyFileName;
		private string ServerBuildFileName;
		private DirectoryInfo ServerBuildDirectory;

		public TestUnrealSessionSaveRoleArtifacts()
		{
			SourceArtifactDirectories = new();
		}

		public override bool IsReadyToStart()
		{
			if (!base.IsReadyToStart())
			{
				return false;
			}

			if (!bUseFakes && Utils.SystemHelpers.IsNetworkPath(BuildPath))
			{
				throw new AutomationException("{0} expects to write temp files to the build directory. You to provide a local build path!", this);
			}

			return true;
		}

		public override void TickTest()
		{
			MarkComplete();
		}

		public override bool StartTest(int Pass, int NumPasses)
		{
			if (bUseFakes)
			{
				FakeFolder = new FakeTempFolder();
				OutputDir = Path.Combine(FakeFolder.Path, "Artifacts");
			}
			else
			{
				OutputDir = Path.Combine(Gauntlet.Globals.LogDir, nameof(TestUnrealSessionSaveRoleArtifacts));
			}

			// To test this, we place a few dummy files in the source artifact directory
			// We then call SaveRoleArtifacts and check the destination artifact directory
			// to verify files appeared as we would expect.
			// We also verify the source files are kept and the source screenshots are removed.

			try
			{
				if (Directory.Exists(OutputDir))
				{
					Directory.Delete(OutputDir, true);
				}

				if (bUseFakes)
				{
					MockFakeDependencies();
				}
				else
				{
					MockDependencies();
				}

				// Generate some files in the source artifact directory
				List<FileInfo> SourceArtifacts = CreateSourceArtifacts(out List<FileInfo> ScreenshotSources);

				// Call SaveRoleArtifacts
				List<UnrealRoleArtifacts> Artifacts = Session.SaveRoleArtifacts(Context, Instance, OutputDir).ToList();

				// SaveRoleArtifacts keeps archived sources; only screenshots are removed
				bool bScreenshotsDeleted = VerifySourceFilesAreDeleted(ScreenshotSources);
				bool bSourcesKept = VerifySourceFilesAreKept(SourceArtifacts);
				if (!bScreenshotsDeleted || !bSourcesKept)
				{
					return false;
				}

				// Verify files exist in the destination location
				if (!VerifyArtifactsAreInDestinationDirectory(Artifacts))
				{
					Log.Error("Failed to verify SaveRoleArtifacts moved over all expected artifact files. See above for details.");
					return false;
				}

			}
			finally
			{
				// Avoid dirtying the build folder; the mock may have thrown before the build files were created
				if (ClientBuildDirectory != null && ClientBuildFileName != null)
				{
					FileInfo ClientBuildFile = new(Path.Combine(ClientBuildDirectory.FullName, ClientBuildFileName));
					if (ClientBuildFile.Exists)
					{
						ClientBuildFile.Delete();
					}
				}

				if (ServerBuildDirectory != null && ServerBuildFileName != null)
				{
					FileInfo ServerBuildFile = new(Path.Combine(ServerBuildDirectory.FullName, ServerBuildFileName));
					if (ServerBuildFile.Exists)
					{
						ServerBuildFile.Delete();
					}
				}

				FakeFolder?.Dispose();
				FakeFolder = null;
			}

			InnerStatus = TestStatus.Complete;
			return true;
		}

		private void MockDependencies()
		{
			UnrealTargetPlatform Platform = UnrealTargetPlatform.Win64;
			UnrealBuildSource Build = new(ProjectName, ProjectFile, UnrealPath, UsesSharedBuildType, BuildPath);
			DevicePool.Instance.SetLocalOptions(Gauntlet.Globals.TempDir, false, null);

			Dictionary<UnrealTargetRole, UnrealTestRoleContext> RoleContexts = CreateRoles(Platform);
			List<UnrealSessionRole> Roles = new() { Client, Server };

			Session = new UnrealSession(Build, Roles);
			Session.TryReserveDevices();

			TargetDeviceWindows ClientDevice = (TargetDeviceWindows)Session.UnrealDeviceReservation.ReservedDevices[0];
			TargetDeviceWindows ServerDevice = (TargetDeviceWindows)Session.UnrealDeviceReservation.ReservedDevices[1];
			ClientDevice.PopulateDirectoryMappings(Path.Combine(BuildPath, "WindowsClient", ProjectName));
			ServerDevice.PopulateDirectoryMappings(Path.Combine(BuildPath, "WindowsServer", ProjectName));

			// SessionInstance
			UnrealSessionInstance.RoleInstance ClientRoleInstance = new(Client, GetAppInstanceForDevice(ClientDevice, Build.BuildName));
			UnrealSessionInstance.RoleInstance ServerRoleInstance = new(Server, GetAppInstanceForDevice(ServerDevice, Build.BuildName));

			AssignSessionState(Build, RoleContexts, ClientRoleInstance, ServerRoleInstance);
		}

		private void MockFakeDependencies()
		{
			UnrealTargetPlatform Platform = UnrealTargetPlatform.Win64;
			UnrealBuildSource Build = FakeBuildSource.Create(ProjectName, ProjectFile, UnrealPath,
				new FakeBuild(Platform, Configuration, UnrealTargetRole.Client),
				new FakeBuild(Platform, Configuration, UnrealTargetRole.Server));

			Dictionary<UnrealTargetRole, UnrealTestRoleContext> RoleContexts = CreateRoles(Platform);
			Session = new UnrealSession(Build, new List<UnrealSessionRole> { Client, Server });

			UnrealSessionInstance.RoleInstance ClientRoleInstance = CreateFakeRoleInstance(Client, Build.BuildName);
			UnrealSessionInstance.RoleInstance ServerRoleInstance = CreateFakeRoleInstance(Server, Build.BuildName);

			AssignSessionState(Build, RoleContexts, ClientRoleInstance, ServerRoleInstance);
		}

		private UnrealSessionInstance.RoleInstance CreateFakeRoleInstance(UnrealSessionRole Role, string BuildName)
		{
			string RoleName = Role.RoleType.ToString();
			FakeTargetDevice Device = new("Fake" + RoleName, Role.Platform.Value)
			{
				ArtifactPath = Path.Combine(FakeFolder.Path, RoleName, "Saved"),
				Output = "Foo Log"
			};
			Device.DirectoryMappings[EIntendedBaseCopyDirectory.Build] = Path.Combine(FakeFolder.Path, RoleName, "Build");

			return new UnrealSessionInstance.RoleInstance(Role, Device.Run(Device.CreateAppInstall(new UnrealAppConfig { Name = BuildName })));
		}

		private void AssignSessionState(UnrealBuildSource Build, Dictionary<UnrealTargetRole, UnrealTestRoleContext> RoleContexts,
			UnrealSessionInstance.RoleInstance ClientRoleInstance, UnrealSessionInstance.RoleInstance ServerRoleInstance)
		{
			UnrealSessionInstance.RoleInstance[] RoleInstances = { ClientRoleInstance, ServerRoleInstance };

			ClientBuildDirectory = new(ClientRoleInstance.AppInstance.Device.GetPlatformDirectoryMappings()[EIntendedBaseCopyDirectory.Build]);
			ServerBuildDirectory = new(ServerRoleInstance.AppInstance.Device.GetPlatformDirectoryMappings()[EIntendedBaseCopyDirectory.Build]);

			SourceArtifactDirectories.Add(Client.RoleType, new DirectoryInfo(ClientRoleInstance.AppInstance.ArtifactPath));
			SourceArtifactDirectories.Add(Server.RoleType, new DirectoryInfo(ServerRoleInstance.AppInstance.ArtifactPath));

			// Fake mode has no log folder; SaveRoleArtifacts reads LogDir on Horde build machines
			Context = new UnrealTestContext(Build, RoleContexts, new UnrealTestOptions { LogDir = bUseFakes ? OutputDir : null });
			Instance = new UnrealSessionInstance(RoleInstances);
		}

		private Dictionary<UnrealTargetRole, UnrealTestRoleContext> CreateRoles(UnrealTargetPlatform Platform)
		{
			// Set up roles
			UnrealDeviceTargetConstraint DefaultConstraint = new UnrealDeviceTargetConstraint(UnrealTargetPlatform.Win64);
			List<EIntendedBaseCopyDirectory> DefaultAdditionalDirectories = new();
			Client = new UnrealSessionRole(UnrealTargetRole.Client, Platform, Configuration, null)
			{
				Constraint = DefaultConstraint,
				AdditionalArtifactDirectories = DefaultAdditionalDirectories
			};
			Server = new UnrealSessionRole(UnrealTargetRole.Server, Platform, Configuration, null)
			{
				Constraint = DefaultConstraint,
				AdditionalArtifactDirectories = DefaultAdditionalDirectories
			};

			// TestContext
			UnrealTestRoleContext ClientContext = new();
			ClientContext.Type = Client.RoleType;
			ClientContext.Platform = Platform;
			ClientContext.Configuration = Client.Configuration;

			UnrealTestRoleContext ServerContext = new();
			ServerContext.Type = Server.RoleType;
			ServerContext.Platform = Platform;
			ServerContext.Configuration = Server.Configuration;

			return new()
			{
				{ Client.RoleType, ClientContext },
				{ Server.RoleType, ServerContext }
			};
		}

		private List<FileInfo> CreateSourceArtifacts(out List<FileInfo> ScreenshotSources)
		{
			DirectoryInfo ClientArtifactSource = SourceArtifactDirectories[UnrealTargetRole.Client];
			DirectoryInfo ServerArtifactSource = SourceArtifactDirectories[UnrealTargetRole.Server];
			string CrashReporterPath = Path.Combine("Config", "CrashReportClient", "UECC-Windows-ABCabc123");

			// Client
			DirectoryInfo ClientCrashReporterDirectory = new(Path.Combine(ClientArtifactSource.FullName, CrashReporterPath));
			FileInfo ClientFileWithinLongCrashReporterDirectory = CreateDummyFileInDirectory(ClientCrashReporterDirectory);
			FileInfo ClientBasicFile = CreateDummyFileInDirectory(ClientArtifactSource);
			FileInfo ClientBuildFile = CreateDummyFileInDirectory(ClientBuildDirectory);
			ClientCrashReporterFileName = ClientFileWithinLongCrashReporterDirectory.Name;
			ClientDummyFileName = ClientBasicFile.Name;
			ClientBuildFileName = ClientBuildFile.Name;

			Client.AdditionalArtifactDirectories.Add(EIntendedBaseCopyDirectory.Build);

			// Create a couple images for the client - these should get converted to .jpgs and an animated .webp
			DirectoryInfo ScreenshotDirectory = new(Path.Combine(ClientArtifactSource.FullName, "Screenshots", "Windows"));
			FileInfo RedImage = CreateDummyPNGInDirectory("Red", ScreenshotDirectory);
			FileInfo BlueImage = CreateDummyPNGInDirectory("Blue", ScreenshotDirectory);

			// Server
			DirectoryInfo ServerCrashReporterDirectory = new(Path.Combine(ServerArtifactSource.FullName, CrashReporterPath));
			FileInfo ServerFileWithinLongCrashReporterDirectory = CreateDummyFileInDirectory(ServerCrashReporterDirectory);
			FileInfo ServerBasicFile = CreateDummyFileInDirectory(ServerArtifactSource);
			FileInfo ServerBuildFile = CreateDummyFileInDirectory(ServerBuildDirectory);
			ServerCrashReporterFileName = ServerFileWithinLongCrashReporterDirectory.Name;
			ServerDummyFileName = ServerBasicFile.Name;
			ServerBuildFileName = ServerBuildFile.Name;

			Server.AdditionalArtifactDirectories.Add(EIntendedBaseCopyDirectory.Build);

			ScreenshotSources = new List<FileInfo>() { RedImage, BlueImage };

			return new List<FileInfo>()
			{
				// Build files created to test AdditionalArtifactDirectories should be copied and not moved, so don't include them here
				ClientFileWithinLongCrashReporterDirectory, ClientBasicFile,
				ServerFileWithinLongCrashReporterDirectory, ServerBasicFile
			};
		}

		private bool VerifyArtifactsAreInDestinationDirectory(List<UnrealRoleArtifacts> Artifacts)
		{
			UnrealRoleArtifacts ClientArtifacts = Artifacts.Where(Role => Role.SessionRole.RoleType == UnrealTargetRole.Client).First();
			UnrealRoleArtifacts ServerArtifacts = Artifacts.Where(Role => Role.SessionRole.RoleType == UnrealTargetRole.Server).First();

			DirectoryInfo ClientDirectory = new(ClientArtifacts.ArtifactPath);
			DirectoryInfo ServerDirectory = new(ServerArtifacts.ArtifactPath);
			string TruncatedCrashReporterPath = Path.Combine("Config", "CrashReportClient", "UECC-Windows-00");

			FileInfo ClientCrashReporterFile = new(Path.Combine(ClientDirectory.FullName, TruncatedCrashReporterPath, ClientCrashReporterFileName));
			FileInfo ClientBasicFile = new(Path.Combine(ClientDirectory.FullName, ClientDummyFileName));
			FileInfo ClientBuildFile = new(Path.Combine(ClientDirectory.FullName, "Build", ClientBuildFileName));

			// We should see the .pngs were converted to .jpgs and a .webp file in the root directory
			DirectoryInfo ScreenshotDirectory = new(Path.Combine(ClientDirectory.FullName, "Screenshots", "Windows"));
			FileInfo RedImage = new(Path.Combine(ScreenshotDirectory.FullName, "Red.jpg"));
			FileInfo BlueImage = new(Path.Combine(ScreenshotDirectory.FullName, "Blue.jpg"));
			FileInfo TestAnimation = new(Path.Combine(ClientDirectory.FullName, "ClientTest.webp"));

			FileInfo ServerCrashReporterFile = new(Path.Combine(ServerDirectory.FullName, TruncatedCrashReporterPath, ServerCrashReporterFileName));
			FileInfo ServerBasicFile = new(Path.Combine(ServerDirectory.FullName, ServerDummyFileName));
			FileInfo ServerBuildFile = new(Path.Combine(ServerDirectory.FullName, "Build", ServerBuildFileName));

			// A log for each process should also be generated
			FileInfo ClientLog = new(Path.Combine(ClientDirectory.FullName, "ClientOutput.log"));
			FileInfo ServerLog = new(Path.Combine(ServerDirectory.FullName, "ServerOutput.log"));

			List<FileInfo> FilesToVerifyExist = new()
			{
				ClientCrashReporterFile, ClientBasicFile, ClientBuildFile, ClientLog,
				ServerCrashReporterFile, ServerBasicFile, ServerBuildFile, ServerLog,
				RedImage, BlueImage, TestAnimation,
			};

			bool bSucceeded = true;
			foreach (FileInfo File in FilesToVerifyExist)
			{
				if (!File.Exists)
				{
					bSucceeded = false;
					Log.Error("Unable locate file {File}", File);
				}
			}

			return bSucceeded;
		}

		private WindowsAppInstance GetAppInstanceForDevice(TargetDeviceWindows Device, string BuildName)
		{
			string ArtifactPath = Path.Combine(Device.LocalCachePath, "UserDir", "Saved");

			// This lets us mock the call to StdOut
			FileInfo Log = new(Path.Combine(ArtifactPath, "Logs", "Output.log"));
			Log.Directory.Create();
			File.WriteAllText(Log.FullName, "Foo Log");

			WindowsAppInstall Install = new WindowsAppInstall(BuildName, ProjectName, Device)
			{
				ArtifactPath = ArtifactPath
			};

			LongProcessResult DummyProcess = new("cmd", "/C echo Dummy", CommandUtils.ERunOptions.NoStdOutRedirect);
			WindowsAppInstance AppInstance = new(Install, DummyProcess, Log.FullName);

			// This is a pretty dumb workaround, but the log file reader runs on a separate thread.
			// We need to wait a few seconds to avoid accidentally moving the file in SaveRoleArtifacts
			// before the thread has had time to map the contents to the stdout
			Thread.Sleep(5000);
			return AppInstance;
		}

		private FileInfo CreateDummyFileInDirectory(DirectoryInfo Directory)
		{
			if(!Directory.Exists)
			{
				Directory.Create();
			}

			FileInfo DummyFile = new FileInfo(Path.Combine(Directory.FullName, Path.GetRandomFileName()));
			File.WriteAllText(DummyFile.FullName, "Foo");

			return DummyFile;
		}

		private FileInfo CreateDummyPNGInDirectory(string BrushColor, DirectoryInfo Directory)
		{
			if (!Directory.Exists)
			{
				Directory.Create();
			}

			string ImagePath = Path.Combine(Directory.FullName, BrushColor + ".png");
			Color NamedColor = Color.FromName(BrushColor);
			ImageUtils.SaveSolidColorImage(ImagePath, 16, 16, NamedColor.R, NamedColor.G, NamedColor.B);

			return new FileInfo(ImagePath);
		}

		bool VerifySourceFilesAreKept(IEnumerable<FileInfo> SourceFiles)
		{
			bool bSucceeded = true;
			foreach (FileInfo File in SourceFiles)
			{
				File.Refresh();
				bSucceeded &= CheckResult(File.Exists, "Source artifact {0} should be kept", File);
			}

			return bSucceeded;
		}

		bool VerifySourceFilesAreDeleted(IEnumerable<FileInfo> SourceFiles)
		{
			bool bSucceeded = true;
			foreach(FileInfo File in SourceFiles)
			{
				File.Refresh();
				if(File.Exists)
				{
					Log.Error("Source artifact file {File} should no longer exist, but was found!", File);
					bSucceeded = false;
				}
			}

			return bSucceeded;
		}
	}
}
