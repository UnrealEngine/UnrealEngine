// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class XMPP : ModuleRules
{
	protected virtual bool bTargetPlatformSupportsStrophe
	{
		get =>
			Target.IsInPlatformGroup(UnrealPlatformGroup.Windows) ||
			Target.Platform == UnrealTargetPlatform.Android ||
			Target.Platform == UnrealTargetPlatform.IOS ||
			Target.Platform == UnrealTargetPlatform.Mac ||
			Target.IsInPlatformGroup(UnrealPlatformGroup.Unix);
	}

	protected virtual bool bRequireOpenSSL { get { return false; } }

	/** Default of Xmpp.PingOnAppResume, for platforms where suspended connections can be left dead without reporting an error */
	protected virtual bool bPingOnAppResumeByDefault { get { return false; } }

	/** Does the platform implement FXmppNetworkConnectivity? Otherwise the network is considered always ready. */
	protected virtual bool bPlatformProvidesNetworkConnectivity { get { return false; } }

	public XMPP(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDefinitions.Add("XMPP_PACKAGE=1");
		PrivateDefinitions.Add("XMPP_PING_ON_APP_RESUME_BY_DEFAULT=" + (bPingOnAppResumeByDefault ? "1" : "0"));
		PrivateDefinitions.Add("XMPP_WITH_PLATFORM_NETWORK_CONNECTIVITY=" + (bPlatformProvidesNetworkConnectivity ? "1" : "0"));

		PrivateDependencyModuleNames.AddRange(
			new string[] 
			{ 
				"Core",
				"Json"
			}
		);

		if (bTargetPlatformSupportsStrophe)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "libstrophe");
			PrivateDependencyModuleNames.Add("WebSockets");
			PrivateDefinitions.Add("WITH_XMPP_STROPHE=1");
		}
		else
		{
			PrivateDefinitions.Add("WITH_XMPP_STROPHE=0");
		}

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Windows) ||
			Target.Platform == UnrealTargetPlatform.Mac ||
			bRequireOpenSSL)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		}
		else if (Target.IsInPlatformGroup(UnrealPlatformGroup.Unix))
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "libcurl");
		}
	}
}
