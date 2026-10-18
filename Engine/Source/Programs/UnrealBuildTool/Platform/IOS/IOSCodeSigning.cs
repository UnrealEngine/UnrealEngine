// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Globalization;
using System.Security.Cryptography.X509Certificates;
using System.Text;
using System.Text.RegularExpressions;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Utilities related to code sign for Apple Platforms
	/// </summary>
	public static class AppleCodeSign
	{
		/// <summary>
		/// The shared provision library directory (on PC)
		/// </summary>
		public static readonly string ProvisionDirectory = AppleExports.GetProvisionDirectory().FullName;

		/// <summary>
		/// Get the name from the Certificate
		/// </summary>
		public static string GetCommonNameFromCert(X509Certificate2 Cert)
		{
			// Make sure we have a useful friendly name
			string commonName = "(no common name present)";

			string fullName = Cert.SubjectName.Name;
			char[] splitChars = [','];
			string[] nameParts = fullName.Split(splitChars);

			foreach (string part in nameParts)
			{
				string cleanPart = part.Trim();
				if (cleanPart.StartsWith("CN=", StringComparison.Ordinal))
				{
					commonName = cleanPart.Substring(3);
				}
			}

			return commonName;
		}

		/// <summary>
		/// Get the friendly name from the Certificate
		/// </summary>
		public static string GetFriendlyNameFromCert(X509Certificate2 Cert)
		{
			if (OperatingSystem.IsMacOS())
			{
				return GetCommonNameFromCert(Cert);
			}
			else
			{
				// Make sure we have a useful friendly name
				string friendlyName = Cert.FriendlyName;
				if (String.IsNullOrEmpty(friendlyName))
				{
					friendlyName = GetCommonNameFromCert(Cert);
				}

				return friendlyName;
			}
		}

		private static string s_certToolData = "";

		/// <summary>
		/// When receiving the cert tool process call
		/// </summary>
		public static void OutputReceivedCertToolProcessCall(object Sender, DataReceivedEventArgs Line)
		{
			if ((Line != null) && !String.IsNullOrEmpty(Line.Data))
			{
				s_certToolData += Line.Data + "\n";
			}
		}

		/// <summary>
		/// Finds all identites that could be used for apple code signing and gets their certificate hashes
		/// </summary>
		public static HashSet<string> GetCodeSigningIdentityHashes()
		{
			s_certToolData = "";
			HashSet<string> identities = [];
			Process certTool = new();
			certTool.StartInfo.FileName = "/usr/bin/security";
			certTool.StartInfo.UseShellExecute = false;
			certTool.StartInfo.Arguments = String.Format("find-identity -v -p codesigning");
			certTool.StartInfo.RedirectStandardOutput = true;
			certTool.StartInfo.StandardOutputEncoding = Encoding.UTF8;
			certTool.OutputDataReceived += new DataReceivedEventHandler(OutputReceivedCertToolProcessCall);
			certTool.Start();
			certTool.BeginOutputReadLine();
			certTool.WaitForExit();

			if (certTool.ExitCode == 0)
			{
				const string IdentityHashPattern = @"^\s*\d+\)\s+([A-F0-9]{40})\s+";
				identities = 
					[.. Regex.Matches(s_certToolData, IdentityHashPattern, RegexOptions.Multiline).Cast<Match>()
					.Select(match => match.Groups[1].Value)];
			}

			certTool.Dispose();

			return identities;
		}

		/// <summary>
		/// Finds all installed certificates with known Apple development/distro prefixes as a X509Certificate2Collection
		/// </summary>
		public static X509Certificate2Collection FindCertificateCollection()
		{
			string[] validCertificatePrefixes = ["iPhone Developer", "iPhone Distribution", "Apple Development", "Apple Distribution"];

			X509Certificate2Collection foundCerts = [];

			if (OperatingSystem.IsMacOS())
			{
				foreach (string searchPrefix in validCertificatePrefixes)
				{
					// run certtool y to get the currently installed certificates
					s_certToolData = "";
					Process certTool = new();
					certTool.StartInfo.FileName = "/usr/bin/security";
					certTool.StartInfo.UseShellExecute = false;
					certTool.StartInfo.Arguments = String.Format("find-certificate -a -c \"{0}\" -p", searchPrefix);
					certTool.StartInfo.RedirectStandardOutput = true;
					certTool.StartInfo.StandardOutputEncoding = Encoding.UTF8;
					certTool.OutputDataReceived += new DataReceivedEventHandler(OutputReceivedCertToolProcessCall);
					certTool.Start();
					certTool.BeginOutputReadLine();
					certTool.WaitForExit();
					if (certTool.ExitCode == 0)
					{
						string header = "-----BEGIN CERTIFICATE-----\n";
						string footer = "-----END CERTIFICATE-----";
						int start = s_certToolData.IndexOf(header, StringComparison.Ordinal);
						while (start != -1)
						{
							start += header.Length;
							int end = s_certToolData.IndexOf(footer, start, StringComparison.Ordinal);
							string base64 = s_certToolData.Substring(start, (end - start));
							byte[] certData = Convert.FromBase64String(base64);
							X509Certificate2 cert = X509CertificateLoader.LoadCertificate(certData);
							foundCerts.Add(cert);
							start = s_certToolData.IndexOf(header, start, StringComparison.Ordinal);
						}
					}
				}
			}
			else
			{
				// Open the personal certificate store on this machine
				X509Store store = new();
				store.Open(OpenFlags.ReadOnly);

				foreach (string searchPrefix in validCertificatePrefixes)
				{
					foundCerts.AddRange(store.Certificates.Find(X509FindType.FindBySubjectName, searchPrefix, false));
				}

				store.Close();
			}

			return foundCerts;
		}

		/// <summary>
		/// Finds all valid installed certificates
		/// </summary>
		public static List<string> FindCertificates()
		{
			X509Certificate2Collection foundCerts = FindCertificateCollection();
			
			List<string> certs = [];
			foreach (X509Certificate2 testCert in foundCerts)
			{
				DateTime effectiveDate = testCert.NotBefore.ToUniversalTime();
				DateTime expirationDate = testCert.NotAfter.ToUniversalTime();
				DateTime now = DateTime.UtcNow;

				bool bCertTimeIsValid = (effectiveDate < now) && (expirationDate > now);
				string certLine = String.Format("CERTIFICATE-Name:{0},Validity:{1},StartDate:{2},EndDate:{3}", GetFriendlyNameFromCert(testCert), bCertTimeIsValid ? "VALID" : "EXPIRED", effectiveDate.ToString("o"), expirationDate.ToString("o"));
				Log.Logger.LogInformation("{Certificate}", certLine);
				certs.Add(certLine);
			}
			return certs;
		}

		/// <summary>
		/// Finds all valid installed provisions
		/// </summary>
		public static List<FileReference> FindProvisions(string CFBundleIdentifier, bool bForDistribution, out FileReference? MatchedProvision)
		{
			CodeSigningConfig.s_bForDistribution = bForDistribution;

			List<FileReference> provisions = [];

			if (!Directory.Exists(ProvisionDirectory))
			{
				Log.Logger.LogError("Could not find provision directory '{ProvisionDirectory}'.", ProvisionDirectory);
				MatchedProvision = null;
				return provisions;
			}

			// cache the provision library
			string selectedProvision = "";
			string selectedCert = "";
			string selectedFile = "";
			int foundName = -1;

			Dictionary<string, MobileProvision> provisionLibrary = [];

			foreach (string provisionFile in Directory.EnumerateFiles(ProvisionDirectory, "*.mobileprovision"))
			{
				MobileProvision provision = MobileProvisionParser.ParseFile(provisionFile);
				provisionLibrary.Add(provisionFile, provision);
			}

			// first sort all profiles so we look at newer ones first.
			IEnumerable<string> profileKeys = [.. provisionLibrary.Select(kv => kv.Key)
				.OrderByDescending(k => provisionLibrary[k].CreationDate)];

			// note - all of this is a near duplicate of code in MobileProvisionUtilities, which other functions
			// in this class call to do similar work! 
			// @todo - unify all of this.

			foreach (string provisionFile in profileKeys)
			{
				MobileProvision p = provisionLibrary[provisionFile];

				DateTime effectiveDate = p.CreationDate;
				DateTime expirationDate = p.ExpirationDate;
				DateTime now = DateTime.UtcNow;

				bool bCertTimeIsValid = (effectiveDate < now) && (expirationDate > now);
				bool bValid = false;
				X509Certificate2? cert = FindCertificate(p);
				if (cert != null)
				{
					bValid = (cert.NotBefore.ToUniversalTime() < now) && (cert.NotAfter.ToUniversalTime() > now);
				}
				bool bPassesNameCheck = p.ApplicationIdentifier.Substring(p.ApplicationIdentifierPrefix.Length + 1) == CFBundleIdentifier;
				bool bPassesCompanyCheck = false;
				bool bPassesWildCardCheck = false;
				if (p.ApplicationIdentifier.Contains('*', StringComparison.Ordinal))
				{
					string companyName = p.ApplicationIdentifier.Substring(p.ApplicationIdentifierPrefix.Length + 1);

					if (companyName != "*")
					{
						companyName = companyName.Substring(0, companyName.LastIndexOf('.'));
						bPassesCompanyCheck = CFBundleIdentifier.StartsWith(companyName, StringComparison.Ordinal);
					}
					else
					{
						bPassesWildCardCheck = true;
					}
				}
				bool bIsManaged = false;
				if (p.ProvisionName == "iOS Team Provisioning Profile: " + CFBundleIdentifier)
				{
					bIsManaged = true;
				}
				bool bDistribution = ((p?.ProvisionedDeviceIDs?.Count == 0) && !(p?.bDebug ?? false));
				string validity = "VALID";
				if (!bCertTimeIsValid)
				{
					validity = "EXPIRED";
				}
				else if (!bValid)
				{
					validity = "NO_CERT";
				}
				else if (!bPassesNameCheck && !bPassesWildCardCheck && !bPassesCompanyCheck)
				{
					validity = "NO_MATCH";
				}
				if (bIsManaged)
				{
					validity = "MANAGED";
				}
				if ((String.IsNullOrWhiteSpace(selectedProvision) || foundName < 2) && validity == "VALID" && !bDistribution)
				{
					int prev = foundName;
					if (bPassesNameCheck)
					{
						foundName = 2;
					}
					else if (bPassesCompanyCheck && foundName < 1)
					{
						foundName = 1;
					}
					else if (bPassesWildCardCheck && foundName == -1)
					{
						foundName = 0;
					}
					if (cert is not null && foundName != prev)
					{
						selectedProvision = p?.ProvisionName ?? "";
						selectedFile = Path.GetFileName(provisionFile) ?? "";
						selectedCert = GetFriendlyNameFromCert(cert);
					}
				}
				if (p != null)
				{
					Log.Logger.LogInformation("PROVISION-File:{Filename},Name:{Name},Validity:{Validity},StartDate:{StartDate},EndDate:{EndDate},Type:{Type}", Path.GetFileName(provisionFile), p.ProvisionName, validity, effectiveDate.ToString(), expirationDate.ToString(), bDistribution ? "DISTRIBUTION" : "DEVELOPMENT");
				}
				if (provisionFile != null)
				{
					provisions.Add(new FileReference(provisionFile));
				}
			}
			Log.Logger.LogInformation(" MATCHED-Provision:{Name},File:{Filename},Cert:{Cert} ", selectedProvision, selectedFile, selectedCert);
			if (!String.IsNullOrEmpty(selectedProvision))
			{
				MatchedProvision = new FileReference(selectedProvision);
			}
			else
			{
				MatchedProvision = null;
			}

			return provisions;
		}

		/// <summary>
		/// Tries to find a matching certificate on this machine from the the serial number of one of the
		/// certificates in the mobile provision (the one in the mobileprovision is missing the public/private key pair)
		/// </summary>
		public static X509Certificate2? FindCertificate(MobileProvision ProvisionToWorkFrom)
		{
			Log.Logger.LogInformation("  Looking for a certificate that matches the application identifier '{ApplicationIdentifier}'", ProvisionToWorkFrom.ApplicationIdentifier);

			X509Certificate2? result = null;

			if (Environment.OSVersion.Platform == PlatformID.Unix || Environment.OSVersion.Platform == PlatformID.MacOSX)
			{
				// run certtool y to get the currently installed certificates
				s_certToolData = "";
				Process certTool = new();
				certTool.StartInfo.FileName = "/usr/bin/security";
				certTool.StartInfo.UseShellExecute = false;
				certTool.StartInfo.Arguments = "find-identity -p codesigning -v";
				certTool.StartInfo.RedirectStandardOutput = true;
				certTool.StartInfo.StandardOutputEncoding = Encoding.UTF8;
				certTool.OutputDataReceived += new DataReceivedEventHandler(OutputReceivedCertToolProcessCall);
				certTool.Start();
				certTool.BeginOutputReadLine();
				certTool.WaitForExit();

				Log.Logger.LogInformation("  Running {CertToolPath} {CertToolArguments}\n{CertToolData}", certTool.StartInfo.FileName, certTool.StartInfo.Arguments, s_certToolData);

				if (certTool.ExitCode == 0)
				{
					Log.Logger.LogInformation("  Provisioning profile contains the following certificate hashes:");
					foreach (X509Certificate2 sourceCert in ProvisionToWorkFrom.DeveloperCertificates)
					{
						X509Certificate2? validInTimeCert = null;
						// see if certificate can be found by serial number
						string certHash = sourceCert.GetCertHashString();

						Log.Logger.LogInformation("    {CertHash}", certHash);

						if (s_certToolData.Contains(certHash, StringComparison.Ordinal))
						{
							validInTimeCert = sourceCert;
						}

						if (validInTimeCert != null)
						{
							// Found a cert in the valid time range, quit now!
							result = validInTimeCert;
							Log.Logger.LogInformation("  Matches!");
							break;
						}
					}
				}
			}
			else
			{
				// Open the personal certificate store on this machine
				X509Store store = new();
				store.Open(OpenFlags.ReadOnly);

				// Try finding a matching certificate from the serial number (the one in the mobileprovision is missing the public/private key pair)
				foreach (X509Certificate2 sourceCert in ProvisionToWorkFrom.DeveloperCertificates)
				{
					X509Certificate2Collection foundCerts = store.Certificates.Find(X509FindType.FindBySerialNumber, sourceCert.SerialNumber, false);

					Log.Logger.LogInformation("  .. Provision entry SN '{SerialNumber}' matched {NumFoundCerts} installed certificate(s)", sourceCert.SerialNumber, foundCerts.Count);

					X509Certificate2? validInTimeCert = null;
					foreach (X509Certificate2 testCert in foundCerts)
					{
						DateTime effectiveDate = testCert.NotBefore.ToUniversalTime();
						DateTime expirationDate = testCert.NotAfter.ToUniversalTime();
						DateTime now = DateTime.UtcNow;

						bool bCertTimeIsValid = (effectiveDate < now) && (expirationDate > now);

						Log.Logger.LogInformation("  .. .. Installed certificate '{CertFriendlyName}' is {Validity} (range '{StartDate}' to '{EndDate}')", GetFriendlyNameFromCert(testCert), bCertTimeIsValid ? "valid (choosing it)" : "EXPIRED", testCert.GetEffectiveDateString(), testCert.GetExpirationDateString());
						if (bCertTimeIsValid)
						{
							validInTimeCert = testCert;
							break;
						}
					}

					if (validInTimeCert != null)
					{
						// Found a cert in the valid time range, quit now!
						result = validInTimeCert;
						break;
					}
				}

				store.Close();
			}

			if (result == null)
			{
				Log.Logger.LogInformation("  .. Failed to find a valid certificate that was in date");
			}

			return result;
		}

		/// <summary>
		/// Makes sure the required files for code signing exist and can be found
		/// </summary>
		public static bool FindRequiredFiles(out MobileProvision? Provision, out X509Certificate2? Cert, out bool bHasOverridesFile, out bool bNameMatch, bool bNameCheck = true)
		{
			Provision = null;
			Cert = null;
			bHasOverridesFile = File.Exists(CodeSigningConfig.GetPlistOverrideFilename());
			bNameMatch = false;

			string? cfBundleIdentifier = CodeSigningConfig.s_overrideBundleName;

			if (String.IsNullOrEmpty(cfBundleIdentifier))
			{
				// Load Info.plist, which guides nearly everything else
				string plistFile = CodeSigningConfig.EngineBuildDirectory + "/UnrealGame-Info.plist";
				if (!String.IsNullOrEmpty(CodeSigningConfig.s_projectFile))
				{
					plistFile = Path.GetDirectoryName(CodeSigningConfig.s_projectFile) + "/Intermediate/" + CodeSigningConfig.s_osString + "/" + Path.GetFileNameWithoutExtension(CodeSigningConfig.s_projectFile) + "-Info.plist";

					if (!File.Exists(plistFile))
					{
						plistFile = CodeSigningConfig.IntermediateDirectory + "/UnrealGame-Info.plist";
						if (!File.Exists(plistFile))
						{
							plistFile = CodeSigningConfig.EngineBuildDirectory + "/UnrealGame-Info.plist";
						}
					}
				}
				PListHelper info = new();
				try
				{
					string rawInfoPList = File.ReadAllText(plistFile, Encoding.UTF8);
					info = new PListHelper(rawInfoPList);
				}
				catch (Exception ex)
				{
					Console.WriteLine(ex.Message);
				}

				// Get the name of the bundle
				info.GetString("CFBundleIdentifier", out cfBundleIdentifier);
				if (cfBundleIdentifier == null)
				{
					return false;
				}
				else
				{
					string projectFilenameNoExt = Path.GetFileNameWithoutExtension(CodeSigningConfig.s_projectFile);
					cfBundleIdentifier = cfBundleIdentifier.Replace("${BUNDLE_IDENTIFIER}", projectFilenameNoExt, StringComparison.Ordinal);
				}
			}

			// Check for a mobile provision
			try
			{
				string mobileProvisionFilename = MobileProvision.FindCompatibleProvision(cfBundleIdentifier, out bNameMatch);
				Provision = MobileProvisionParser.ParseFile(mobileProvisionFilename);
			}
			catch (Exception)
			{
			}

			// if we have a null provision see if we can find a compatible provision without checking for a certificate
			if (Provision == null)
			{
				try
				{
					string mobileProvisionFilename = MobileProvision.FindCompatibleProvision(cfBundleIdentifier, out bNameMatch, false);
					Provision = MobileProvisionParser.ParseFile(mobileProvisionFilename);
				}
				catch (Exception)
				{
				}

				// if we have a null provision see if we can find a valid provision without checking for name match
				if (Provision == null && !bNameCheck)
				{
					try
					{
						string mobileProvisionFilename = MobileProvision.FindCompatibleProvision(cfBundleIdentifier, out bNameMatch, false, false);
						Provision = MobileProvisionParser.ParseFile(mobileProvisionFilename);
					}
					catch (Exception)
					{
					}
				}
			}

			// Check for a suitable signature to match the mobile provision
			if (Provision != null)
			{
				Cert = AppleCodeSign.FindCertificate(Provision);
			}

			return true;
		}

		/// <summary>
		/// Find the certs and provision
		/// </summary>
		public static bool FindCertAndProvision(string BundleID, out FileReference? Provision, out string CertName)
		{
			X509Certificate2? cert;
			MobileProvision? mobileProvision;
			MobileProvision.CacheMobileProvisions();

			if (!String.IsNullOrEmpty(BundleID))
			{
				CodeSigningConfig.s_overrideBundleName = BundleID;
			}

			if (FindRequiredFiles(out mobileProvision, out cert, out _, out _) && cert != null)
			{
				string? fileName = mobileProvision?.FileName;
				if (fileName != null)
				{
					// print out the provision and cert name
					Provision = new FileReference(fileName);
					CertName = GetFriendlyNameFromCert(cert!);
					Log.Logger.LogInformation("CERTIFICATE-{Name},PROVISION-{ProvisionFilePath}", CertName, Provision.FullName);
					return true;
				}
			}

			Log.Logger.LogInformation("No matching Signing Data found!");
			Provision = null;
			CertName = "";
			return false;
		}
	}

	internal class FileOperations
	{
		/// <summary>
		/// Find a prefixable file (checks first with the prefix and then without it)
		/// </summary>
		/// <param name="basePath">The path that the file should be in</param>
		/// <param name="fileName">The filename to check for (with and without SigningPrefix prepended to it)</param>
		/// <returns>The path to the most desirable file (may still not exist)</returns>
		public static string FindPrefixedFile(string basePath, string fileName)
		{
			return FindPrefixedFileOrDirectory(basePath, fileName, false);
		}

		/// <summary>
		/// Find a prefixable file or directory (checks first with the prefix and then without it)
		/// </summary>
		/// <param name="basePath">The path that the file should be in</param>
		/// <param name="name">The name to check for (with and without SigningPrefix prepended to it)</param>
		/// <param name="bIsDirectory">Is the desired name a directory?</param>
		/// 
		/// <returns>The path to the most desirable file (may still not exist)</returns>
		public static string FindPrefixedFileOrDirectory(string basePath, string name, bool bIsDirectory)
		{
			string prefixedPath = Path.Combine(basePath, CodeSigningConfig.s_signingPrefix + name);

			if ((bIsDirectory && Directory.Exists(prefixedPath)) || (!bIsDirectory && File.Exists(prefixedPath)))
			{
				return prefixedPath;
			}
			else
			{
				return Path.Combine(basePath, name);
			}
		}
	}

	/// <summary>
	/// The mobile provision
	/// </summary>
	public class MobileProvision
	{
		/// <summary>
		/// Tag
		/// </summary>
		public object? Tag;

		/// <summary>
		/// ApplicationIdentifierPrefix
		/// </summary>
		public string ApplicationIdentifierPrefix = "";

		/// <summary>
		/// ApplicationIdentifier
		/// </summary>
		public string ApplicationIdentifier = "";

		/// <summary>
		/// DeveloperCertificates
		/// </summary>
		public List<X509Certificate2> DeveloperCertificates = [];

		/// <summary>
		/// ProvisionedDeviceIDs
		/// </summary>
		public List<string>? ProvisionedDeviceIDs;

		/// <summary>
		/// ProvisionName
		/// </summary>
		public string? ProvisionName;

		/// <summary>
		/// bDebugn
		/// </summary>
		public bool bDebug;

		/// <summary>
		/// Data
		/// </summary>
		public PListHelper? Data;

		/// <summary>
		/// CreationDate
		/// </summary>
		public DateTime CreationDate;

		/// <summary>
		/// ExpirationDate
		/// </summary>
		public DateTime ExpirationDate;

		/// <summary>
		/// FileName
		/// </summary>
		public string? FileName;

		/// <summary>
		/// UUID
		/// </summary>
		public string? UUID;

		/// <summary>
		/// The Platform
		/// </summary>
		public string? Platform;

		/// <summary>
		/// The logger
		/// </summary>
		static ILogger? s_logger;

		/// <summary>
		/// The constructor
		/// </summary>
		public MobileProvision()
		{
			ILoggerFactory loggerFactory = LoggerFactory.Create(builder =>
			{
				builder.AddConsole();
			});
			s_logger = loggerFactory.CreateLogger("MobileProvision");
		}

		/// <summary>
		/// Cache the mobile provisions
		/// </summary>
		public static void CacheMobileProvisions()
		{
			s_logger?.LogInformation("Caching provisions");
			string provisionDirectory = AppleCodeSign.ProvisionDirectory;
			if (!Directory.Exists(provisionDirectory))
			{
				s_logger?.LogInformation("Provision Folder {ProvisionDirectory} doesn't exist, creating..", provisionDirectory);
				Directory.CreateDirectory(provisionDirectory);
			}

			List<string> provisionCopySrcDirectories = [];

			// Paths for provisions under game directory 
			if (!String.IsNullOrEmpty(CodeSigningConfig.s_projectFile))
			{
				provisionCopySrcDirectories.Add(Path.GetDirectoryName(CodeSigningConfig.s_projectFile) + "/Build/" + CodeSigningConfig.s_osString + "/");
				provisionCopySrcDirectories.Add(Path.GetDirectoryName(CodeSigningConfig.s_projectFile) + "/Restricted/NoRedist/Build/" + CodeSigningConfig.s_osString + "/");
				provisionCopySrcDirectories.Add(Path.GetDirectoryName(CodeSigningConfig.s_projectFile) + "/Restricted/NotForLicensees/Build/" + CodeSigningConfig.s_osString + "/");
			}

			// Paths for provisions under the Engine directory
			string? overrideProvisionDirectory = Environment.GetEnvironmentVariable("ProvisionDirectory");
			if (!String.IsNullOrEmpty(overrideProvisionDirectory))
			{
				provisionCopySrcDirectories.Add(overrideProvisionDirectory);
			}
			else
			{
				provisionCopySrcDirectories.Add(CodeSigningConfig.EngineBuildDirectory);
				provisionCopySrcDirectories.Add(CodeSigningConfig.EngineDirectory + "/Restricted/NoRedist/Build/" + CodeSigningConfig.s_osString + "/");
				provisionCopySrcDirectories.Add(CodeSigningConfig.EngineDirectory + "/Restricted/NotForLicensees/Build/" + CodeSigningConfig.s_osString + "/");
			}

			// Copy all provisions from the above paths to the library
			foreach (string provisionCopySrcDirectory in provisionCopySrcDirectories)
			{
				if (Directory.Exists(provisionCopySrcDirectory))
				{
					s_logger?.LogInformation("Finding provisions in {ProvisionCopySrcDirectory}", provisionCopySrcDirectory);
					foreach (string provision in Directory.EnumerateFiles(provisionCopySrcDirectory, "*.mobileprovision", SearchOption.AllDirectories))
					{
						string targetFile = Path.Combine(provisionDirectory, Path.GetFileName(provision));
						if (!File.Exists(targetFile) || File.GetLastWriteTime(targetFile) < File.GetLastWriteTime(provision))
						{
							FileInfo destFileInfo;
							if (File.Exists(targetFile))
							{
								destFileInfo = new FileInfo(targetFile);
								destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
							}
							s_logger?.LogInformation("  Copying {ProvisionFilePath} -> {TargetFilePath}", provision, targetFile);
							File.Copy(provision, targetFile, true);
							destFileInfo = new FileInfo(targetFile);
							destFileInfo.Attributes &= ~FileAttributes.ReadOnly;
							if (!File.Exists(targetFile))
							{
								s_logger?.LogInformation("ERROR: Failed to copy {ProvisionFilePath} -> {TargetFilePath}", provision, targetFile);
							}
						}
						else
						{
							s_logger?.LogInformation("  Not copying {ProvisionFilePath} as {TargetFilePath} already exists and is not older", provision, targetFile);
						}
					}
				}
			}
		}

		/// <summary>
		/// Clean the mobile provisions
		/// </summary>
		public static void CleanMobileProvisions()
		{
			if (!Directory.Exists(AppleCodeSign.ProvisionDirectory))
			{
				s_logger?.LogInformation("Provision Folder {ProvisionDirectory} doesn't exist, nothing to do.", AppleCodeSign.ProvisionDirectory);
			}
			else
			{
				s_logger?.LogInformation("Cleaning out contents of Provision Folder {ProvisionDirectory}", AppleCodeSign.ProvisionDirectory);
				foreach (string provision in Directory.GetFiles(AppleCodeSign.ProvisionDirectory))
				{
					File.Delete(provision);
				}
			}
		}

		/// <summary>
		/// Fond compatible provision
		/// </summary>
		public static string FindCompatibleProvision(string CFBundleIdentifier, out bool bNameMatch, bool bCheckCert = true, bool bCheckIdentifier = true, bool bCheckDistro = true)
		{
			bNameMatch = false;

			// remap the gamename if necessary
			string gameName = CodeSigningConfig.s_programGameName;
			if (gameName == "UnrealGame")
			{
				if (CodeSigningConfig.s_projectFile.Length > 0)
				{
					gameName = Path.GetFileNameWithoutExtension(CodeSigningConfig.s_projectFile);
				}
			}

			// ensure the provision directory exists
			string provisionDirectory = AppleCodeSign.ProvisionDirectory;
			if (!Directory.Exists(provisionDirectory))
			{
				Directory.CreateDirectory(provisionDirectory);
			}

			if (CodeSigningConfig.s_bProvision)
			{
				if (File.Exists(provisionDirectory + "/" + CodeSigningConfig.s_provision))
				{
					return provisionDirectory + "/" + CodeSigningConfig.s_provision;
				}
			}

			#region remove after we provide an install mechanism
			MobileProvision.CacheMobileProvisions();
			#endregion

			// cache the provision library
			Dictionary<string, MobileProvision> provisionLibrary = [];
			foreach (string provision in Directory.EnumerateFiles(provisionDirectory, "*.mobileprovision"))
			{
				MobileProvision? p = MobileProvisionParser.ParseFile(provision);
				if (p != null)
				{
					provisionLibrary.Add(provision, p);
					if (p.FileName != null && p.UUID != null && p.FileName.Contains(p.UUID, StringComparison.Ordinal) && !File.Exists(Path.Combine(provisionDirectory, "UE4_" + p.UUID + ".mobileprovision")))
					{
						File.Copy(provision, Path.Combine(provisionDirectory, "UE4_" + p.UUID + ".mobileprovision"));
						p = MobileProvisionParser.ParseFile(Path.Combine(provisionDirectory, "UE4_" + p.UUID + ".mobileprovision"));
						if (p != null)
						{
							provisionLibrary.Add(Path.Combine(provisionDirectory, "UE4_" + p.UUID + ".mobileprovision"), p);
						}
					}
				}
			}

			s_logger?.LogInformation(
				"Searching for mobile provisions that match the game '{GameName}' (distribution: {ForDistribution}) with CFBundleIdentifier='{CFBundleIdentifier}' in '{ProvisionDirectory}'",
				gameName,
				CodeSigningConfig.s_bForDistribution,
				CFBundleIdentifier,
				provisionDirectory);

			// first sort all profiles so we look at newer ones first.
			IEnumerable<string> profileKeys = [.. provisionLibrary.Select(kv => kv.Key)
				.OrderByDescending(k => provisionLibrary[k].CreationDate)];

			// check the cache for a provision matching the app id (com.company.Game)
			// First checking for a contains match and then for a wildcard match
			for (int phase = -1; phase < 3; ++phase)
			{
				if (phase == -1 && String.IsNullOrEmpty(CodeSigningConfig.s_provisionUUID))
				{
					continue;
				}
				foreach (string key in profileKeys)
				{
					string debugName = Path.GetFileName(key);
					MobileProvision testProvision = provisionLibrary[key];

					// make sure the file is not managed by Xcode
					if (testProvision.FileName != null && testProvision.UUID != null &&
					Path.GetFileName(testProvision.FileName).Equals($"{testProvision.UUID}.mobileprovision", StringComparison.OrdinalIgnoreCase))
					{
						continue;
					}

					s_logger?.LogInformation(" Phase {Phase} considering provision '{Filename}' named '{Name}'", phase, debugName, testProvision.ProvisionName);

					if (testProvision.ProvisionName == "iOS Team Provisioning Profile: " + CFBundleIdentifier)
					{
						s_logger?.LogInformation("  Failing as provisioning is automatic");
						continue;
					}

					// check to see if the platform is the same as what we are looking for
					if (!String.IsNullOrEmpty(testProvision.Platform) && testProvision.Platform != CodeSigningConfig.s_osString && !String.IsNullOrEmpty(CodeSigningConfig.s_osString))
					{
						s_logger?.LogInformation("  Failing platform {Platform} Config: {OS}", testProvision.Platform, CodeSigningConfig.s_osString);
						continue;
					}

					// Validate the name
					bool bPassesNameCheck = false;
					if (phase == -1)
					{
						bPassesNameCheck = testProvision.UUID == CodeSigningConfig.s_provisionUUID;
						bNameMatch = bPassesNameCheck;
					}
					else if (phase == 0)
					{
						bPassesNameCheck = testProvision.ApplicationIdentifier.Substring(testProvision.ApplicationIdentifierPrefix.Length + 1) == CFBundleIdentifier;
						bNameMatch = bPassesNameCheck;
					}
					else if (phase == 1)
					{
						if (testProvision.ApplicationIdentifier.Contains('*', StringComparison.Ordinal))
						{
							string companyName = testProvision.ApplicationIdentifier.Substring(testProvision.ApplicationIdentifierPrefix.Length + 1);
							if (companyName != "*")
							{
								companyName = companyName.Substring(0, companyName.LastIndexOf('.'));
								bPassesNameCheck = CFBundleIdentifier.StartsWith(companyName, StringComparison.Ordinal);
							}
						}
					}
					else
					{
						if (testProvision.ApplicationIdentifier.Contains('*', StringComparison.Ordinal))
						{
							string companyName = testProvision.ApplicationIdentifier.Substring(testProvision.ApplicationIdentifierPrefix.Length + 1);
							bPassesNameCheck = companyName == "*";
						}
					}
					if (!bPassesNameCheck && bCheckIdentifier)
					{
						s_logger?.LogInformation("  .. Failed phase {Phase} name check (provision app ID was {ApplicationIdentifier})", phase, testProvision.ApplicationIdentifier);
						continue;
					}

					if (CodeSigningConfig.s_bForDistribution)
					{
						// Check to see if this is a distribution provision. get-task-allow must be false for distro profiles.
						// TestProvision.ProvisionedDeviceIDs.Count==0 is not a valid check as ad-hoc distro profiles do list devices.
						bool bDistroProv = !testProvision.bDebug;
						if (!bDistroProv)
						{
							s_logger?.LogInformation(
								"  .. Failed distribution check (mode={ForDistribution}, get-task-allow={Debug}, #devices={NumDevices})",
								CodeSigningConfig.s_bForDistribution,
								testProvision.bDebug,
								testProvision.ProvisionedDeviceIDs?.Count);
							continue;
						}
					}
					else
					{
						if (bCheckDistro)
						{
							bool bPassesDebugCheck = testProvision.bDebug;
							if (!bPassesDebugCheck)
							{
								s_logger?.LogInformation(
									" .. Failed debugging check (mode={ForDistribution}, get-task-allow={Debug}, #devices={NumDevices})",
									CodeSigningConfig.s_bForDistribution,
									testProvision.bDebug,
									testProvision.ProvisionedDeviceIDs?.Count ?? 0);
								continue;
							}
						}
						else if (!testProvision.bDebug)
						{
							CodeSigningConfig.s_bForceStripSymbols = true;
						}
					}

					DateTime currentUTCTime = DateTime.UtcNow;
					bool bPassesDateCheck = (currentUTCTime >= testProvision.CreationDate) && (currentUTCTime < testProvision.ExpirationDate);
					if (!bPassesDateCheck)
					{
						s_logger?.LogInformation("  .. Failed time period check (valid from {StartDate} to {EndDate}, but UTC time is now {CurrentDate})",
						testProvision.CreationDate, testProvision.ExpirationDate, currentUTCTime);
						continue;
					}

					// check to see if we have a certificate for this provision
					bool bPassesHasMatchingCertCheck = false;
					if (bCheckCert)
					{

						X509Certificate2? cert;
						try
						{
							cert = AppleCodeSign.FindCertificate(testProvision);
						}
						catch (Exception ex)
						{
							// handle the exception
							Console.WriteLine($"Error finding certificate: {ex.Message}");
							return "";
						}
						bPassesHasMatchingCertCheck = (cert != null);
						if (bPassesHasMatchingCertCheck && CodeSigningConfig.s_bCert)
						{
							bPassesHasMatchingCertCheck &= (AppleCodeSign.GetFriendlyNameFromCert(cert!) == CodeSigningConfig.s_certificate);
						}
					}
					else
					{
						bPassesHasMatchingCertCheck = true;
					}

					if (!bPassesHasMatchingCertCheck)
					{
						s_logger?.LogInformation("  .. Failed to find a matching certificate that was in date");
						continue;
					}

					// Made it past all the tests
					s_logger?.LogInformation(
						"  Picked '{Filename}' with AppID '{ApplicationIdentifier}' and Name '{Name}' as a matching provision for the game '{GameName}'",
						debugName,
						testProvision.ApplicationIdentifier,
						testProvision.ProvisionName,
						gameName);
					return key;
				}
			}

			// check to see if there is already an embedded provision
			string embeddedMobileProvisionFilename = Path.Combine(CodeSigningConfig.s_repackageStagingDirectory, "embedded.mobileprovision");

			s_logger?.LogWarning("Failed to find a valid matching mobile provision, will attempt to use the embedded mobile provision instead if present");
			return embeddedMobileProvisionFilename;
		}

		/// <summary>
		/// Extracts the dict values for the Entitlements key and creates a new full .plist file
		/// from them (with outer plist and dict keys as well as doctype, etc...)
		/// </summary>
		public string GetEntitlementsString(string CFBundleIdentifier, out string TeamIdentifier)
		{
			PListHelper xcentPlist = new();

			Data?.ProcessValueForKey("Entitlements", "dict", (XmlNode valueNode) =>
			{
				if (valueNode != null)
				{
					xcentPlist = PListHelper.CloneDictionaryRootedAt(valueNode)!;
				}
			});

			// Modify the application-identifier to be fully qualified if needed
			string currentApplicationIdentifier;
			xcentPlist.GetString("application-identifier", out currentApplicationIdentifier);
			xcentPlist.GetString("com.apple.developer.team-identifier", out TeamIdentifier);

			//			if (CurrentApplicationIdentifier.Contains("*"))
			{
				// Replace the application identifier
				string newApplicationIdentifier = String.Format("{0}.{1}", ApplicationIdentifierPrefix, CFBundleIdentifier);
				xcentPlist.SetString("application-identifier", newApplicationIdentifier);

				// Replace the keychain access groups
				// Note: This isn't robust, it ignores the existing value in the wildcard and uses the same value for
				// each entry.  If there is a legitimate need for more than one entry in the access group list, then
				// don't use a wildcard!
				List<string> keyGroups = xcentPlist.GetArray("keychain-access-groups", "string");

				for (int i = 0; i < keyGroups.Count; ++i)
				{
					string entry = keyGroups[i];
					if (entry.Contains('*', StringComparison.Ordinal))
					{
						entry = newApplicationIdentifier;
					}
					keyGroups[i] = entry;
				}

				xcentPlist.SetValueForKey("keychain-access-groups", keyGroups);
			}

			// must have CloudKit and CloudDocuments for com.apple.developer.icloud-services
			// otherwise the game will not be listed in the Settings->iCloud apps menu on the device
			{
				// iOS only
				if (Platform == "IOS" && xcentPlist.HasKey("com.apple.developer.icloud-services"))
				{
					List<string> servicesGroups = xcentPlist.GetArray("com.apple.developer.icloud-services", "string");
					servicesGroups.Clear();

					servicesGroups.Add("CloudKit");
					servicesGroups.Add("CloudDocuments");
					xcentPlist.SetValueForKey("com.apple.developer.icloud-services", servicesGroups);
				}

				// For distribution builds, the entitlements from mobileprovisioning have a modified syntax
				if (CodeSigningConfig.s_bForDistribution)
				{
					// remove the wildcards from the ubiquity-kvstore-identifier string
					if (xcentPlist.HasKey("com.apple.developer.ubiquity-kvstore-identifier"))
					{
						string ubiquityKvstoreString;
						xcentPlist.GetString("com.apple.developer.ubiquity-kvstore-identifier", out ubiquityKvstoreString);

						int dotPosition = ubiquityKvstoreString.LastIndexOf('*');
						if (dotPosition >= 0)
						{
							string teamPrefix = dotPosition > 1 ? ubiquityKvstoreString.Substring(0, dotPosition - 1) : TeamIdentifier;
							string newUbiquityKvstoreIdentifier = String.Format("{0}.{1}", teamPrefix, CFBundleIdentifier);
							xcentPlist.SetValueForKey("com.apple.developer.ubiquity-kvstore-identifier", newUbiquityKvstoreIdentifier);
						}
					}

					// remove the wildcards from the ubiquity-container-identifiers array
					if (xcentPlist.HasKey("com.apple.developer.ubiquity-container-identifiers"))
					{
						List<string> ubiquityContainerIdentifiersGroups = xcentPlist.GetArray("com.apple.developer.ubiquity-container-identifiers", "string");

						for (int i = 0; i < ubiquityContainerIdentifiersGroups.Count; i++)
						{
							int dotPosition = ubiquityContainerIdentifiersGroups[i].LastIndexOf('*');
							if (dotPosition >= 0)
							{
								string teamPrefix = dotPosition > 1 ? ubiquityContainerIdentifiersGroups[i].Substring(0, dotPosition - 1) : TeamIdentifier;
								string newUbiquityContainerIdentifier = String.Format("{0}.{1}", teamPrefix, CFBundleIdentifier);
								ubiquityContainerIdentifiersGroups[i] = newUbiquityContainerIdentifier;
							}
						}

						if (ubiquityContainerIdentifiersGroups.Count == 0)
						{
							string newUbiquityKvstoreIdentifier = String.Format("{0}.{1}", TeamIdentifier, CFBundleIdentifier);
							ubiquityContainerIdentifiersGroups.Add(newUbiquityKvstoreIdentifier);
						}

						xcentPlist.SetValueForKey("com.apple.developer.ubiquity-container-identifiers", ubiquityContainerIdentifiersGroups);
					}

					// remove the wildcards from the developer.associated-domains array or string
					if (xcentPlist.HasKey("com.apple.developer.associated-domains"))
					{
						string associatedDomainsString;
						xcentPlist.GetString("com.apple.developer.associated-domains", out associatedDomainsString);

						//check if the value is string
						if (associatedDomainsString != null && associatedDomainsString.Contains('*', StringComparison.Ordinal))
						{
							xcentPlist.RemoveKeyValue("com.apple.developer.associated-domains");
						}
						else
						{
							//check if the value is an array
							List<string> associatedDomainsGroup = xcentPlist.GetArray("com.apple.developer.associated-domains", "string");

							if (associatedDomainsGroup.Count == 1 && associatedDomainsGroup[0].Contains('*', StringComparison.Ordinal))
							{
								xcentPlist.RemoveKeyValue("com.apple.developer.associated-domains");
							}
						}
					}

					// remove development keys - generated when the cloudkit container is in development mode
					xcentPlist.RemoveKeyValue("com.apple.developer.icloud-container-development-container-identifiers");
				}

				// set the icloud-container-environment according to the project settings
				if (xcentPlist.HasKey("com.apple.developer.icloud-container-environment"))
				{
					List<string> containerEnvironmentGroup = xcentPlist.GetArray("com.apple.developer.icloud-container-environment", "string");

					if (containerEnvironmentGroup.Count != 0)
					{
						containerEnvironmentGroup.Clear();

						// The new value is a string, not an array
						string newContainerEnvironment = CodeSigningConfig.s_bForDistribution ? "Production" : "Development";
						xcentPlist.SetValueForKey("com.apple.developer.icloud-container-environment", newContainerEnvironment);
					}
				}
			}

			return xcentPlist.SaveToString();
		}

		/// <summary>
		/// Constructs a MobileProvision from an xml blob extracted from the real ASN.1 file
		/// </summary>
		public MobileProvision(string EmbeddedPListText)
		{
			Data = new PListHelper(EmbeddedPListText);

			// Now extract things

			// Key: ApplicationIdentifierPrefix, Array<String>
			List<string> prefixList = Data.GetArray("ApplicationIdentifierPrefix", "string");
			if (prefixList.Count > 1)
			{
				s_logger?.LogWarning("Found more than one entry for ApplicationIdentifierPrefix in the .mobileprovision, using the first one found");
			}

			if (prefixList.Count > 0)
			{
				ApplicationIdentifierPrefix = prefixList[0];
			}

			// Example date string from the XML: "2014-06-30T20:45:55Z";
			DateTimeStyles appleDateStyle = DateTimeStyles.AllowWhiteSpaces | DateTimeStyles.AssumeUniversal | DateTimeStyles.AdjustToUniversal;

			string creationDateString;
			if (Data.GetDate("CreationDate", out creationDateString))
			{
				CreationDate = DateTime.Parse(creationDateString, CultureInfo.InvariantCulture, appleDateStyle);
			}

			string expirationDateString;
			if (Data.GetDate("ExpirationDate", out expirationDateString))
			{
				ExpirationDate = DateTime.Parse(expirationDateString, CultureInfo.InvariantCulture, appleDateStyle);
			}

			// Key: DeveloperCertificates, Array<Data> (uuencoded)
			List<string> certificateList = Data.GetArray("DeveloperCertificates", "data");
			foreach (string encodedCert in certificateList)
			{
				byte[] rawCert = Convert.FromBase64String(encodedCert);
				DeveloperCertificates.Add(X509CertificateLoader.LoadCertificate(rawCert));
			}

			// Key: Name, String
			if (!Data.GetString("Name", out ProvisionName))
			{
				ProvisionName = "(unknown)";
			}

			// Key: ProvisionedDevices, Array<String>
			ProvisionedDeviceIDs = Data.GetArray("ProvisionedDevices", "string");

			// Key: application-identifier, Array<String>
			PListHelper? xcentPlist = null;
			Data.ProcessValueForKey("Entitlements", "dict", delegate (XmlNode valueNode)
			{
				xcentPlist = PListHelper.CloneDictionaryRootedAt(valueNode);
			});

			// Modify the application-identifier to be fully qualified if needed
#pragma warning disable CS8602
			if (!xcentPlist.GetString("application-identifier", out ApplicationIdentifier))
#pragma warning restore CS8602
			{
				ApplicationIdentifier = "(unknown)";
			}

			// check for get-task-allow
			if (xcentPlist != null)
			{
				bDebug = xcentPlist.GetBool("get-task-allow");
			}

			if (!Data.GetString("UUID", out UUID))
			{
				UUID = "(unkown)";
			}

			List<string> platforms = Data.GetArray("Platform", "string");
			if (platforms.Contains("iOS"))
			{
				Platform = "IOS";
			}
			else if (platforms.Contains("tvOS"))
			{
				Platform = "TVOS";
			}
			else
			{
				Platform = "";
			}
		}

		/// <summary>
		/// Does this provision contain the specified UDID?
		/// </summary>
		public bool ContainsUDID(string UDID)
		{
			bool bFound = false;
			if (ProvisionedDeviceIDs != null)
			{
				foreach (string testUDID in ProvisionedDeviceIDs)
				{
					if (testUDID.Equals(UDID, StringComparison.OrdinalIgnoreCase))
					{
						bFound = true;
						break;
					}
				}
			}
			return bFound;
		}
	}

	/// <summary>
	/// This class understands how to get the embedded plist in a .mobileprovision file.  It doesn't
	/// understand the full format and is not capable of writing a new one out or anything similar.
	/// </summary>
	public static class MobileProvisionParser
	{
		private static int StrStrByteArray(byte[] haystack, int offset, string needle)
		{
			byte[] needleBytes = Encoding.UTF8.GetBytes(needle);

			//@TODO: Is there anything better in .NET? That's going to be pretty slow on large files
			for (int i = offset; i < haystack.Length - needleBytes.Length; ++i)
			{
				bool bMatch = true;

				for (int j = 0; j < needleBytes.Length; ++j)
				{
					if (haystack[i + j] != needleBytes[j])
					{
						bMatch = false;
						break;
					}
				}

				if (bMatch)
				{
					return i;
				}
			}

			return -1;
		}

		/// <summary>
		/// Parse the file
		/// </summary>
		public static MobileProvision? ParseFile(byte[] RawData)
		{
			//@TODO: This file is just an ASN.1 stream, should find or make a raw ASN1 parser and use
			// that instead of this (theoretically fragile) code (particularly the length extraction)

			string startPattern = "<?xml";
			string endPattern = "</plist>";

			// Search the start pattern
			int startPos = StrStrByteArray(RawData, 0, startPattern);
			if (startPos != -1)
			{
				// Search the end pattern
				int endPos = StrStrByteArray(RawData, startPos, endPattern);
				if (endPos != -1)
				{
					// Offset the end position to take in account the end pattern
					endPos += endPattern.Length;

					// Convert the data to a string
					string plistText = Encoding.UTF8.GetString(RawData, startPos, endPos - startPos);

					// Return the constructed 'mobile provision'
					return new MobileProvision(plistText);
				}
			}

			// Unable to find the start of the plist data
			Log.Logger.LogError("Failed to find embedded plist in .mobileprovision file");
			return null;
		}

		/// <summary>
		/// Parse the file
		/// </summary>
		public static MobileProvision? ParseFile(Stream InputStream)
		{
			// Read in the entire file
			int numBytes = (int)InputStream.Length;
			byte[] rawData = new byte[numBytes];
			InputStream.ReadExactly(rawData, 0, numBytes);

			return ParseFile(rawData);
		}

		/// <summary>
		/// Parse the file
		/// </summary>
		public static MobileProvision ParseFile(string Filename)
		{
			FileStream inputStream = File.OpenRead(Filename);
			MobileProvision? result = ParseFile(inputStream);
			inputStream.Close();
			if (result == null)
			{
				throw new Exception("Failed to parse mobile provision file");
			}
			result.FileName ??= Filename;

			return result;
		}
	}

	/// <summary>
	/// The code signing config class
	/// </summary>
	public static class CodeSigningConfig
	{
		/// <summary>
		/// The game directory
		/// </summary>
		internal static string s_gameDirectory = "";        // "..\\..\\..\\..\\Engine\\Source\\UE4";

		/// <summary>
		/// The binaries directory
		/// </summary>
		internal static string s_binariesDirectory = "";    // "..\\..\\..\\..\\Engine\\Binaries\\IOS\\"

		/// <summary>
		/// Optional Prefix to append to .xcent and .mobileprovision files, for handling multiple certificates on same source game
		/// </summary>
		internal static string s_signingPrefix = "";

		/// <summary>
		/// PCStagingRootDir
		/// </summary>
		internal static string s_pcStagingRootDir = "";

		/// <summary>
		/// The staging directory from UAT that is passed into IPP (for repackaging, etc...)
		/// </summary>
		internal static string s_repackageStagingDirectory = "";

		/// <summary>
		/// The project file that is passed into IPP from UAT
		/// </summary>
		internal static string s_projectFile = "";

		/// <summary>
		/// Optional value specifying that we are working with tvOS
		/// </summary>
		internal static string s_osString = "IOS";

		/// <summary>
		/// The local build directory (on PC)
		/// </summary>
		public static string BuildDirectory
		{
			get
			{
				string standardGameBuildDir = s_gameDirectory + @"\Build\IOS";
				// if the normal Build dir exists, return it, otherwise, use the program Resources directory
				return Path.GetFullPath(Directory.Exists(standardGameBuildDir) ?
					standardGameBuildDir :
					s_gameDirectory + @"\Resources\IOS");
			}
		}

		/// <summary>
		/// The shared (Engine) build directory (on PC)
		/// </summary>
		public static string EngineBuildDirectory => Path.Combine(Unreal.EngineDirectory.FullName, "Build", CodeSigningConfig.s_osString);

		/// <summary>
		/// The local build intermediate directory (on PC)
		/// </summary>
		public static string IntermediateDirectory
		{
			get
			{
				string intermediateGameBuildDir = s_gameDirectory + @"\Intermediate\" + CodeSigningConfig.s_osString;
				// if the normal Build dir exists, return it, otherwise, use the program Resources directory
				return Path.GetFullPath(Directory.Exists(intermediateGameBuildDir) ?
					intermediateGameBuildDir :
					BuildDirectory);
			}
		}

		/// <summary>
		/// The local directory cooked files are placed (on PC)
		/// </summary>
		public static string CookedDirectory => Path.GetFullPath(s_gameDirectory + @"\Saved\Cooked\" + CodeSigningConfig.s_osString);

		/// <summary>
		/// The local directory config files are placed (on PC)
		/// </summary>
		public static string ConfigDirectory => Path.GetFullPath(s_gameDirectory + @"\Saved\Config");

		/// <summary>
		/// The engine config files are placed (on PC)
		/// </summary>
		public static string DefaultConfigDirectory => Path.Combine(Unreal.EngineDirectory.FullName, "Engine/Config");

		/// <summary>
		/// The engine directory
		/// </summary>
		public static string EngineDirectory => Unreal.EngineDirectory.FullName;

		/// <summary>
		/// The local directory that a payload (GameName.app) is assembled into before being copied to the Mac (on PC)
		/// </summary>
		public static string PayloadRootDirectory => Path.GetFullPath(s_pcStagingRootDir + @"\Payload");

		/// <summary>
		/// Program_GameName
		/// </summary>
		internal static string s_programGameName = "";

		/// <summary>
		/// Returns the name of the file containing user overrides that will be applied when packaging on PC
		/// </summary>
		public static string GetPlistOverrideFilename()
		{
			return GetPlistOverrideFilename(false);
		}

		/// <summary>
		/// GetPlistOverrideFilename
		/// </summary>
		public static string GetPlistOverrideFilename(bool bWantDistributionOverlay)
		{
			string prefix = "";
			if (bWantDistributionOverlay)
			{
				prefix = "Distro_";
			}

			return Path.Combine(BuildDirectory, prefix + s_programGameName + "Overrides.plist");
		}

		/// <summary>
		/// Is this a distribution packaging build?  Controls a number of aspects of packing (which signing prefix and provisioning profile to use, etc...)
		/// </summary>
		internal static bool s_bForDistribution = false;

		/// <summary>
		/// Whether or not to strip symbols (they will always be stripped when packaging for distribution)
		/// </summary>
		internal static bool s_bForceStripSymbols = false;

		/// <summary>
		/// Whether the install should be performed on a provision
		/// </summary>
		internal static bool s_bProvision = false;

		/// <summary>
		/// provision to be installed
		/// </summary>
		internal static string s_provision = "";

		/// <summary>
		/// provision to be installed
		/// </summary>
		internal static string s_provisionUUID = "";

		/// <summary>
		/// Whether the install should be performed on a certificate
		/// </summary>
		internal static bool s_bCert = false;

		/// <summary>
		/// Certificate to be installed
		/// </summary>
		internal static string s_certificate = "";

		/// <summary>
		/// A name to use for the bundle indentifier and display name when resigning
		/// </summary>
		internal static string? s_overrideBundleName = null;

		/// <summary>
		/// The code signing identity to use when signing via RPC
		/// </summary>
		internal static string? s_codeSigningIdentity;

		/// <summary>
		/// Returns a path to the place to back up documents from a device
		/// </summary>
		/// <returns></returns>
		public static string GetRootBackedUpDocumentsDirectory()
		{
			return Path.GetFullPath(Path.Combine(s_gameDirectory + @"\" + CodeSigningConfig.s_osString + "_Backups"));
		}

		/// <summary>
		/// The init
		/// </summary>
		public static bool Initialize(FileReference? ProjectFile, bool bIsTVOS)
		{
			// if the path is a directory (relative to where the game was launched from), then get the absolute directory
			string fullGamePath;
			string origGamePath;

			if (ProjectFile == null)
			{
				fullGamePath = Unreal.EngineDirectory.FullName;
				origGamePath = "Engine";
				s_programGameName = "UnrealGame";
			}
			else
			{
				fullGamePath = origGamePath = CodeSigningConfig.s_projectFile = ProjectFile.FullName;
				s_programGameName = ProjectFile.GetFileNameWithoutAnyExtensions();
				CodeSigningConfig.s_projectFile = ProjectFile.FullName;
			}

			s_osString = bIsTVOS ? "TVOS" : "IOS";

			if (Directory.Exists(fullGamePath))
			{
				s_gameDirectory = fullGamePath;
			}
			// is it a file? if so, just use the file's directory
			else if (File.Exists(fullGamePath))
			{
				s_gameDirectory = Path.GetDirectoryName(fullGamePath)!;
			}

			if (!Directory.Exists(s_gameDirectory))
			{
				Console.ForegroundColor = ConsoleColor.Red;
				Console.WriteLine();
				Console.WriteLine("Unable to find a game or program {0}. You may need to specify a path to the program", origGamePath);
				Console.ResetColor();
				return false;
			}

			// special case handling for anything inside Engine/Source, it will go to the Engine/Binaries directory, not the Game's binaries directory
			if (origGamePath.Replace("\\", "/", StringComparison.Ordinal).Contains("Engine/Source", StringComparison.Ordinal))
			{
				s_binariesDirectory = Path.Combine(Unreal.EngineDirectory.FullName, "Binaries", s_osString);
			}
			else if (!origGamePath.Replace("\\", "/", StringComparison.Ordinal).Contains(@"Binaries/" + s_osString, StringComparison.Ordinal))
			{
				// no sense in adding Binaries\IOS when it's already there. This is a special case to handle packaging UnrealLaunchDaemon from the command line.
				s_binariesDirectory = Path.Combine(s_gameDirectory, "Binaries", s_osString) + "/";
			}
			else
			{
				s_binariesDirectory = s_gameDirectory;
			}

			CodeSigningConfig.s_codeSigningIdentity = CodeSigningConfig.s_bForDistribution ? "iPhone Distribution" : "iPhone Developer";

			// Windows doesn't allow environment vars to be set to blank so detect "none" and treat it as such
			if (CodeSigningConfig.s_signingPrefix == "none")
			{
				CodeSigningConfig.s_signingPrefix = CodeSigningConfig.s_bForDistribution ? "Distro_" : "";
			}

			return true;
		}
	}
}

