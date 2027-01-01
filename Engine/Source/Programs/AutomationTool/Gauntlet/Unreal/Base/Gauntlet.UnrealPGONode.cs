// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Collections.Generic;
using AutomationTool;
using EpicGames.Images;
using UnrealBuildTool;
using System.Diagnostics;
using System.Diagnostics.Eventing.Reader;
using Gauntlet.Utils;

namespace Gauntlet
{
	/// <summary>
	/// What a PGO platform needs to set up a profiling run and collect its results.
	/// </summary>
	public class PGOSettings
	{
		/// <summary>
		/// Directory the platform collects the run's profile data into.
		/// </summary>
		public string ProfileOutputDirectory;

		/// <summary>
		/// Optional name prefix for the collected profile files, on platforms that support it.
		/// </summary>
		public string PgcFilenamePrefix;

		/// <summary>
		/// Optional account sandbox for the profiled client, on platforms that support it.
		/// </summary>
		public string PGOAccountSandbox;

		/// <summary>
		/// Whether to merge the collected raw profiles into the profile the build uses, on platforms that otherwise leave them for the caller to merge.
		/// </summary>
		public bool MergeRawProfiles;
	}

	public class PGOConfig : UnrealTestConfiguration, IAutoParamNotifiable
	{
		/// <summary>
		/// Output directory to write the resulting profile data to.
		/// </summary>
		[AutoParam("")]
		public string ProfileOutputDirectory;

		/// <summary>
		/// Directory to save periodic screenshots to whilst the PGO run is in progress.
		/// </summary>
		[AutoParam("")]
		public string ScreenshotDirectory;

		[AutoParam("")]
		public string PGOAccountSandbox;

		[AutoParam("")]
		public string PgcFilenamePrefix;		

		/// <summary>
		/// Whether to merge the collected raw profiles, on platforms that otherwise leave them for the caller to merge.
		/// </summary>
		[AutoParam(false)]
		public bool MergeRawProfiles;

		public PGOSettings GetPGOSettings()
		{
			return new PGOSettings { ProfileOutputDirectory = ProfileOutputDirectory, PgcFilenamePrefix = PgcFilenamePrefix, PGOAccountSandbox = PGOAccountSandbox, MergeRawProfiles = MergeRawProfiles };
		}

		public virtual void ParametersWereApplied(string[] Params)
		{
			if (String.IsNullOrEmpty(ProfileOutputDirectory))
			{
				throw new AutomationException("ProfileOutputDirectory option must be specified for profiling data");
			}
		}
	}

	public class PGONode<TConfigClass> : UnrealTestNode<TConfigClass> where TConfigClass : PGOConfig, new()
	{
		protected string LocalOutputDirectory;
		internal IPGOPlatform PGOPlatform;
		bool ProcessPGODataFailed = false;

		public PGONode(UnrealTestContext InContext) : base(InContext)
		{
			
		}

		public override TConfigClass GetConfiguration()
		{
			if (CachedConfig != null)
			{
				return CachedConfig as TConfigClass;
			}

			var Config = CachedConfig = base.GetConfiguration();

			// Set max duration to 1 hour
			Config.MaxDuration = 60 * 60;

			// Get output filenames
			LocalOutputDirectory = Path.GetFullPath(Config.ProfileOutputDirectory);

			// Create the local profiling data directory if needed
			if (!Directory.Exists(LocalOutputDirectory))
			{
				Directory.CreateDirectory(LocalOutputDirectory);
			}

			ScreenshotDirectory = Config.ScreenshotDirectory;

			if (!String.IsNullOrEmpty(ScreenshotDirectory))
			{
				if (Directory.Exists(ScreenshotDirectory))
				{
					Directory.Delete(ScreenshotDirectory, true);
				}

				Directory.CreateDirectory(ScreenshotDirectory);
			}

			PGOPlatform = PGOPlatformManager.Configure(Context.GetRoleContext(UnrealTargetRole.Client).Platform, Config.RequireRole(UnrealTargetRole.Client), Config.GetPGOSettings());

			return Config as TConfigClass;

		}

		private DateTime ScreenshotStartTime = DateTime.UtcNow;
		private DateTime ScreenshotTime = DateTime.MinValue;
		private TimeSpan ScreenshotInterval = TimeSpan.FromSeconds(30);
		private const float ScreenshotScale = 1.0f / 3.0f;
		private const int ScreenshotQuality = 30;
		protected string ScreenshotDirectory;
		protected bool ResultsGathered = false;

		protected override TestResult GetUnrealTestResult()
		{
			if (ProcessPGODataFailed)
			{
				return TestResult.Failed;
			}

			return base.GetUnrealTestResult();
		}

