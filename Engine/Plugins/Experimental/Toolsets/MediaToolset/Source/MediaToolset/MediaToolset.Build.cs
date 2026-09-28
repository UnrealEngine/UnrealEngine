// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MediaToolset : ModuleRules
{
	public MediaToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[]
		{
			"AsyncFunctionResult",
			"Core",
			"CoreUObject",
			"FileSystemToolset",
			"ToolsetCore",
			"ToolsetRegistry",
			"ImageCore",
			"ImageWrapper"
		});
		// The reader gates its Media Foundation code on this same definition, so a platform that
		// does not link the import libraries cannot compile calls into them either, and reports
		// video as unsupported instead of failing to build. Win64 is the only platform the
		// reader is validated on.
		bool bWithMediaFoundation = Target.Platform == UnrealTargetPlatform.Win64;
		PrivateDefinitions.Add("MEDIATOOLSET_WITH_MEDIA_FOUNDATION=" + (bWithMediaFoundation ? "1" : "0"));
		if (bWithMediaFoundation)
		{
			// mfuuid is a static GUID library with no module to delay load behind it.
			PublicDelayLoadDLLs.AddRange(new[] { "mfplat.dll", "mfreadwrite.dll", "propsys.dll" });
			PublicSystemLibraries.AddRange(new[] { "mfplat.lib", "mfreadwrite.lib", "mfuuid.lib", "propsys.lib" });
		}
	}
}
