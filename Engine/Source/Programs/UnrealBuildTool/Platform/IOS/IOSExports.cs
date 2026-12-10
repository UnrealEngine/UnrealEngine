// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text;
using System.Xml.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Public IOS functions exposed to UAT
	/// </summary>
	public static class IOSExports
	{
		/// <summary>
		/// 
		/// </summary>
		/// <param name="inProject"></param>
		/// <param name="distribution"></param>
		/// <param name="mobileProvision"></param>
		/// <param name="signingCertificate"></param>
		/// <param name="teamUUID"></param>
		/// <param name="automaticSigning"></param>
		public static void GetProvisioningData(FileReference inProject, bool distribution, out string? mobileProvision, out string? signingCertificate, out string? teamUUID, out bool automaticSigning)
		{
			IOSProjectSettings projectSettings = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.IOS)).ReadProjectSettings(inProject);
			if (projectSettings == null)
			{
				mobileProvision = null;
				signingCertificate = null;
				teamUUID = null;
				automaticSigning = false;
				return;
			}
			if (projectSettings.AutomaticSigning)
			{
				mobileProvision = null;
				signingCertificate = null;
				teamUUID = projectSettings.TeamID;
				automaticSigning = true;
			}
			else
			{
				IOSProvisioningData data = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(UnrealTargetPlatform.IOS)).ReadProvisioningData(projectSettings, distribution);
				if (data == null)
				{ // no provisioning, swith to automatic
					mobileProvision = null;
					signingCertificate = null;
					teamUUID = projectSettings.TeamID;
					automaticSigning = true;
				}
				else
				{
					mobileProvision = data.MobileProvision;
					signingCertificate = data.SigningCertificate;
					teamUUID = data.TeamUUID;
					automaticSigning = false;
				}
			}
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="config"></param>
		/// <param name="projectFile"></param>
		/// <param name="inProjectName"></param>
		/// <param name="inProjectDirectory"></param>
		/// <param name="executable"></param>
		/// <param name="inEngineDir"></param>
		/// <param name="forDistribution"></param>
		/// <param name="cookFlavor"></param>
		/// <param name="isDataDeploy"></param>
		/// <param name="createStubIPA"></param>
		/// <param name="buildReceiptFileName"></param>
		/// <param name="logger">Logger for output</param>
		/// <returns></returns>
		public static bool PrepForUATPackageOrDeploy(UnrealTargetConfiguration config, FileReference projectFile, string inProjectName, DirectoryReference inProjectDirectory, FileReference executable, DirectoryReference inEngineDir, bool forDistribution, string cookFlavor, bool isDataDeploy, bool createStubIPA, FileReference buildReceiptFileName, ILogger logger)
		{
			TargetReceipt receipt = TargetReceipt.Read(buildReceiptFileName);
			return new UEDeployIOS(logger).PrepForUATPackageOrDeploy(config, projectFile, inProjectName, inProjectDirectory.FullName, executable, inEngineDir.FullName, createStubIPA, receipt);
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="projectFile"></param>
		/// <param name="config"></param>
		/// <param name="projectDirectory"></param>
		/// <param name="isUnrealGame"></param>
		/// <param name="gameName"></param>
		/// <param name="isClient"></param>
		/// <param name="projectName"></param>
		/// <param name="inEngineDir"></param>
		/// <param name="appDirectory"></param>
		/// <param name="receipt"></param>
		/// <param name="logger">Logger for output</param>
		/// <returns></returns>
		public static bool GeneratePList(FileReference projectFile, UnrealTargetConfiguration config, DirectoryReference projectDirectory, bool isUnrealGame, string gameName, bool isClient, string projectName, DirectoryReference inEngineDir, DirectoryReference appDirectory, TargetReceipt receipt, ILogger logger)
		{
			return new UEDeployIOS(logger).GeneratePList(projectFile, config, projectDirectory.FullName, isUnrealGame, gameName, isClient, projectName, inEngineDir.FullName, appDirectory.FullName, receipt);
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="platformType"></param>
		/// <param name="sourceFile"></param>
		/// <param name="targetFile"></param>
		/// <param name="logger"></param>
		public static void StripSymbols(UnrealTargetPlatform platformType, FileReference sourceFile, FileReference targetFile, ILogger logger)
		{
			CreateSymbolStripper(platformType, logger)(sourceFile, targetFile);
		}

		/// <summary>
		/// Reads the project settings and creates the toolchain once, returning a delegate that strips a single file with it. The delegate can
		/// be invoked concurrently for different files; creating it is not thread safe, so do that on a single thread.
		/// </summary>
		/// <param name="platformType">The Apple platform to strip for</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>A delegate taking the source and target file</returns>
		public static System.Action<FileReference, FileReference> CreateSymbolStripper(UnrealTargetPlatform platformType, ILogger logger)
		{
			IOSProjectSettings projectSettings = ((IOSPlatform)UEBuildPlatform.GetBuildPlatform(platformType)).ReadProjectSettings(null);
			IOSToolChain toolChain = new(null, projectSettings, ClangToolChainOptions.None, logger);
			if (!File.Exists(Path.Combine(AppleToolChainSettings.ToolchainDir.FullName, "strip")))
			{
				throw new BuildException("Unable to find the strip tool in {0}", AppleToolChainSettings.ToolchainDir.FullName);
			}
			return (sourceFile, targetFile) => toolChain.StripSymbols(sourceFile, targetFile);
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="projectFile"></param>
		/// <param name="executable"></param>
		/// <param name="stageDirectory"></param>
		/// <param name="platform"></param>
		/// <param name="logger"></param>
		public static void GenerateAssetCatalog(FileReference projectFile, FileReference executable, DirectoryReference stageDirectory, UnrealTargetPlatform platform, ILogger logger)
		{
			// Determine whether the user has modified icons that require a remote Mac to build.
			bool userImagesExist = false;
			DirectoryReference resourcesDir = IOSToolChain.GenerateAssetCatalog(projectFile, platform, ref userImagesExist);

			// Don't attempt to do anything remotely if the user is using the default UE images.
			if (!userImagesExist)
			{
				return;
			}

			// Also don't attempt to use a remote Mac if packaging for TVOS on PC.
			if (platform == UnrealTargetPlatform.TVOS && BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Mac)
			{
				return;
			}

			// Compile the asset catalog immediately
			if (BuildHostPlatform.Current.Platform != UnrealTargetPlatform.Mac)
			{
				FileReference outputFile = FileReference.Combine(stageDirectory, "Assets.car");

				RemoteMac remote = new(projectFile, logger);
				remote.RunAssetCatalogTool(platform, resourcesDir, outputFile, logger);
			}
			else
			{
				// Get the output file
				FileReference outputFile = IOSToolChain.GetAssetCatalogFile(platform, executable);

				// Delete the Assets.car file to force the asset catalog to build every time, because
				// removals of files or copies of icons (for instance) with a timestamp earlier than
				// the last generated Assets.car will result in nothing built.
				if (FileReference.Exists(outputFile))
				{
					FileReference.Delete(outputFile);
				}

				// Run the process locally. Utils.RunLocalProcess takes ownership of the Process and disposes it
				// internally, so nothing here may touch it (not even StartInfo) once that call returns.
				// Resolve everything that can throw BEFORE constructing the Process, so a failure here can't
				// leak an undisposed instance.
				string processFileName = "/usr/bin/xcrun";
				string processArguments = IOSToolChain.GetAssetCatalogArgs(platform, resourcesDir.FullName, outputFile.Directory.FullName);

				Process process = new();
				process.StartInfo.FileName = processFileName;
				process.StartInfo.Arguments = processArguments;
				process.StartInfo.UseShellExecute = false;

				// capture actool's stdout/stderr so a real compile failure (bad icon dimensions, missing
				// Contents.json, unsupported idiom, etc.) has actionable diagnostics, not just an exit code
				StringBuilder capturedOutput = new();
				DataReceivedEventHandler onOutput = (sender, args) =>
				{
					if (args.Data != null)
					{
						logger.LogInformation("{Output}", args.Data);
						lock (capturedOutput)
						{
							capturedOutput.AppendLine(args.Data);
						}
					}
				};
				process.OutputDataReceived += onOutput;
				process.ErrorDataReceived += onOutput;

				// actool can hang forever if CoreSimulatorService is wedged on the host (resolving device idioms
				// for the asset catalog kickstarts it via XPC); bound it so a bad Mac fails the build instead of
				// hanging the farm node indefinitely.
				int exitCode = Utils.RunLocalProcess(process, TimeSpan.FromMinutes(5));
				if (exitCode != 0)
				{
					throw new BuildException("Failed to generate the asset catalog (exit code {0}): {1} {2}\n{3}", exitCode, processFileName, processArguments, capturedOutput.ToString());
				}
			}
		}

		/// <summary>
		/// Set a secondary remote Mac to retrieve built data on a remote Mac.
		/// </summary>
		/// <returns></returns>

		public static void SetSecondaryRemoteMac(string clientPlatform, FileReference projectFile, ILogger logger)
		{
			RemoteMac remote = new(projectFile, logger, null, true, true);
			remote.RetrieveFilesGeneratedOnPrimaryMac(projectFile, logger, clientPlatform);

			RemoteMac secondaryRemote = new(projectFile, logger, null, false);
			secondaryRemote.UploadToSecondaryMac(projectFile, logger);
		}

		/// <summary>
		/// Prepare the build and project on a Remote Mac to be able to debug an iOS or tvOS package built remotely
		/// </summary>
		/// <param name="clientPlatform">TargetPlatform, iOS or tvOS</param>
		/// <param name="projectFile">Location of .uproject file</param>
		/// <param name="logger">A logger</param>
		/// <returns></returns>
		public static void PrepareRemoteMacForDebugging(string clientPlatform, FileReference projectFile, ILogger logger)
		{
			RemoteMac remote = new(projectFile, logger);
			remote.PrepareToDebug(clientPlatform, logger);
		}

		/// <summary>
		/// 
		/// </summary>
		/// <param name="platform"></param>
		/// <param name="platformGameConfig"></param>
		/// <param name="appName"></param>
		/// <param name="mobileProvisionFile"></param>
		/// <param name="forDistribution"></param>
		/// <param name="intermediateDir"></param>
		public static void WriteEntitlements(UnrealTargetPlatform platform, ConfigHierarchy platformGameConfig,
		string appName, FileReference? mobileProvisionFile, bool forDistribution, string intermediateDir)
		{
			// get some info from the mobileprovisioning file
			// the iCloud identifier and the bundle id may differ
			string iCloudContainerIdentifier = "";
			string iCloudContainerIdentifiersXML = "<array><string>iCloud.$(CFBundleIdentifier)</string></array>";
			string ubiquityContainerIdentifiersXML = "<array><string>iCloud.$(CFBundleIdentifier)</string></array>";
			string iCloudServicesXML = "<array><string>CloudKit</string><string>CloudDocuments</string></array>";
			string ubiquityKVStoreIdentifiersXML = "\t<string>$(TeamIdentifierPrefix)$(CFBundleIdentifier)</string>";

			string outputFileName = Path.Combine(intermediateDir, appName + ".entitlements");

			if (mobileProvisionFile != null && File.Exists(mobileProvisionFile.FullName))
			{
				Console.WriteLine("Write entitlements from provisioning file {0}", mobileProvisionFile);

				MobileProvisionContents mobileProvisionContent = MobileProvisionContents.Read(mobileProvisionFile);

				iCloudContainerIdentifier = mobileProvisionContent.GetNodeValueByName("com.apple.developer.icloud-container-identifiers");
				iCloudContainerIdentifiersXML = mobileProvisionContent.GetNodeXMLValueByName("com.apple.developer.icloud-container-identifiers");

				string entitlementXML = mobileProvisionContent.GetNodeXMLValueByName("com.apple.developer.icloud-services");

				if (!entitlementXML.Contains('*', StringComparison.Ordinal) || platform == UnrealTargetPlatform.TVOS)
				{
					// for iOS, replace the generic value (*) with the default
					iCloudServicesXML = entitlementXML;
				}

				entitlementXML = mobileProvisionContent.GetNodeXMLValueByName("com.apple.developer.ubiquity-container-identifiers");
				if (!entitlementXML.Contains('*', StringComparison.Ordinal) || !forDistribution)
				{
					// for distribution, replace the generic value (*) with the default
					ubiquityContainerIdentifiersXML = entitlementXML;
				}

				entitlementXML = mobileProvisionContent.GetNodeXMLValueByName("com.apple.developer.ubiquity-kvstore-identifier");
				if (!entitlementXML.Contains('*', StringComparison.Ordinal) || !forDistribution)
				{
					// for distribution, replace the generic value (*) with the default
					ubiquityKVStoreIdentifiersXML = entitlementXML;
				}
			}
			else
			{
				Console.WriteLine("Couldn't locate the mobile provisioning file {0}", mobileProvisionFile);
			}

			// write the entitlements file
			{
				bool cloudKitSupported = false;
				platformGameConfig.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableCloudKitSupport", out cloudKitSupported);
				Directory.CreateDirectory(Path.GetDirectoryName(outputFileName)!);
				// we need to have something so Xcode will compile, so we just set the get-task-allow, since we know the value,
				// which is based on distribution or not (true means debuggable)
				StringBuilder text = new();
				text.AppendLine("<?xml version=\"1.0\" encoding=\"UTF-8\"?>");
				text.AppendLine("<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">");
				text.AppendLine("<plist version=\"1.0\">");
				text.AppendLine("<dict>");
				text.AppendLine("\t<key>get-task-allow</key>");
				text.AppendLine(String.Format("\t<{0}/>", forDistribution ? "false" : "true"));
				if (cloudKitSupported)
				{
					if (!String.IsNullOrEmpty(iCloudContainerIdentifiersXML))
					{
						text.AppendLine("\t<key>com.apple.developer.icloud-container-identifiers</key>");
						text.AppendLine(iCloudContainerIdentifiersXML);
					}

					if (!String.IsNullOrEmpty(iCloudServicesXML))
					{
						text.AppendLine("\t<key>com.apple.developer.icloud-services</key>");
						text.AppendLine(iCloudServicesXML);
					}

					if (!String.IsNullOrEmpty(ubiquityContainerIdentifiersXML))
					{
						text.AppendLine("\t<key>com.apple.developer.ubiquity-container-identifiers</key>");
						text.AppendLine(ubiquityContainerIdentifiersXML);
					}

					if (!String.IsNullOrEmpty(ubiquityKVStoreIdentifiersXML))
					{
						text.AppendLine("\t<key>com.apple.developer.ubiquity-kvstore-identifier</key>");
						text.AppendLine(ubiquityKVStoreIdentifiersXML);
					}

					text.AppendLine("\t<key>com.apple.developer.icloud-container-environment</key>");
					text.AppendLine(String.Format("\t<string>{0}</string>", forDistribution ? "Production" : "Development"));
				}

				bool remoteNotificationsSupported = false;
				platformGameConfig.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableRemoteNotificationsSupport", out remoteNotificationsSupported);

				// for TVOS we need push notifications when building for distribution with CloudKit
				if (cloudKitSupported && forDistribution && platform == UnrealTargetPlatform.TVOS)
				{
					remoteNotificationsSupported = true;
				}

				if (remoteNotificationsSupported)
				{
					text.AppendLine("\t<key>aps-environment</key>");
					text.AppendLine(String.Format("\t<string>{0}</string>", forDistribution ? "production" : "development"));
				}

				// for Sign in with Apple
				bool signInWithAppleSupported = false;
				platformGameConfig.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableSignInWithAppleSupport", out signInWithAppleSupported);

				if (signInWithAppleSupported)
				{
					text.AppendLine("\t<key>com.apple.developer.applesignin</key>");
					text.AppendLine("\t<array><string>Default</string></array>");
				}

				// Add Multi-user support for tvOS
				bool userSwitching = false;
				platformGameConfig.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bUserSwitching", out userSwitching);
				if (userSwitching && platform == UnrealTargetPlatform.TVOS)
				{
					text.AppendLine("\t<key>com.apple.developer.user-management</key>");
					text.AppendLine("\t<array><string>runs-as-current-user</string></array>");
				}

				// As of iOS15, to support GameCenter, "com.apple.developer.game-center" entitlement must be set
				bool enableGameCenterSupport = false;
				platformGameConfig.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bEnableGameCenterSupport", out enableGameCenterSupport);
				if (enableGameCenterSupport)
				{
					text.AppendLine("\t<key>com.apple.developer.game-center</key>");
					text.AppendLine("\t<true/>");
				}

				// End of entitlements
				text.AppendLine("</dict>");
				text.AppendLine("</plist>");

				if (File.Exists(outputFileName))
				{
					// read existing file
					string exisitingFileContents = File.ReadAllText(outputFileName);
					bool fileChanged = !exisitingFileContents.Equals(text.ToString(), StringComparison.Ordinal);
					// overwrite file if there are content changes
					if (fileChanged)
					{
						File.WriteAllText(outputFileName, text.ToString());
					}
				}
				else
				{
					File.WriteAllText(outputFileName, text.ToString());
				}
			}

			// create a pList key named ICloudContainerIdentifier
			// to be used at run-time when intializing the CloudKit services
			if (!String.IsNullOrEmpty(iCloudContainerIdentifier))
			{
				string plistFile = intermediateDir + "/" + appName + "-Info.plist";
				if (File.Exists(plistFile))
				{
					string oldPListData = File.ReadAllText(plistFile);
					XDocument xDoc;
					try
					{
						xDoc = XDocument.Parse(oldPListData);
						xDoc.DocumentType?.InternalSubset = null;

						XElement? dictElement = xDoc.Root?.Element("dict");
						if (dictElement != null)
						{
							XElement containerIdKeyNew = new("key", "ICloudContainerIdentifier");
							XElement containerIdValueNew = new("string", iCloudContainerIdentifier);

							XElement? containerIdKey = dictElement.Elements("key").FirstOrDefault(x => x.Value == "ICloudContainerIdentifier");
							if (containerIdKey != null)
							{
								// if ICloudContainerIdentifier already exists in the pList file, update its value
								XElement? containerIdValue = containerIdKey.ElementsAfterSelf("string").FirstOrDefault();
								if (containerIdValue != null)
								{
									containerIdValue.Value = iCloudContainerIdentifier;
								}
								else
								{
									containerIdKey.AddAfterSelf(containerIdValueNew);
								}
							}
							else
							{
								// add ICloudContainerIdentifier to the pList
								dictElement.Add(containerIdKeyNew);
								dictElement.Add(containerIdValueNew);
							}

							xDoc.Save(plistFile);
						}
					}
					catch (Exception e)
					{
						throw new BuildException("plist is invalid {0}\n{1}", e, oldPListData);
					}
				}
			}
		}
	}
}
