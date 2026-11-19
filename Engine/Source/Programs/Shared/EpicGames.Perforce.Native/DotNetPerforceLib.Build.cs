// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public class DotNetPerforceLib : ModuleRules
{
	public DotNetPerforceLib(ReadOnlyTargetRules target) : base(target)
	{
		if (target.Platform == UnrealTargetPlatform.Win64)
		{
			PrivateDefinitions.Add("OS_NT");
			PrivateDefinitions.Add("_CRT_NONSTDC_NO_DEPRECATE");
		}

		PublicIncludePathModuleNames.Add("Core");

		PrivateDependencyModuleNames.Add("OpenSSL");

		string apiPath = Target.UEThirdPartySourceDirectory + "Perforce/p4api-2023.2/";
		if (target.Platform == UnrealTargetPlatform.Linux)
		{
			// The 2023.2 Linux libraries are built against OpenSSL 1.1.1 and import
			// functions that OpenSSL 3 removed. A target on OpenSSL 3 takes the P4API
			// built for it, as the Perforce module does.
			string linuxApiPath = apiPath + "Linux/";
			if (OpenSSL.TargetUsesOpenSSL3(target))
			{
				linuxApiPath = Target.UEThirdPartySourceDirectory + "Perforce/p4api-2025.1/Linux/" + OpenSSL.GetDependentLibrarySubdirectory(target) + "/";
			}

			PublicSystemIncludePaths.Add(linuxApiPath + "include");
			PublicAdditionalLibraries.Add(linuxApiPath + "lib/libclient.a");
			PublicAdditionalLibraries.Add(linuxApiPath + "lib/librpc.a");
			PublicAdditionalLibraries.Add(linuxApiPath + "lib/libsupp.a");
			PublicAdditionalLibraries.Add(linuxApiPath + "lib/libp4script_cstub.a");

			PublicSystemLibraries.Add("dl");
		}
		else if (target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicIncludePaths.Add(apiPath + "Mac/include");
			PublicAdditionalLibraries.Add(apiPath + "Mac/lib/libclient.a");
			PublicAdditionalLibraries.Add(apiPath + "Mac/lib/librpc.a");
			PublicAdditionalLibraries.Add(apiPath + "Mac/lib/libsupp.a");
			PublicAdditionalLibraries.Add(apiPath + "Mac/lib/libp4script_cstub.a");

			PublicFrameworks.Add("Foundation");
			PublicFrameworks.Add("CoreFoundation");
			PublicFrameworks.Add("CoreGraphics");
			PublicFrameworks.Add("CoreServices");
			PublicFrameworks.Add("Security");
		}
		else if (target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicIncludePaths.Add(apiPath + "Win64/include");
			PublicAdditionalLibraries.Add(apiPath + "Win64/lib/libclient.lib");
			PublicAdditionalLibraries.Add(apiPath + "Win64/lib/librpc.lib");
			PublicAdditionalLibraries.Add(apiPath + "Win64/lib/libsupp.lib");
			PublicAdditionalLibraries.Add(apiPath + "Win64/lib/libp4script_cstub.lib");
		}
	}
}