		public override void TickTest()
		{
			base.TickTest();

			if (GetTestStatus() == TestStatus.Complete || ResultsGathered)
			{
				if (!ResultsGathered)
				{
					ResultsGathered = true;

					try
					{
						// Gather results and merge PGO data
						Log.Info("Gathering profiling results to {0}", TestInstance.ClientApps[0].ArtifactPath);
						PGOPlatform.GatherResults(TestInstance.ClientApps[0].ArtifactPath);
					}
					catch (Exception Ex)
					{
						ProcessPGODataFailed = true;
						Log.Error("Error getting PGO results: {0}", Ex);
					}

				}

				return;
			}

			// Handle device screenshot update
			TimeSpan Delta = DateTime.Now - ScreenshotTime;
			ITargetDevice Device = TestInstance.ClientApps[0].Device;

			string ImageFilename;
			if (!String.IsNullOrEmpty(ScreenshotDirectory) && Delta >= ScreenshotInterval && Device != null && PGOPlatform.TakeScreenshot(Device, ScreenshotDirectory, out ImageFilename))
			{
				ScreenshotTime = DateTime.Now;

				if (!File.Exists(Path.Combine(ScreenshotDirectory, ImageFilename)))
				{
					Log.Info("PGOPlatform.TakeScreenshot returned true, but output image {0} does not exist! skipping", ImageFilename);
				}
				else if(new FileInfo(Path.Combine(ScreenshotDirectory, ImageFilename)).Length <= 0)
				{
					Log.Info("PGOPlatform.TakeScreenshot returned true, but output image {0} is size 0! skipping", ImageFilename);
				}
				else
				{
					try
					{
						TimeSpan ImageTimestamp = DateTime.UtcNow - ScreenshotStartTime;
						string ImageOutputPath = Path.Combine(ScreenshotDirectory, ImageTimestamp.ToString().Replace(':', '-') + ".jpg");
						ImageUtils.ResaveImageAsJpgWithScaleAndQuality(Path.Combine(ScreenshotDirectory, ImageFilename), ImageOutputPath, ScreenshotScale, ScreenshotQuality);

						// Delete the temporary image file
						try { File.Delete(Path.Combine(ScreenshotDirectory, ImageFilename)); }
						catch (Exception e)
						{
							Log.Warning("Got Exception Deleting temp iamge: {0}", e.ToString());
						}
					}
					catch (Exception e)
					{
						Log.Info("Got Exception Renaming PGO image {0}: {1}", ImageFilename, e.ToString());

						TimeSpan ImageTimestamp = DateTime.UtcNow - ScreenshotStartTime;
						string CopyFileName = Path.Combine(ScreenshotDirectory, ImageTimestamp.ToString().Replace(':', '-') + ".bmp");
						Log.Info("Copying unconverted image {0} to {1}", ImageFilename, CopyFileName);
						try
						{
							File.Copy(Path.Combine(ScreenshotDirectory, ImageFilename), CopyFileName);
						}
						catch (Exception e2)
						{
							Log.Warning("Got Exception copying un-converted screenshot image: {0}", e2.ToString());
						}
					}
				}
			}

		}
	}


	public interface IPGOCustomReplayPlatform
	{
		void ConfigureClientForReplay( PGOConfig Config, UnrealTestRole ClientRole, string LocalReplayFileName );
	}


	public class BasicReplayPGOConfig : PGOConfig
	{
		[AutoParam("")]
		public string LocalReplay;

		[AutoParam("")]
		public string AdditionalCommandLine;

		public override void ParametersWereApplied(string[] Params)
		{
			base.ParametersWereApplied(Params);
			
			// Check that replay file exists if specified
			if (string.IsNullOrEmpty(LocalReplay) || !File.Exists(LocalReplay))
			{
				throw new AutomationException("LocalReplay option must be specified with absolute path to existing replay file");
			}			
		}
	}

	/// <summary>
	/// PGO Profiling Node that runs a replay & gathers the results. Requires an existing build compiled with  -PGOProfile -Configuration=Shipping
	/// e.g. RunUnreal -Test=BasicReplayPGONode -project=MyProject -platform=Win64 -configuration=Shipping -build=MyProject\Saved\StagedBuilds\Windows -LocalReplay=MyProject\Replays\PGO.replay -ProfileOutputDirectory=MyProject\Platforms\Windows\Build\PGO -MaxDuration=7200
	/// </summary>
	public class BasicReplayPGONode : PGONode<BasicReplayPGOConfig>
	{
		public BasicReplayPGONode(UnrealTestContext InContext) : base(InContext)
		{
		}

