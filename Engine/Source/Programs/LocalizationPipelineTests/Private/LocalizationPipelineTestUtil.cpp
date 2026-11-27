// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalizationPipelineTestUtil.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace UE::Localization::Pipeline::Tests
{

FScopedTestDirectory::FScopedTestDirectory()
{
	Path = FPaths::Combine(FPaths::EngineSavedDir(), TEXT("LocalizationPipelineTests"), FGuid::NewGuid().ToString());
	IFileManager::Get().MakeDirectory(*Path, /*Tree*/true);
}

FScopedTestDirectory::~FScopedTestDirectory()
{
	IFileManager::Get().DeleteDirectory(*Path, /*RequireExists*/false, /*Tree*/true);
}

bool WriteTestFile(const FString& FilePath, const FString& Contents)
{
	// Written as UTF-8 without a BOM, which is how the localization pipeline's own files are written.
	return FFileHelper::SaveStringToFile(Contents, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

}
