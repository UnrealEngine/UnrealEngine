// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	class TVOSToolChain : IOSToolChain
	{
		protected override string XnuPlatformDefine => "XNU_PLATFORM_AppleTVOS";

		public TVOSToolChain(ReadOnlyTargetRules inTarget, TVOSProjectSettings inProjectSettings, ILogger inLogger)
			: base(inTarget, inProjectSettings, () => new TVOSToolChainSettings(inProjectSettings, inLogger), ClangToolChainOptions.None, inLogger)
		{
		}
	}
}