		public override BasicReplayPGOConfig GetConfiguration()
		{
			if (CachedConfig != null)
			{
				return CachedConfig;
			}
			var Config = base.GetConfiguration();

			// create a client that runs the given replay & then exits when it's finished
			UnrealTestRole ClientRole = Config.RequireRole(UnrealTargetRole.Client);
			ClientRole.CommandLine += $" -Deterministic -ExitAfterReplay -NoCheckpointHangDetector";
			ClientRole.CommandLine += $" {Config.AdditionalCommandLine}";

			if (PGOPlatform is IPGOCustomReplayPlatform PGOCustomReplayPlatform)
			{
				// the platform needs bespoke replay handling
				PGOCustomReplayPlatform.ConfigureClientForReplay(Config, ClientRole, Config.LocalReplay);
			}
			else
			{
				// normal replay handling - copy to the demos folder and then launch from command line
				string ReplayName = Path.GetFileNameWithoutExtension(Config.LocalReplay);
				ClientRole.FilesToCopy.Add(new UnrealFileToCopy(Config.LocalReplay, EIntendedBaseCopyDirectory.Demos, Path.GetFileName(Config.LocalReplay)));
				ClientRole.CommandLine += $" -Replay=\"{ReplayName}\" ";
			}

			return Config;
		}
	}



	/// <summary>
	/// Per-platform PGO profiling: client setup, screenshots, and collecting and merging the client's profile data.
	/// </summary>
	public interface IPGOPlatform
	{
		/// <summary>
		/// Sets up the client role for a profiling run. Tests should call <see cref="PGOPlatformManager.Configure"/>, which validates the settings first.
		/// </summary>
		void ApplyConfiguration(UnrealTestRole ClientRole, PGOSettings Settings);

		/// <summary>
		/// Collects the client's profile data into the settings' output directory, merging it where the platform does.
		/// </summary>
		void GatherResults(string ArtifactPath);

		bool TakeScreenshot(ITargetDevice Device, string ScreenshotDirectory, out string ImageFilename);

		UnrealTargetPlatform GetPlatform();
	}

	/// <summary>
	/// Implemented by PGO platforms that can merge indexed profiles, using the platform toolchain's own merge tool.
	/// The platform profile is the one the platform builds with; an instrumented build may record its toolchain beside it.
	/// </summary>
	public interface IPGOProfileMerger
	{
		/// <summary>
		/// Merges the given indexed profiles into the platform profile OutputProfile.
		/// </summary>
		void MergeProfiles(IReadOnlyList<string> InputProfiles, string OutputProfile);

		/// <summary>
		/// The version of the tool that merges into the given platform profile, or null if it can't be determined.
		/// </summary>
		EpicGames.Core.VersionNumber GetMergeToolVersion(string PlatformProfile);
	}

	/// <summary>
	/// PGO platform manager
	/// </summary>
	public abstract class PGOPlatformManager
	{
		/// <summary>
		/// Sets up a test's client role for a profiling run on the given platform, and returns the platform for collecting the results afterwards.
		/// </summary>
		public static IPGOPlatform Configure(UnrealTargetPlatform Platform, UnrealTestRole ClientRole, PGOSettings Settings)
		{
			if (String.IsNullOrEmpty(Settings.ProfileOutputDirectory))
			{
				throw new AutomationException("A PGO profile output directory must be specified");
			}

			PGOSettings ResolvedSettings = new PGOSettings { ProfileOutputDirectory = Path.GetFullPath(Settings.ProfileOutputDirectory), PgcFilenamePrefix = Settings.PgcFilenamePrefix, PGOAccountSandbox = Settings.PGOAccountSandbox, MergeRawProfiles = Settings.MergeRawProfiles };
			Directory.CreateDirectory(ResolvedSettings.ProfileOutputDirectory);

			IPGOPlatform PGOPlatform = GetPGOPlatform(Platform);
			PGOPlatform.ApplyConfiguration(ClientRole, ResolvedSettings);
			return PGOPlatform;
		}

		public static IPGOPlatform GetPGOPlatform(UnrealTargetPlatform Platform)
		{
			Type PGOPlatformType;
			if (!PGOPlatforms.TryGetValue(Platform, out PGOPlatformType))
			{
				throw new AutomationException("Invalid PGO Platform: {0}", Platform);
			}

			return Activator.CreateInstance(PGOPlatformType) as IPGOPlatform;
		}

		public static IPGOProfileMerger GetProfileMerger(UnrealTargetPlatform Platform)
		{
			return GetPGOPlatform(Platform) as IPGOProfileMerger ?? throw new AutomationException("Merging PGO profiles is not supported on {0}", Platform);
		}

		protected static void RegisterPGOPlatform(UnrealTargetPlatform Platform, Type PGOPlatformType)
		{
			PGOPlatforms[Platform] = PGOPlatformType;
		}

		static Dictionary<UnrealTargetPlatform, Type> PGOPlatforms = new Dictionary<UnrealTargetPlatform, Type>();

		static PGOPlatformManager()
		{
			IEnumerable<IPGOPlatform> DiscoveredPGOPlatforms = Utils.InterfaceHelpers.FindImplementations<IPGOPlatform>();

			foreach (IPGOPlatform PGOPlatform in DiscoveredPGOPlatforms)
			{
				PGOPlatforms[PGOPlatform.GetPlatform()] = PGOPlatform.GetType();
			}

		}

	}

}
