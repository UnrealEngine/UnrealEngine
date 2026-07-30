// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDUtils.h"
#include "ASDCoreLog.h"

#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"

namespace ASDCore
{

FString GetDefaultEngineName()
{
	const FEngineVersion& V = FEngineVersion::Current();
	return FString::Printf(TEXT("%s%u.%u"), *FApp::GetEpicProductIdentifier(), V.GetMajor(), V.GetMinor());
}

uint64 GetDefaultAppVersion()
{
	return (1ULL << 48) | static_cast<uint64>(FEngineVersion::Current().GetChangelist());
}

uint64 GetDefaultEngineVersion()
{
	const FEngineVersion& V = FEngineVersion::Current();
	return (static_cast<uint64>(V.GetMajor()) << 48)
	     | (static_cast<uint64>(V.GetMinor()) << 32)
	     | (static_cast<uint64>(V.GetPatch()) << 16);
}

FString GetDefaultPSDBInstallSubdir()
{
	return TEXT(".egstore/ASD");
}

FString GetDefaultPSDBDirectory()
{
	const FString ProjectDir = FPaths::ProjectDir();
	if (ProjectDir.IsEmpty())
	{
		return FString();
	}

	// Install root is parent of ProjectDir; PSDBs live under install_root/.egstore/ASD.
	FString InstallRoot = ProjectDir / TEXT("..");
	FPaths::CollapseRelativeDirectories(InstallRoot);
	InstallRoot = FPaths::ConvertRelativePathToFull(InstallRoot);

	return InstallRoot / GetDefaultPSDBInstallSubdir();
}

FString SanitizeAdapterFamilyName(const FString& RawName)
{
	FString Safe = RawName;
	TCHAR FirstUnexpectedCharacter = 0;
	for (TCHAR& C : Safe)
	{
		const bool bIsExpectedSeparator = C == TEXT(':');
		const bool bIsUnsafe = C == TEXT('\"') || C == TEXT('<') || C == TEXT('>') ||
			C == TEXT('/') || C == TEXT('\\') || C == TEXT('|') || C == TEXT('?') ||
			C == TEXT('*') || bIsExpectedSeparator || C < 32;
		if (bIsUnsafe)
		{
			if (!bIsExpectedSeparator && FirstUnexpectedCharacter == 0)
			{
				FirstUnexpectedCharacter = C;
			}
			C = TEXT('_');
		}
	}

	if (FirstUnexpectedCharacter != 0)
	{
		UE_LOG(LogASDCore, Warning,
			TEXT("SanitizeAdapterFamilyName: replaced unexpected filesystem-unsafe character "
			     "U+%04X in adapter family name '%s' with '_'."),
			(uint32)FirstUnexpectedCharacter, *RawName);
	}
	return Safe;
}

} // namespace ASDCore
