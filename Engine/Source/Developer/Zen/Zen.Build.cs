// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;
using System.IO;
using System.Linq;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class Zen : ModuleRules
{
	public Zen(ReadOnlyTargetRules Target) : base(Target)
	{
		bRequiresPlatformSDK = true;

		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "Sockets", "SSL", "Json", "DevHttp", "HTTP" });
		PrivateIncludePathModuleNames.AddRange(new string[] { "DesktopPlatform", "Analytics" });

		// Only the build-service path reports telemetry, so tools that just launch or talk to a local zenserver can
		// drop the analytics stack by adding UE_ZEN_WITH_STUDIO_TELEMETRY=0 to their target's GlobalDefinitions.
		// An absent module is treated as an absent dependency rather than a build failure, so trees that strip
		// StudioTelemetry still compile.
		bool bTargetDisabledStudioTelemetry = Target.GlobalDefinitions.Contains("UE_ZEN_WITH_STUDIO_TELEMETRY=0");
		bool bWithStudioTelemetry = !bTargetDisabledStudioTelemetry
			&& Directory.Exists(Path.Combine(EngineDirectory, "Source", "Runtime", "StudioTelemetry"));
		if (bWithStudioTelemetry)
		{
			PrivateDependencyModuleNames.Add("StudioTelemetry");
		}
		if (!bTargetDisabledStudioTelemetry)
		{
			// Skipped when the target already defined it, so the two do not collide as a macro redefinition.
			PrivateDefinitions.Add("UE_ZEN_WITH_STUDIO_TELEMETRY=" + (bWithStudioTelemetry ? "1" : "0"));
		}
		
		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) && Target.WindowsPlatform.bUseXCurl)
		{
			PublicDependencyModuleNames.Add("XCurl");
		}
		else
		{		
		AddEngineThirdPartyPrivateStaticDependencies(Target, "libcurl");
		}
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PrivateDefinitions.Add("WITH_CURL=1");
	}
}
