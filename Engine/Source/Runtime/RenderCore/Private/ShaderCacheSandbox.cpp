// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderCacheSandbox.h"

#if WITH_EDITOR

#include "BuildSettings.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Char.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/StringBuilder.h"

DEFINE_LOG_CATEGORY_STATIC(LogShaderCacheSandbox, Log, All);

namespace UE::Shaders::Internal
{

static int32 GShaderCacheSandboxOverride = -1;
static FAutoConsoleVariableRef CVarShaderCacheSandbox(
	TEXT("r.Shaders.CacheSandbox"),
	GShaderCacheSandboxOverride,
	TEXT("Overrides shader cache sandboxing, which redirects shader DDC writes to a machine-local, ")
	TEXT("local-only bucket. Read once at startup.\n")
	TEXT(" -1: Auto - active when the build has local edits to shader-affecting code (default)\n")
	TEXT("  0: Force disabled\n")
	TEXT("  1: Force enabled\n")
	TEXT("WARNING: Only change this if you really know what you are doing. The auto default exists to ")
	TEXT("protect the shared DDC. Forcing it off (0) while iterating on shader-affecting code writes ")
	TEXT("locally compiled shaders & shader maps into the shared cache under canonical keys, potentially ")
	TEXT("poisoning for all users; forcing it on (1) needlessly discards sharing of valid shader builds."),
	ECVF_ReadOnly);

bool IsCacheSandboxingActive()
{
	// Cached for the process lifetime. The CVar override wins when set; otherwise this reflects whether an
	// affecting module was open for edit at build time.
	static const bool bActive = []
	{
		if (GShaderCacheSandboxOverride >= 0)
		{
			return GShaderCacheSandboxOverride != 0;
		}
		return BuildSettings::IsFileSetLocallyModified(ShaderCacheCodeGroup);
	}();
	return bActive;
}

// Log the sandboxing decision before any shaders compile; silent when there are no edits and no override.
// Not earlier than PreRHIInit: the decision is cached on first use, and r.Shaders.CacheSandbox from the
// ini files and -dpcvars is only applied shortly before it.
static FDelayedAutoRegisterHelper GAnnounceCacheSandbox(EDelayedRegisterRunPhase::PreRHIInit, []
{
	const bool bDetected = BuildSettings::IsFileSetLocallyModified(ShaderCacheCodeGroup);
	const bool bActive = IsCacheSandboxingActive();

	if (bActive)
	{
		UE_LOGF(LogShaderCacheSandbox, Display,
			"Shader cache sandboxing is ACTIVE on '%ls' (%ls). Shader DDC writes are routed to a machine-local "
			"bucket and will not propagate to shared/remote DDC.",
			FPlatformProcess::ComputerName(),
			bDetected ? TEXT("local edits to shader-affecting code detected")
					  : TEXT("forced on via r.Shaders.CacheSandbox"));
	}
	else if (bDetected)
	{
		// Edits were detected but the override disabled sandboxing: warn, since the shared cache is at risk.
		UE_LOGF(LogShaderCacheSandbox, Warning,
			"Shader cache sandboxing is DISABLED via r.Shaders.CacheSandbox despite local edits to "
			"shader-affecting code; shader DDC writes from this build may pollute the shared cache.");
	}
});

FAnsiStringView GetCacheBucketSuffix()
{
	if (!IsCacheSandboxingActive())
	{
		return FAnsiStringView();
	}

	// Sanitize the machine name to the alphanumeric charset FCacheBucket allows (machine names commonly
	// contain '-'). Computed once; the machine name is fixed for the process lifetime.
	static const TAnsiStringBuilder<64>& Suffix = []() -> const TAnsiStringBuilder<64>&
	{
		static TAnsiStringBuilder<64> Builder;
		for (const TCHAR* Ch = FPlatformProcess::ComputerName(); *Ch != TEXT('\0'); ++Ch)
		{
			if (FChar::IsAlnum(*Ch))
			{
				Builder.AppendChar(static_cast<ANSICHAR>(*Ch));
			}
		}
		return Builder;
	}();
	return Suffix.ToView();
}

UE::DerivedData::ECachePolicy ApplyCachePolicy(UE::DerivedData::ECachePolicy Policy)
{
	using namespace UE::DerivedData;
	if (!IsCacheSandboxingActive())
	{
		return Policy;
	}
	// Strip the remote bits so sandboxed shader data stays in the local DDC and never propagates upstream.
	return Policy & ~(ECachePolicy::StoreRemote | ECachePolicy::QueryRemote);
}

UE::DerivedData::FCacheBucket MakeCacheBucket(FUtf8StringView BaseName, FStringView DisplayName)
{
	using namespace UE::DerivedData;
	if (!IsCacheSandboxingActive())
	{
		return DisplayName.IsEmpty() ? FCacheBucket(BaseName) : FCacheBucket(BaseName, DisplayName);
	}

	TUtf8StringBuilder<128> Name;
	Name << BaseName;

	// Append the sanitized machine name, truncating it so the combined name stays within the bucket-name
	// limit. The suffix is alphanumeric ASCII, so its bytes are identical in ANSI and UTF-8.
	const FAnsiStringView Suffix = GetCacheBucketSuffix();
	const int32 SuffixBudget = FCacheBucket::MaxNameLen - Name.Len();
	if (SuffixBudget > 0 && !Suffix.IsEmpty())
	{
		Name.Append(reinterpret_cast<const UTF8CHAR*>(Suffix.GetData()), FMath::Min(Suffix.Len(), SuffixBudget));
	}

	checkf(FCacheBucket::IsValidName(Name.ToView()),
		TEXT("MakeCacheBucket produced an invalid cache bucket name (length %d)."), Name.Len());

	return DisplayName.IsEmpty() ? FCacheBucket(Name.ToView()) : FCacheBucket(Name.ToView(), DisplayName);
}

} // namespace UE::Shaders::Internal

#endif // WITH_EDITOR
