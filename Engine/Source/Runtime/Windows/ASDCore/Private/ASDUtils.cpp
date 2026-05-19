// Copyright Epic Games, Inc. All Rights Reserved.

#include "ASDUtils.h"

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

FString GetDefaultPSDBDirectory()
{
	if (!FPaths::HasProjectPersistentDownloadDir())
	{
		return FString();
	}
	return FPaths::ProjectPersistentDownloadDir() / TEXT("ASD");
}

} // namespace ASDCore
