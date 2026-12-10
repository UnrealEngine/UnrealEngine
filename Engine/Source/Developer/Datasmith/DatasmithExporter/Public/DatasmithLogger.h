// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class FDatasmithLoggerImpl;

/**
* Logger that holds the errors during the export process.
* The user plugin should display the list of errors at the end of the export.
*/
class FDatasmithLogger
{
public:
	DATASMITHEXPORTER_API FDatasmithLogger();
	DATASMITHEXPORTER_API virtual ~FDatasmithLogger();

	DATASMITHEXPORTER_API void AddGeneralError(const TCHAR* InError);
	DATASMITHEXPORTER_API int32 GetGeneralErrorsCount();
	DATASMITHEXPORTER_API const TCHAR* GetGeneralError(int32 Index) const;
	DATASMITHEXPORTER_API void ResetGeneralErrors();

	DATASMITHEXPORTER_API void AddTextureError(const TCHAR* InError);
	DATASMITHEXPORTER_API int32 GetTextureErrorsCount();
	DATASMITHEXPORTER_API const TCHAR* GetTextureError(int32 Index) const;
	DATASMITHEXPORTER_API void ResetTextureErrors();

	DATASMITHEXPORTER_API void AddMissingAssetError(const TCHAR* InError);
	DATASMITHEXPORTER_API int32 GetMissingAssetErrorsCount();
	DATASMITHEXPORTER_API const TCHAR* GetMissingAssetError(int32 Index) const;
	DATASMITHEXPORTER_API void ResetMissingAssetErrors();

protected:
	FDatasmithLoggerImpl* Impl;

};
