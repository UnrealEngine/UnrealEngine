// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Security.Cryptography.X509Certificates;
using System.Text.RegularExpressions;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Utility class for verifying that you have certain Apple Certificates installed
	/// </summary>
	public partial class AppleCertificateVerification
	{
		private static bool s_certificatesVerified = false;

		[ConfigFile(ConfigHierarchyType.Engine, "/Script/MacTargetPlatform.XcodeProjectSettings", "CertificateHashes")]
		private readonly List<string> _certOfTruthHashes = [];

		[ConfigFile(ConfigHierarchyType.Engine, "/Script/MacTargetPlatform.XcodeProjectSettings", "CertificateTeamIDs")]
		private readonly List<string> _certOfTruthTeamIds = [];

		[ConfigFile(ConfigHierarchyType.Engine, "/Script/MacTargetPlatform.XcodeProjectSettings", "CertValidationFailMessage")]
		private readonly string _certValidationFailMessage = "You don't have the correct cert(s) installed for auto codesigning, please install your team's cert(s)";

		[ConfigFile(ConfigHierarchyType.Engine, "/Script/MacTargetPlatform.XcodeProjectSettings", "CodeSigningTeam")]
		private readonly string _codeSigningTeamID = String.Empty;

		private readonly ILogger _logger;

		/// <summary>
		/// Constructor
		/// </summary>
	    public AppleCertificateVerification(ILogger logger)
	    {
	    	// the config entries shouldn't be in a platform-specific ini file, so we are just
	    	// using the mac platform because we install the certs on mac and the certs are used across
	    	// all apple platforms.
	        ConfigCache.ReadSettings(null, UnrealTargetPlatform.Mac, this);

	        _logger = logger;
	    }

		/// <summary>
		/// Checks for certs that don't match the "certificates of truth" hashes but match the team ID
		/// (and thus are certs which will interfere with xcode's autosigning process)
		/// </summary>
	    private bool FoundInterferingCerts(X509Certificate2Collection certCollection)
	    {
	    	Regex certOrgRegex = new(@"OU=([^,]+)", RegexOptions.IgnoreCase);
			Regex certCommonNameRegex = new(@"CN=([^,]+)", RegexOptions.IgnoreCase);
			HashSet<string> identityHashes = AppleCodeSign.GetCodeSigningIdentityHashes();

			foreach (X509Certificate2 foundCert in certCollection)
			{
				Match certOrgMatch = certOrgRegex.Match(foundCert.Subject);
				string? certOrgVal = certOrgMatch.Success ? certOrgMatch.Groups[1].Value.Trim() : null;

				Match certCommonNameMatch = certCommonNameRegex.Match(foundCert.Subject);
				string? certCommonNameVal = certCommonNameMatch.Success ? certCommonNameMatch.Groups[1].Value.Trim() : null;

				if (String.IsNullOrEmpty(certOrgVal) || String.IsNullOrEmpty(certCommonNameVal))
				{
					continue;
				}

				if (certCommonNameVal.StartsWith("Apple Development: ", StringComparison.Ordinal) && _codeSigningTeamID == certOrgVal &&
				    !_certOfTruthHashes.Contains(foundCert.GetCertHashString()))
				{
					// we found a possible interfering cert, check that that cert has a valid identity it can sign with
					// otherwise it won't interfere
					if(identityHashes.Contains(foundCert.GetCertHashString()))
					{
						_logger.LogError("Found interfering cert identity: {FoundCert.Subject}!", foundCert.Subject);

						return true;
					}
				}
			}

			return false;
	    }

		private bool HasCertsOfTruthInSystemStore()
		{
			if (_certOfTruthHashes.Count == 0 || _certOfTruthTeamIds.Count == 0)
			{
				_logger.LogInformation("No certs of truth reported, skipping certificate verification...");
				return true;
			}
			else if(_certOfTruthHashes.Count != _certOfTruthTeamIds.Count)
			{
				_logger.LogError("Invalid cert of truth config! There should be a hash in CertificateHashes for each team ID in CertificateTeamIDs!");
				return false;
			}

			X509Certificate2Collection foundCertCollection = AppleCodeSign.FindCertificateCollection();

			for (int i = 0; _certOfTruthTeamIds.Count > i; ++i)
			{
				string teamID = _certOfTruthTeamIds[i];
				
				if (teamID == _codeSigningTeamID)
				{
					foreach (X509Certificate2 foundCert in foundCertCollection)
					{
						if (foundCert.GetCertHashString() == _certOfTruthHashes[i])
						{
							_logger.LogDebug($"Found a locally installed Apple certificate matching known Apple certificate of truth.");

							return !FoundInterferingCerts(foundCertCollection);
						}
					}

					return false;
				}
			}

			_logger.LogInformation("No certs of truth matching current team id {CodeSigningTeamID} reported, skipping certificate verification...",
								  _codeSigningTeamID);

			return true;
		}

		/// <summary>
		/// Verifies you have the valid certificate for your associated team installed and
		/// fails the build if not.
		/// </summary> 
		public void VerifyCertificateInstallation()
		{
			if (!s_certificatesVerified)
			{
				if (HasCertsOfTruthInSystemStore())
				{
					_logger.LogInformation("Known Apple certificate for this team is installed!");
				}
				else
				{
					_logger.LogError("{CertValidationFailMessage}", _certValidationFailMessage);
					throw new BuildException("Stopping build due to broken Apple certificate setup...");
				}

				s_certificatesVerified = true;
			}
		}
	}
}
