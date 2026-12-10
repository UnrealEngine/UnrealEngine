// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"

namespace UE::Localization::Private
{

/**
 * Get the encoding to use when saving a manifest or archive file.
 * Files are saved as UTF-8 by default, but an existing UTF-16 file keeps its encoding to avoid churning the whole file in source control.
 */
inline FFileHelper::EEncodingOptions GetJsonInternationalizationFileEncoding(const TCHAR* InFilename)
{
	TUniquePtr<FArchive> FileReader(IFileManager::Get().CreateFileReader(InFilename, FILEREAD_Silent));
	if (FileReader && FileReader->TotalSize() >= 2)
	{
		uint8 Bom[2] = { 0, 0 };
		FileReader->Serialize(Bom, sizeof(Bom));

		// Keep the legacy encoding rather than risk converting a UTF-16 file we failed to read
		if (FileReader->IsError())
		{
			return FFileHelper::EEncodingOptions::ForceUnicode;
		}

		const bool bIsUTF16LE = Bom[0] == 0xFF && Bom[1] == 0xFE;
		const bool bIsUTF16BE = Bom[0] == 0xFE && Bom[1] == 0xFF;
		if (bIsUTF16LE || bIsUTF16BE)
		{
			return FFileHelper::EEncodingOptions::ForceUnicode;
		}
	}

	return FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM;
}

} // namespace UE::Localization::Private
