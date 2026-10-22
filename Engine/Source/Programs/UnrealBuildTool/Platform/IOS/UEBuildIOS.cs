// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text;
using EpicGames.Core;
using EpicGames.SourceGenerators.Annotations;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	public partial struct UnrealArch
	{
		// @todo add x64 simulators to run on old macs?
		/// <summary>
		/// IOS Simulator
		/// </summary>
		public static UnrealArch IOSSimulator { get; } = FindOrAddByName("iossimulator", isX64: false);

		/// <summary>
		/// TVOS Simulator
		/// </summary>
		public static UnrealArch TVOSSimulator { get; } = FindOrAddByName("tvossimulator", isX64: false);

		private static readonly IReadOnlyDictionary<UnrealArch, string> s_appleToolchainArchitectures = new Dictionary<UnrealArch, string>()
		{
			{ UnrealArch.Arm64,         "arm64" },
			{ UnrealArch.X64,           "x86_64" },
			{ UnrealArch.IOSSimulator,  "arm64" },
			{ UnrealArch.TVOSSimulator, "arm64" },
		};

		/// <summary>
		/// Apple-specific low level name for the generic platforms
		/// </summary>
		public string AppleName
		{
			get
			{
				if (s_appleToolchainArchitectures.ContainsKey(this))
				{
					return s_appleToolchainArchitectures[this];
				}

				throw new BuildException($"Unknown architecture {ToString()} passed to UnrealArch.AppleName");
			}
		}
	}

#pragma warning disable IDE1006, SA1305 // Rules classes are used by Build.cs and Target.cs files, so their names can't change
	/// <summary>
	/// IOS-specific target settings
	/// </summary>
	[ReadOnlyWrapper]
	public partial class IOSTargetRules : AppleTargetRules
	{
		/// <summary>
		///
		/// </summary>
		public bool bShipForBitcode { get; set; } = false;

		/// <summary>
		/// If true, then a stub IPA will be generated when compiling is done (minimal files needed for a valid IPA).
		/// </summary>
		[CommandLine("-CreateStub", Value = "true")]
		public bool bCreateStubIPA { get; set; } = false;

		/// <summary>
		/// Whether to generate a native Xcode project as a wrapper for the framework.
		/// </summary>
		public bool bGenerateFrameworkWrapperProject { get; set; } = false;

		/// <summary>
		/// Don't generate crashlytics data
		/// </summary>
		[CommandLine("-alwaysgeneratedsym", Value = "true")]
		[CommandLine("-EnableDSYM", Value = "true")]
		[XmlConfigFile(Category = "BuildConfiguration", Name = "bUseDSYMFiles")]
		public bool bGeneratedSYM { get; set; } = false;

		/// <summary>
		/// Don't generate crashlytics data
		/// </summary>
		[CommandLine("-skipcrashlytics")]
		public bool bSkipCrashlytics { get; set; } = false;

		/// <summary>
		/// Mark the build for distribution
		/// </summary>
		[CommandLine("-distribution")]
		public bool bForDistribution { get; set; } = false;

		/// <summary>
		/// Manual override for the provision to use. Should be a full path.
		/// </summary>
		[CommandLine("-ImportProvision=")]
		public string? ImportProvision { get; set; } = null;

		/// <summary>
		/// Imports the given certificate (inc private key) into a temporary keychain before signing.
		/// </summary>
		[CommandLine("-ImportCertificate=")]
		public string? ImportCertificate { get; set; } = null;

		/// <summary>
		/// Password for the imported certificate
		/// </summary>
		[CommandLine("-ImportCertificatePassword=")]
		public string? ImportCertificatePassword { get; set; } = null;

		/// <summary>
		/// Enables runtime ray tracing support.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableRayTracing")]
		public bool bEnableRayTracing { get; set; } = false;

		/// <summary>
		/// Whether the Metal Mobile SM6 renderer is enabled. Also implies ray tracing support.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsMetalMobileSM6")]
		public bool bSupportsMetalMobileSM6 { get; set; } = false;

		/// <summary>
		/// Cached project settings for the target (set in ResetTarget)
		/// </summary>
		public IOSProjectSettings? ProjectSettings { get; set; } = null;

		/// <summary>
		/// Constructor
		/// </summary>
		public IOSTargetRules()
		{
			string? addressSanitizer = Environment.GetEnvironmentVariable("ENABLE_ADDRESS_SANITIZER");
			if (addressSanitizer != null && addressSanitizer == "YES")
			{
				bEnableAddressSanitizer = true;
			}

			string? threadSanitizer = Environment.GetEnvironmentVariable("ENABLE_THREAD_SANITIZER");
			if (threadSanitizer != null && threadSanitizer == "YES")
			{
				bEnableThreadSanitizer = true;
			}

			string? undefSanitizerMode = Environment.GetEnvironmentVariable("ENABLE_UNDEFINED_BEHAVIOR_SANITIZER");
			if (undefSanitizerMode != null && undefSanitizerMode == "YES")
			{
				bEnableUndefinedBehaviorSanitizer = true;
			}
		}
	}

	/// <summary>
	/// Read-only wrapper for IOS-specific target settings
	/// </summary>
	public partial class ReadOnlyIOSTargetRules
	{
#pragma warning disable CS1591
		/// <summary>The runtime version parsed from the wrapped project settings.</summary>
		public float RuntimeVersion => Single.Parse(Inner.ProjectSettings!.RuntimeVersion, System.Globalization.CultureInfo.InvariantCulture);
#pragma warning restore CS1591
	}
