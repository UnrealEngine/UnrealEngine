// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CookArtifactViewCommon.h"
#include "Templates/SharedPointer.h"

class FLayeredCookArtifactView
	: public FCookArtifactViewCommon
{
public:
	FLayeredCookArtifactView() = default;

	void Initialize(bool bCleanBuild) override
	{
		for (TSharedRef<UE::Cook::ICookArtifactView>& Layer : Layers)
		{
			Layer->Initialize(bCleanBuild);
		}
	}

	IOSTOREUTILITIES_API void AddLayer(TSharedRef<UE::Cook::ICookArtifactView> InLayer);
	IOSTOREUTILITIES_API bool RemoveLayer(TSharedRef<UE::Cook::ICookArtifactView> InLayer);
	IOSTOREUTILITIES_API void EmptyLayers();

	IOSTOREUTILITIES_API bool FileExists(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API int64 FileSize(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API IFileHandle* OpenRead(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API bool Delete(const TCHAR* Filename) override;
	IOSTOREUTILITIES_API bool DeleteDirectory(const TCHAR* Directory, bool bRequireExists = false, bool bTree = false) override;
	IOSTOREUTILITIES_API bool DirectoryExists(const TCHAR* Directory) override;
	IOSTOREUTILITIES_API TOptional<FIoHash> GetStorageServerHash(const TCHAR* Filename) override;

	IOSTOREUTILITIES_API bool IterateDirectory(const TCHAR* Directory, IPlatformFile::FDirectoryVisitor& Visitor) override;
private:
	TArray<TSharedRef<UE::Cook::ICookArtifactView>> Layers;
};
