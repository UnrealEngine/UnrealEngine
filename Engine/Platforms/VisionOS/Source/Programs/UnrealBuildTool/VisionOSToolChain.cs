// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class VisionOSToolChain : IOSToolChain
	{
		protected override string XnuPlatformDefine => "XNU_PLATFORM_XROS";

		public VisionOSToolChain(ReadOnlyTargetRules inTarget, VisionOSProjectSettings inProjectSettings, ILogger inLogger)
			: base(inTarget, inProjectSettings, () => new VisionOSToolChainSettings(inProjectSettings, inLogger), ClangToolChainOptions.None, inLogger)
		{
		}
	}
}