#pragma warning restore IDE1006, SA1305

	/// <summary>
	/// Stores project-specific IOS settings. Instances of this object are cached by IOSPlatform.
	/// </summary>
	public class IOSProjectSettings
	{
		/// <summary>
		/// The cached project file location
		/// </summary>
		public readonly FileReference? ProjectFile;

		/// <summary>
		/// Whether to build the iOS project as a framework.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bBuildAsFramework")]
		[CommandLine("-build-as-framework")]
		public readonly bool BuildAsFramework = false;

		/// <summary>
		/// Whether to generate a native Xcode project as a wrapper for the framework.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bGenerateFrameworkWrapperProject")]
		public readonly bool GenerateFrameworkWrapperProject = false;

		/// <summary>
		/// Whether to generate a dSYM file or not.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bGeneratedSYMFile")]
		[CommandLine("-generatedsymfile")]
		public readonly bool GenerateDsymFile = false;

		/// <summary>
		/// Whether to generate a dSYM bundle (as opposed to single file dSYM)
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bGeneratedSYMBundle")]
		[CommandLine("-generatedsymbundle")]
		public readonly bool GenerateDsymBundle = false;

		/// <summary>
		/// Whether to generate a dSYM file or not.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bGenerateCrashReportSymbols")]
		public readonly bool GenerateCrashReportSymbols = false;

		/// <summary>
		/// The minimum supported version
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "MinimumiOSVersion")]
		private readonly string? _minimumIOSVersion = null;

		/// <summary>
		/// Whether to support iPhone
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsIPhone")]
		private readonly bool _supportsIPhone = true;

		/// <summary>
		/// Whether to support iPad
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsIPad")]
		private readonly bool _supportsIPad = true;

		/// <summary>
		/// additional linker flags for shipping
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "AdditionalShippingLinkerFlags")]
		public readonly string AdditionalShippingLinkerFlags = "";

		/// <summary>
		/// additional linker flags for non-shipping
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "AdditionalLinkerFlags")]
		public readonly string AdditionalLinkerFlags = "";

		/// <summary>
		/// mobile provision to use for code signing
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "MobileProvision")]
		public readonly string MobileProvision = "";

		/// <summary>
		/// signing certificate to use for code signing
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "SigningCertificate")]
		public readonly string SigningCertificate = "";

		/// <summary>
		/// true if notifications are enabled
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableStoreKitSupport")]
		public readonly bool EnableStoreKitSupport = true;

		/// <summary>
		/// true if notifications are enabled
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableRemoteNotificationsSupport")]
		public readonly bool NotificationsEnabled = false;

		/// <summary>
		/// true if notifications are enabled
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableBackgroundFetch")]
		public readonly bool BackgroundFetchEnabled = false;

		/// <summary>
		/// true if iTunes file sharing support is enabled
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsITunesFileSharing")]
		public readonly bool FileSharingEnabled = false;

		/// <summary>
		/// true if the iOS app should adopt the UIScene-based lifecycle (TN3187). Compile-time only.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bUseSceneBasedLifecycle")]
		public readonly bool UseSceneBasedLifecycle = false;

		/// <summary>
		/// The bundle identifier
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleIdentifier")]
		public readonly string BundleIdentifier = "";

		/// <summary>
		/// true if using Xcode managed provisioning, else false
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bAutomaticSigning")]
		public readonly bool AutomaticSigning = false;

		/// <summary>
		/// The IOS Team ID
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "IOSTeamID")]
		public readonly string TeamID = "";

		/// <summary>
		/// true to change FORCEINLINE to a regular INLINE.
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bDisableForceInline")]
		public readonly bool DisableForceInline = false;

		/// <summary>
		/// true if IDFA are enabled
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableAdvertisingIdentifier")]
		public readonly bool EnableAdvertisingIdentifier = false;

		/// <summary>
		/// true when building for distribution
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Game, "/Script/UnrealEd.ProjectPackagingSettings", "ForDistribution")]
		public readonly bool ForDistribution = false;

		/// <summary>
		/// override for the app's display name if different from the project name
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Game, "/Script/UnrealEd.ProjectPackagingSettings", "BundleName")]
		public readonly string BundleName = "";

		/// <summary>
		/// longer display name than BundleName if needed
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Game, "/Script/UnrealEd.ProjectPackagingSettings", "BundleDisplayName")]
		public readonly string BundleDisplayName = "";

		/// <summary>
		/// Which version of the iOS to allow at run time
		/// </summary>
		public virtual string RuntimeVersion
		{
			get
			{
				switch (_minimumIOSVersion)
				{
					case "IOS_15":
						return "15.0";
					case "IOS_16":
						return "16.0";
					case "IOS_17":
						return "17.0";
					case "IOS_18":
						return "18.0";
					case "IOS_26":
						return "26.0";
					case "IOS_Minimum":
					default:
						if (String.IsNullOrEmpty(_minimumIOSVersion) || _minimumIOSVersion.StartsWith("IOS_", StringComparison.Ordinal))
						{
							return UEBuildPlatformSDK.GetSDKForPlatform("IOS")!.GetSoftwareInfo()!.Min!;
						}
						else
						{
							// Assume the user is overriding the defaults, ie: "17.4.1"
							return _minimumIOSVersion;
						}
				}
			}
		}

		/// <summary>
		/// Enables iOS 16 dynamic linker workaround
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableIOS16DynLinkerBugWAR")]
		public readonly bool EnableIOS16DynLinkerBugWAR = false;

		/// <summary>
		/// which devices the game is allowed to run on
		/// </summary>
		public virtual string RuntimeDevices
		{
			get
			{
				if (_supportsIPad && !_supportsIPhone)
				{
					return "2";
				}
				else if (!_supportsIPad && _supportsIPhone)
				{
					return "1";
				}
				else
				{
					return "1,2";
				}
			}
		}

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="ProjectFile">The project file to read settings for</param>
		/// <param name="Bundle">Bundle identifier needed when project file is empty</param>
		public IOSProjectSettings(FileReference? ProjectFile, string? Bundle)
			: this(ProjectFile, UnrealTargetPlatform.IOS, Bundle)
		{
		}

		/// <summary>
		/// Protected constructor. Used by TVOSProjectSettings.
		/// </summary>
		/// <param name="ProjectFile">The project file to read settings for</param>
		/// <param name="Platform">The platform to read settings for</param>
		/// <param name="Bundle">Bundle identifier needed when project file is empty</param>
		protected IOSProjectSettings(FileReference? ProjectFile, UnrealTargetPlatform Platform, string? Bundle)
		{
			this.ProjectFile = ProjectFile;
			ConfigCache.ReadSettings(DirectoryReference.FromFile(ProjectFile), Platform, this);
			if ((ProjectFile == null || String.IsNullOrEmpty(ProjectFile.FullName)) && !String.IsNullOrEmpty(Bundle))
			{
				BundleIdentifier = Bundle;
			}

			string projectName = (ProjectFile != null) ? ProjectFile.GetFileNameWithoutAnyExtensions() : "UnrealGame";
			BundleIdentifier = BundleIdentifier.Replace("[PROJECT_NAME]", projectName, System.StringComparison.Ordinal).Replace("_", "", StringComparison.Ordinal);
		}
	}

	/// <summary>
	/// IOS provisioning data
	/// </summary>
	class IOSProvisioningData
	{
		public string? SigningCertificate;
		public FileReference? MobileProvisionFile;
		public string? MobileProvisionUUID;
		public string? MobileProvisionName;
		public string? TeamUUID;
		public string? BundleIdentifier;
		public bool HaveCertificate = false;

		public string? MobileProvision => MobileProvisionFile?.GetFileName();

		public IOSProvisioningData(IOSProjectSettings projectSettings, bool forDistribution, ILogger logger)
			: this(projectSettings, false, forDistribution, logger)
		{
		}

		protected IOSProvisioningData(IOSProjectSettings projectSettings, bool isTVOS, bool forDistribution, ILogger logger)
		{
			SigningCertificate = projectSettings.SigningCertificate;
			string? mobileProvision = projectSettings.MobileProvision;

			FileReference? projectFile = projectSettings.ProjectFile;
			CodeSigningConfig.Initialize(projectFile, isTVOS);

			if (!String.IsNullOrEmpty(SigningCertificate))
			{
				// TODO: Verify if there are side-effects that require these methods to run.
				_ = AppleCodeSign.FindCertificates();
				_ = AppleCodeSign.FindProvisions(projectSettings.BundleIdentifier, forDistribution, out _);
			}
			else
			{
				SigningCertificate = forDistribution ? "iPhone Distribution" : "iPhone Developer";
				HaveCertificate = true;
			}

			if (!String.IsNullOrEmpty(mobileProvision))
			{
				FileReference possibleMobileProvisionFile = FileReference.Combine(AppleExports.GetProvisionDirectory(), mobileProvision);
				if (FileReference.Exists(possibleMobileProvisionFile))
				{
					MobileProvisionFile = possibleMobileProvisionFile;
				}
			}

			if (MobileProvisionFile == null || !HaveCertificate)
			{

				SigningCertificate = "";
				MobileProvisionFile = null;
				logger.LogInformation("Provision not specified or not found for {Project}, searching for compatible match...", ((projectFile != null) ? projectFile.GetFileNameWithoutAnyExtensions() : "UnrealGame"));

				_ = AppleCodeSign.FindCertAndProvision(projectSettings.BundleIdentifier, out MobileProvisionFile, out SigningCertificate);

				if (MobileProvisionFile != null)
				{
					logger.LogInformation("Provision found for {Project}, Provision: {Provision}, Certificate: {Certificate}", ((projectFile != null) ? projectFile.GetFileNameWithoutAnyExtensions() : "UnrealGame"), MobileProvisionFile, SigningCertificate);
				}
			}

			// add to the dictionary
			SigningCertificate = SigningCertificate.Replace("\"", "", StringComparison.Ordinal);

			// read the provision to get the UUID
			if (MobileProvisionFile == null)
			{
				logger.LogInformation("No matching provision file was discovered for {ProjectFile}. Please ensure you have a compatible provision installed.", projectFile);
			}
			else if (!FileReference.Exists(MobileProvisionFile))
			{
				logger.LogInformation("Selected mobile provision for {ProjectFile} ({MobileProvisionFile}) was not found. Please ensure you have a compatible provision installed.", projectFile, MobileProvisionFile);
			}
			else
			{
				byte[] allBytes = FileReference.ReadAllBytes(MobileProvisionFile);

				uint startIndex = (uint)allBytes.Length;
				uint endIndex = (uint)allBytes.Length;

				for (uint i = 0; i + 4 < allBytes.Length; i++)
				{
					if (allBytes[i] == '<' && allBytes[i + 1] == '?' && allBytes[i + 2] == 'x' && allBytes[i + 3] == 'm' && allBytes[i + 4] == 'l')
					{
						startIndex = i;
						break;
					}
				}

				if (startIndex < allBytes.Length)
				{
					for (uint i = startIndex; i + 7 < allBytes.Length; i++)
					{
						if (allBytes[i] == '<' && allBytes[i + 1] == '/' && allBytes[i + 2] == 'p' && allBytes[i + 3] == 'l' && allBytes[i + 4] == 'i' && allBytes[i + 5] == 's' && allBytes[i + 6] == 't' && allBytes[i + 7] == '>')
						{
							endIndex = i + 7;
							break;
						}
					}
				}

				if (startIndex < allBytes.Length && endIndex < allBytes.Length)
				{
					byte[] textBytes = new byte[endIndex - startIndex];
					Buffer.BlockCopy(allBytes, (int)startIndex, textBytes, 0, (int)(endIndex - startIndex));

					string allText = Encoding.UTF8.GetString(textBytes);
					int idx = allText.IndexOf("<key>UUID</key>", StringComparison.Ordinal);
					if (idx > 0)
					{
						idx = allText.IndexOf("<string>", idx, StringComparison.Ordinal);
						if (idx > 0)
						{
							idx += "<string>".Length;
							MobileProvisionUUID = allText.Substring(idx, allText.IndexOf("</string>", idx, StringComparison.Ordinal) - idx);
						}
					}
					idx = allText.IndexOf("<key>com.apple.developer.team-identifier</key>", StringComparison.Ordinal);
					if (idx > 0)
					{
						idx = allText.IndexOf("<string>", idx, StringComparison.Ordinal);
						if (idx > 0)
						{
							idx += "<string>".Length;
							TeamUUID = allText.Substring(idx, allText.IndexOf("</string>", idx, StringComparison.Ordinal) - idx);
						}
					}
					idx = allText.IndexOf("<key>application-identifier</key>", StringComparison.Ordinal);
					if (idx > 0)
					{
						idx = allText.IndexOf("<string>", idx, StringComparison.Ordinal);
						if (idx > 0)
						{
							idx += "<string>".Length;
							string fullID = allText.Substring(idx, allText.IndexOf("</string>", idx, StringComparison.Ordinal) - idx);
							BundleIdentifier = fullID.Substring(fullID.IndexOf('.', StringComparison.Ordinal) + 1);
						}
					}
					idx = allText.IndexOf("<key>Name</key>", StringComparison.Ordinal);
					if (idx > 0)
					{
						idx = allText.IndexOf("<string>", idx, StringComparison.Ordinal);
						if (idx > 0)
						{
							idx += "<string>".Length;
							MobileProvisionName = allText.Substring(idx, allText.IndexOf("</string>", idx, StringComparison.Ordinal) - idx);
						}
					}
				}

				if (String.IsNullOrEmpty(MobileProvisionUUID) || String.IsNullOrEmpty(TeamUUID))
				{
					SigningCertificate = null;
					logger.LogInformation("Failed to parse the mobile provisioning profile.");
				}
			}
		}
	}

	class IOSArchitectureConfig : AppleArchitectureConfig
	{
		public IOSArchitectureConfig()
			: base([UnrealArch.Arm64, UnrealArch.IOSSimulator])
		{

		}

		public override UnrealArchitectures ActiveArchitectures(FileReference? ProjectFile, string? TargetName)
		{
			// always use arm64 unless overridden on command line
			return new UnrealArchitectures(UnrealArch.Arm64);
		}
	}

	class IOSPlatform : AppleBuildPlatform
	{
		readonly List<IOSProjectSettings> _cachedProjectSettings = [];
		readonly List<IOSProjectSettings> _cachedProjectSettingsByBundle = [];
		readonly Dictionary<string, IOSProvisioningData> _provisionCache = [];

		public IOSPlatform(UEBuildPlatformSDK inSDK, ILogger logger)
			: this(inSDK, UnrealTargetPlatform.IOS, logger)
		{
		}

		protected IOSPlatform(UEBuildPlatformSDK inSDK, UnrealTargetPlatform targetPlatform, ILogger logger)
			: base(targetPlatform, inSDK, new IOSArchitectureConfig(), logger)
		{
		}

		public override List<FileReference> FinalizeBinaryPaths(FileReference BinaryName, FileReference? ProjectFile, ReadOnlyTargetRules Target)
		{
			List<FileReference> binaryPaths = [];
			if (Target.bShouldCompileAsDLL)
			{
				binaryPaths.Add(FileReference.Combine(BinaryName.Directory, Target.Configuration.ToString(), Target.Name + ".framework", Target.Name));
			}
			else
			{
				binaryPaths.Add(BinaryName);
			}
			return binaryPaths;
		}

		public override void ResetTarget(TargetRules Target)
		{
			base.ResetTarget(Target);
			
			// (IWYU builds produce no binaries, so there is nothing to deploy)
			Target.bDeployAfterCompile = !Target.bIWYU;

			Target.IOSPlatform.ProjectSettings = ((IOSPlatform)GetBuildPlatform(Target.Platform)).ReadProjectSettings(Target.ProjectFile);

			if (AppleExports.CreatingAppOnWindows(Target.ProjectFile))
			{
				// In apple on windows mode, if we are stripping the executable, or if the project requested it, or if it's a buildmachine, generate the dsym
				if (Target.IOSPlatform.bStripSymbols || Target.IOSPlatform.ProjectSettings.GenerateDsymFile || Unreal.IsBuildMachine())
				{
					Target.IOSPlatform.bGeneratedSYM = true;
				}
			}

			// Set bShouldCompileAsDLL when building as a framework
			Target.bShouldCompileAsDLL = Target.IOSPlatform.ProjectSettings.BuildAsFramework;
		}

		public override void ValidateTarget(TargetRules Target)
		{
			base.ValidateTarget(Target);

			if (Target.bShouldCompileAsDLL)
			{
				int previousDefinition = Target.GlobalDefinitions.FindIndex(s => s.Contains("BUILD_EMBEDDED_APP", StringComparison.Ordinal));
				if (previousDefinition >= 0)
				{
					Target.GlobalDefinitions.RemoveAt(previousDefinition);
				}

				Target.GlobalDefinitions.Add("BUILD_EMBEDDED_APP=1");

				if (Target.Platform == UnrealTargetPlatform.IOS)
				{
					Target.ExportPublicHeader = "Headers/PreIOSEmbeddedView.h";
				}
			}

			Target.bCheckSystemHeadersForModification = false;

			if (Target.bIWYU && Target.Platform == UnrealTargetPlatform.IOS)
			{
				IWYUToolChain.ValidateTarget(Target);
				// IWYU always takes IOSToolChain's local-SDK arguments, so the portable toolchain's module flags would be mixed in
				Target.IOSPlatform.bUsePortableToolchain = false;
			}

			if (Target.StaticAllocator == StaticAllocatorType.None)
			{
				// Prefer MB2 as MB3 requires extended virtual address space entitlement
				Target.StaticAllocator = StaticAllocatorType.Binned2;
			}
		}

		public override void ValidateModule(UEBuildModule Module, ReadOnlyTargetRules Target, ILogger Logger)
		{
			base.ValidateModule(Module, Target, Logger);

			// @todo temporarily disabling due to VisionOS rquiring newer Xcode than this will allow - we may remove this entirely
#if false
			if (BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac && !Target.IOSPlatform.bSkipClangValidation)
			{
				ApplePlatformSDK SDK = (ApplePlatformSDK?)GetSDK() ?? new ApplePlatformSDK(Logger);
				foreach (FileReference LibLoc in Module.PublicLibraries)
				{
					switch (LibLoc.GetExtension())
					{
						case ".a":
							{
								// When static lib, grep it
								string Args = "-c \"strings ";
								Args += LibLoc.FullName;
								Args += " | grep -m1 -i \\(clang\"";
								string StdOutResult = Utils.RunLocalProcessAndReturnStdOut("bash", Args);
								if (String.IsNullOrEmpty(StdOutResult))
								{
									continue;
								}

								// This Regex will extract a 2-4 segment version code from string containing a 2-5 segment code 
								// ie: if given string: "Apple clang version 14.0.0 (clang-1400.0.17.3.1)"
								//     it'll extract: "1400.0.17.3"  (note the dropped 5th segment)
								Match M = Regex.Match(StdOutResult, @"(\(clang-(?<ver>\d+.\d+(.(\d+))?(.(\d+))?)(.(\d+))?\))");
								if (M.Success)
								{
									string LibString = M.Groups["ver"].ToString();
									Version? LibVersion = new Version(LibString);
									if (LibVersion != null && LibVersion > SDK.MinimumStaticLibClangVersion)
									{
										throw new BuildException("iOS Static Library:'{0}' is built with a version of clang newer than UE supports ({1} > {2}). \nPlease rebuild {3} with the minimum supported version of Xcode/clang.", LibLoc.GetFileName(), LibString, SDK.MinimumStaticLibClangVersion, LibLoc);
									}
								}
							}
							break;

						default:
							// For now, we don't validate any other types of libs (dylib, Framework, etc)
							break;
					}
				}
			}
#endif
		}

		public override AppleTargetRules GetAppleTargetRules(TargetRules Target)
		{
			return Target.IOSPlatform;
		}

		public override ReadOnlyAppleTargetRules GetAppleTargetRules(ReadOnlyTargetRules Target)
		{
			return Target.IOSPlatform;
		}

		/// <summary>
		/// Determines if the given name is a build product for a target.
		/// </summary>
		/// <param name="FileName">The name to check</param>
		/// <param name="NamePrefixes">Target or application names that may appear at the start of the build product name (eg. "UnrealEditor", "ShooterGameEditor")</param>
		/// <param name="NameSuffixes">Suffixes which may appear at the end of the build product name</param>
		/// <returns>True if the string matches the name of a build product, false otherwise</returns>
		public override bool IsBuildProduct(string FileName, string[] NamePrefixes, string[] NameSuffixes)
		{
			return base.IsBuildProduct(FileName, NamePrefixes, NameSuffixes)
				|| IsBuildProductName(FileName, NamePrefixes, NameSuffixes, ".stub")
				|| IsBuildProductName(FileName, NamePrefixes, NameSuffixes, ".dSYM.zip")
				|| IsBuildProductName(FileName, NamePrefixes, NameSuffixes, ".o");
		}

		public IOSProjectSettings ReadProjectSettings(FileReference? projectFile, string? bundle = "")
		{
			IOSProjectSettings? projectSettings = null;

			// Use separate lists to prevent an overridden Bundle id polluting the standard project file. 
			bool cacheByBundle = !String.IsNullOrEmpty(bundle);
			if (cacheByBundle)
			{
				lock (_cachedProjectSettingsByBundle)
				{
					projectSettings = _cachedProjectSettingsByBundle.FirstOrDefault(x => x.ProjectFile == projectFile && x.BundleIdentifier == bundle);
					if (projectSettings == null)
					{
						projectSettings = CreateProjectSettings(projectFile, bundle);
						_cachedProjectSettingsByBundle.Add(projectSettings);
					}
				}
			}
			else
			{
				lock (_cachedProjectSettings)
				{
					projectSettings = _cachedProjectSettings.FirstOrDefault(x => x.ProjectFile == projectFile);
					if (projectSettings == null)
					{
						projectSettings = CreateProjectSettings(projectFile, bundle);
						_cachedProjectSettings.Add(projectSettings);
					}
				}
			}

			return projectSettings;
		}

		/// <summary>
		/// Checks if bindless is enabled for any supported iOS shader platform.
		/// Returns true if framework should be included for iOS.
		/// </summary>
		private static bool ShouldIncludeMetalShaderConverterForIOS(ReadOnlyTargetRules target)
		{
			// Read Engine config hierarchy for iOS platform
			ConfigHierarchy ini = ConfigCache.ReadHierarchy(
				ConfigHierarchyType.Engine,
				DirectoryReference.FromFile(target.ProjectFile),
				UnrealTargetPlatform.IOS);

			// Read platform support settings from IOSRuntimeSettings
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsMetal", out bool supportsMetal);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsMetalMobileSM5", out bool supportsMetalMobileSM5);
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bSupportsMetalMobileSM6", out bool supportsMetalMobileSM6);

			// Check each shader platform: bindless must be enabled AND platform must be supported
			// METAL_ES3_1_IOS
			if (supportsMetal)
			{
				if (ini.TryGetValue("ShaderPlatformConfig METAL_ES3_1_IOS", "BindlessConfiguration", out string? es31Config) &&
					!String.IsNullOrEmpty(es31Config) && !es31Config.Equals("Disabled", StringComparison.OrdinalIgnoreCase))
				{
					return true;
				}
			}

			// METAL_SM5_IOS
			if (supportsMetalMobileSM5)
			{
				if (ini.TryGetValue("ShaderPlatformConfig METAL_SM5_IOS", "BindlessConfiguration", out string? sm5Config) &&
					!String.IsNullOrEmpty(sm5Config) && !sm5Config.Equals("Disabled", StringComparison.OrdinalIgnoreCase))
				{
					return true;
				}
			}

			// METAL_SM6_IOS
			if (supportsMetalMobileSM6)
			{
				if (ini.TryGetValue("ShaderPlatformConfig METAL_SM6_IOS", "BindlessConfiguration", out string? sm6Config) &&
					!String.IsNullOrEmpty(sm6Config) && !sm6Config.Equals("Disabled", StringComparison.OrdinalIgnoreCase))
				{
					return true;
				}
			}

			return false;
		}

		protected virtual IOSProjectSettings CreateProjectSettings(FileReference? ProjectFile, string? Bundle)
		{
			return new IOSProjectSettings(ProjectFile, Bundle);
		}

		public IOSProvisioningData ReadProvisioningData(FileReference? projectFile, bool forDistribution = false, string? bundle = "")
		{
			IOSProjectSettings projectSettings = ReadProjectSettings(projectFile, bundle);
			return ReadProvisioningData(projectSettings, forDistribution);
		}

		public IOSProvisioningData ReadProvisioningData(IOSProjectSettings projectSettings, bool forDistribution = false)
		{
			string provisionKey = projectSettings.BundleIdentifier + " " + forDistribution.ToString();

			IOSProvisioningData? provisioningData;

			lock (_provisionCache)
			{
				if (!_provisionCache.TryGetValue(provisionKey, out provisioningData))
				{
					provisioningData = CreateProvisioningData(projectSettings, forDistribution);
					_provisionCache.Add(provisionKey, provisioningData);
				}
			}
			return provisioningData;
		}

		protected virtual IOSProvisioningData CreateProvisioningData(IOSProjectSettings ProjectSettings, bool forDistribution)
		{
			return new IOSProvisioningData(ProjectSettings, forDistribution, Logger);
		}

		public override string[] GetDebugInfoExtensions(ReadOnlyTargetRules InTarget, UEBuildBinaryType InBinaryType)
		{
			if (InTarget.IOSPlatform.bGeneratedSYM)
			{
				IOSProjectSettings projectSettings = ReadProjectSettings(InTarget.ProjectFile);

				// which format?
				if (projectSettings.GenerateDsymBundle)
				{
					return [".dSYM.zip"];
				}
				else
				{
					return [".dSYM"];
				}
			}

			return [];
		}

		public override bool CanUseXGE()
		{
			return BuildHostPlatform.Current.Platform == UnrealTargetPlatform.Mac;
		}

		public static bool HasCustomIcons(DirectoryReference projectDirectoryName, ILogger logger)
		{
			string iconDir = Path.Combine(projectDirectoryName.FullName, "Build", "IOS", "Resources", "Graphics");
			if (Directory.Exists(iconDir))
			{
				foreach (string f in Directory.EnumerateFiles(iconDir))
				{
					if (f.Contains("Icon", StringComparison.Ordinal) && Path.GetExtension(f).Contains(".png", StringComparison.Ordinal))
					{
						logger.LogInformation("Requiring custom build because project {Project} has custom icons", Path.GetFileName(projectDirectoryName.FullName));
						return true;
					}
				}
			}
			return false;
		}

		/// <summary>
		/// Check for the default configuration
		/// return true if the project uses the default build config
		/// </summary>
		public override bool HasDefaultBuildConfig(UnrealTargetPlatform Platform, DirectoryReference ProjectDirectoryName)
		{
			string[] boolKeys = [
				"bShipForBitcode", "bGeneratedSYMFile",
				"bGeneratedSYMBundle", "bEnableRemoteNotificationsSupport", "bEnableCloudKitSupport",
				"bGenerateCrashReportSymbols", "bEnableBackgroundFetch"
			];
			string[] stringKeys = [
				"MinimumiOSVersion",
				"AdditionalLinkerFlags",
				"AdditionalShippingLinkerFlags"
			];

			// check for custom icons
			if (HasCustomIcons(ProjectDirectoryName, Logger))
			{
				return false;
			}

			// look up iOS specific settings
			if (!DoProjectSettingsMatchDefault(Platform, ProjectDirectoryName, "/Script/IOSRuntimeSettings.IOSRuntimeSettings",
					boolKeys, null, stringKeys))
			{
				return false;
			}

			// check the base settings
			return base.HasDefaultBuildConfig(Platform, ProjectDirectoryName);
		}

		/// <summary>
		/// Check for the build requirement due to platform requirements
		/// return true if the project requires a build
		/// </summary>
		public override bool RequiresBuild(UnrealTargetPlatform Platform, DirectoryReference ProjectDirectoryName)
		{
			// check for custom icons
			return HasCustomIcons(ProjectDirectoryName, Logger);
		}

		public override bool ShouldCompileMonolithicBinary(UnrealTargetPlatform InPlatform)
		{
			// This platform currently always compiles monolithic
			return true;
		}

		/// <summary>
		/// Modify the rules for a newly created module, where the target is a different host platform.
		/// This is not required - but allows for hiding details of a particular platform.
		/// </summary>
		/// <param name="ModuleName">The name of the module</param>
		/// <param name="Rules">The module rules</param>
		/// <param name="Target">The target being build</param>
		public override void ModifyModuleRulesForOtherPlatform(string ModuleName, ModuleRules Rules, ReadOnlyTargetRules Target)
		{
			bool isPlatformAvailableForTarget = UEBuildPlatform.IsPlatformAvailableForTarget(Platform, Target, ignoreSDKCheck: true);
			bool isPlatformAvailableForTargetWithSDK = UEBuildPlatform.IsPlatformAvailableForTarget(Platform, Target);

			// don't do any target platform stuff if SDK is not available
			if (!isPlatformAvailableForTarget)
			{
				return;
			}
			
			// no iOS tools on Windows Arm64
			bool isWindowsArm64 = (Target.Platform == UnrealTargetPlatform.Win64 && Target.Architecture == UnrealArch.Arm64);
			if (isWindowsArm64)
			{
				return;
			}		

			AddPlatformStaticShaders(Target, Rules, []);

			if (Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Mac)
			{
				bool buildShaderFormats = Target.bForceBuildShaderFormats;
				if (!Target.bBuildRequiresCookedData && Target.Type != TargetType.Program)
				{
					if (ModuleName == "TargetPlatform")
					{
						buildShaderFormats = true;
					}
				}

				if (!Target.bBuildRequiresCookedData && Target.bBuildDeveloperTools)
				{
					if (ModuleName == "Engine")
					{
						Rules.DynamicallyLoadedModuleNames.Add("IOSTargetPlatformSettings");
						Rules.DynamicallyLoadedModuleNames.Add("TVOSTargetPlatformSettings");

						if (isPlatformAvailableForTargetWithSDK)
						{
							Rules.DynamicallyLoadedModuleNames.Add("IOSTargetPlatform");
							Rules.DynamicallyLoadedModuleNames.Add("IOSTargetPlatformControls");
							Rules.DynamicallyLoadedModuleNames.Add("TVOSTargetPlatform");
							Rules.DynamicallyLoadedModuleNames.Add("TVOSTargetPlatformControls");
						}
					}
					else if (ModuleName == "TargetPlatform")
					{
						if (isPlatformAvailableForTargetWithSDK)
						{
							Rules.DynamicallyLoadedModuleNames.Add("TextureFormatASTC");
							Rules.DynamicallyLoadedModuleNames.Add("TextureFormatETC2");
							if (Target.bCompileAgainstEngine)
							{
								Rules.DynamicallyLoadedModuleNames.Add("AudioFormatADPCM");
							}
						}
					}
				}

				// allow standalone tools to use targetplatform modules, without needing Engine
				if (ModuleName == "TargetPlatform")
				{
					if (Target.bForceBuildTargetPlatforms)
					{
						Rules.DynamicallyLoadedModuleNames.Add("IOSTargetPlatformSettings");
						Rules.DynamicallyLoadedModuleNames.Add("TVOSTargetPlatformSettings");

						if (isPlatformAvailableForTargetWithSDK)
						{
							Rules.DynamicallyLoadedModuleNames.Add("IOSTargetPlatform");
							Rules.DynamicallyLoadedModuleNames.Add("IOSTargetPlatformControls");
							Rules.DynamicallyLoadedModuleNames.Add("TVOSTargetPlatform");
							Rules.DynamicallyLoadedModuleNames.Add("TVOSTargetPlatformControls");
						}
					}

					if (buildShaderFormats)
					{
						Rules.DynamicallyLoadedModuleNames.Add("MetalShaderFormat");
					}
				}

				if (ModuleName == "UnrealEd" && isPlatformAvailableForTargetWithSDK)
				{
					Rules.DynamicallyLoadedModuleNames.Add("IOSPlatformEditor");
				}
			}
		}

		public override void ModifyModuleRulesForActivePlatform(string ModuleName, ModuleRules Rules, ReadOnlyTargetRules Target)
		{
			if (ModuleName == "Launch")
			{
				Rules.PrivateDependencyModuleNames.AddRange([
					"AudioMixerAudioUnit",
					"LaunchDaemonMessages",
				]);

				Rules.DynamicallyLoadedModuleNames.AddRange([
					"IOSLocalNotification",
					"IOSRuntimeSettings",
				]);

				// needed for Metal layer
				Rules.PublicFrameworks.Add("QuartzCore");

				IOSProjectSettings projectSettings = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(Target.Platform)).ReadProjectSettings(Target.ProjectFile);
				if (projectSettings.EnableIOS16DynLinkerBugWAR &&
					Target.Platform == UnrealTargetPlatform.IOS)
				{
					Rules.PublicDependencyModuleNames.Add("Interpose");
				}
			}
		}

		/// <summary>
		/// Whether this platform should create debug information or not
		/// </summary>
		/// <param name="Target">The target being built</param>
		/// <returns>bool    true if debug info should be generated, false if not</returns>
		public override bool ShouldCreateDebugInfo(ReadOnlyTargetRules Target)
		{
			return true;
		}

		/// <summary>
		/// Setup the target environment for building
		/// </summary>
		/// <param name="Target">Settings for the target being compiled</param>
		/// <param name="CompileEnvironment">The compile environment for this target</param>
		/// <param name="LinkEnvironment">The link environment for this target</param>
		public override void SetUpEnvironment(ReadOnlyTargetRules Target, CppCompileEnvironment CompileEnvironment, LinkEnvironment LinkEnvironment)
		{
			base.SetUpEnvironment(Target, CompileEnvironment, LinkEnvironment);

			IOSProjectSettings projectSettings = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(Target.Platform)).ReadProjectSettings(Target.ProjectFile);
			if (!ProjectFileGenerator.GenerateProjectFiles)
			{
				Logger.LogInformation("Compiling against OS Version {RuntimeVersion} [minimum allowed at runtime]", projectSettings.RuntimeVersion);
			}

			CompileEnvironment.Definitions.Add("PLATFORM_IOS=1");
			CompileEnvironment.Definitions.Add("UE_PLATFORM_IOS=1");
			// set a define that is _only_ on iPhones, and not AppleTV, etc
			if (Target.Platform == UnrealTargetPlatform.IOS)
			{
				CompileEnvironment.Definitions.Add("UE_PLATFORM_IOS_ONLY=1");
			}

			CompileEnvironment.Definitions.Add("WITH_EDITOR=0");
			CompileEnvironment.Definitions.Add("USE_NULL_RHI=0");

			if (projectSettings.NotificationsEnabled)
			{
				CompileEnvironment.Definitions.Add("NOTIFICATIONS_ENABLED=1");
			}
			else
			{
				CompileEnvironment.Definitions.Add("NOTIFICATIONS_ENABLED=0");
			}
			if (projectSettings.BackgroundFetchEnabled)
			{
				CompileEnvironment.Definitions.Add("BACKGROUNDFETCH_ENABLED=1");
			}
			else
			{
				CompileEnvironment.Definitions.Add("BACKGROUNDFETCH_ENABLED=0");
			}
			if (projectSettings.FileSharingEnabled)
			{
				CompileEnvironment.Definitions.Add("FILESHARING_ENABLED=1");
			}
			else
			{
				CompileEnvironment.Definitions.Add("FILESHARING_ENABLED=0");
			}

			CompileEnvironment.Definitions.Add("UE_DISABLE_FORCE_INLINE=" + (projectSettings.DisableForceInline ? "1" : "0"));

			if (Target.Architecture == UnrealArch.IOSSimulator || Target.Architecture == UnrealArch.TVOSSimulator)
			{
				CompileEnvironment.Definitions.Add("WITH_IOS_SIMULATOR=1");
			}
			else
			{
				CompileEnvironment.Definitions.Add("WITH_IOS_SIMULATOR=0");
			}

			if (projectSettings.EnableAdvertisingIdentifier)
			{
				CompileEnvironment.Definitions.Add("ENABLE_ADVERTISING_IDENTIFIER=1");
			}

			// if the project has an Oodle compression Dll, enable the decompressor on IOS
			if (Target.ProjectFile != null)
			{
				DirectoryReference projectDir = Target.ProjectFile.Directory;
				string oodleDllPath = DirectoryReference.Combine(projectDir, "Binaries/ThirdParty/Oodle/Mac/libUnrealPakPlugin.dylib").FullName;
				if (File.Exists(oodleDllPath))
				{
					Logger.LogDebug("        Registering custom oodle compressor for {Platform}", UnrealTargetPlatform.IOS.ToString());
					CompileEnvironment.Definitions.Add("REGISTER_OODLE_CUSTOM_COMPRESSOR=1");
				}
			}

			// convert runtime version into standardized integer
			float targetFloat = Target.IOSPlatform.RuntimeVersion;
			int intPart = (int)targetFloat;
			int fracPart = (int)((targetFloat - intPart) * 10);
			int targetNum = intPart * 10000 + fracPart * 100;
			CompileEnvironment.Definitions.Add("MINIMUM_UE_COMPILED_IOS_VERSION=" + targetNum);

			LinkEnvironment.AdditionalFrameworks.Add(new UEBuildFramework("GameKit"));
			LinkEnvironment.AdditionalFrameworks.Add(new UEBuildFramework("DeviceCheck"));

			if (projectSettings.EnableStoreKitSupport)
			{
				CompileEnvironment.Definitions.Add("UE_WITH_STORE_KIT=1");
				LinkEnvironment.AdditionalFrameworks.Add(new UEBuildFramework("StoreKit"));
			}
			else
			{
				CompileEnvironment.Definitions.Add("UE_WITH_STORE_KIT=0");
			}

			CompileEnvironment.Definitions.Add("UE_IOS_SCENE_LIFECYCLE=" + (projectSettings.UseSceneBasedLifecycle ? "1" : "0"));

			if (Target.IOSPlatform.bEnableRayTracing && Target.IOSPlatform.bSupportsMetalMobileSM6 && Target.Type != TargetType.Server)
			{
				CompileEnvironment.Definitions.Add("RHI_RAYTRACING=1");
			}

			if (ShouldIncludeMetalShaderConverterForIOS(Target))
			{
				CompileEnvironment.Definitions.Add("PLATFORM_SUPPORTS_BINDLESS_RENDERING=1");
			}
		}

		/// <summary>
		/// Setup the binaries for this specific platform.
		/// </summary>
		/// <param name="Target">The target being built</param>
		/// <param name="ExtraModuleNames"></param>
		public override void AddExtraModules(ReadOnlyTargetRules Target, List<string> ExtraModuleNames)
		{
			if (Target.Type != TargetType.Program)
			{
				ExtraModuleNames.Add("IOSPlatformFeatures");
			}
		}

		/// <summary>
		/// Creates a toolchain instance for the given platform.
		/// </summary>
		/// <param name="Target">The target being built</param>
		/// <returns>New toolchain instance.</returns>
		public override UEToolChain CreateToolChain(ReadOnlyTargetRules Target)
		{
			ClangToolChainOptions options = GetToolChainOptionsForSanitizers(Target);
			IOSProjectSettings projectSettings = ReadProjectSettings(Target.ProjectFile);
			IOSToolChain toolChain = new(Target, projectSettings, options, Logger);
			if (Target.bIWYU)
			{
				return new IWYUToolChain(Target, toolChain, Logger);
			}
			return toolChain;
		}

		/// <inheritdoc/>
		public override void Deploy(TargetReceipt Receipt)
		{
			if (!Receipt.HasValueForAdditionalProperty("CompileAsDll", "true"))
			{
				new UEDeployIOS(Logger).PrepTargetForDeployment(Receipt);
			}
		}
	}

	class IOSPlatformFactory : UEBuildPlatformFactory
	{
		public override UnrealTargetPlatform TargetPlatform => UnrealTargetPlatform.IOS;

		/// <summary>
		/// Register the platform with the UEBuildPlatform class
		/// </summary>
		public override void RegisterBuildPlatforms(ILogger Logger)
		{
			ApplePlatformSDK sdk = new(Logger);

			// Register this build platform for IOS
			UEBuildPlatform.RegisterBuildPlatform(new IOSPlatform(sdk, Logger), Logger);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.IOS, UnrealPlatformGroup.Apple);
			UEBuildPlatform.RegisterPlatformWithGroup(UnrealTargetPlatform.IOS, UnrealPlatformGroup.IOS);
		}
	}
}
