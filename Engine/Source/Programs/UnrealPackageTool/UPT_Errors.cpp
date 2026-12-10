// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UPT_Errors.h"

// Single definition point for the error module and every error declared in UPT_Errors.h.
UE_DEFINE_ERROR_MODULE(UE::PackageTool::Errors)
UE_DEFINE_ERROR(UE::PackageTool::Errors, FileIOError)
UE_DEFINE_ERROR(UE::PackageTool::Errors, FailedToOpenPackage)
UE_DEFINE_ERROR(UE::PackageTool::Errors, FailedToReadPackageSection)
UE_DEFINE_ERROR(UE::PackageTool::Errors, FailedToLoadAssetRegistry)
UE_DEFINE_ERROR(UE::PackageTool::Errors, FailedToOpenDatabase)
UE_DEFINE_ERROR(UE::PackageTool::Errors, FailedToCreatePreparedStatement)
UE_DEFINE_ERROR(UE::PackageTool::Errors, FailedToExecuteStatement)
UE_DEFINE_ERROR(UE::PackageTool::Errors, InputPathNotFound)
UE_DEFINE_ERROR(UE::PackageTool::Errors, PackageHasLicenseeVersion)
UE_DEFINE_ERROR(UE::PackageTool::Errors, OutputPathIsFile)

namespace UE::PackageTool
{

// Holds the first error recorded during a run until the main loop consumes it.
static TOptional<FError> GPendingError;

void RecordError(FError Error)
{
	if (!GPendingError.IsSet())
	{
		GPendingError.Emplace(MoveTemp(Error));
	}
}

TOptional<FError> ConsumePendingError()
{
	TOptional<FError> Result = MoveTemp(GPendingError);
	GPendingError.Reset();
	return Result;
}

} // namespace UE::PackageTool
