// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "TedsOperationsResult.h"

namespace UE::Editor::DataStorage
{
class ICoreProvider;
}

namespace UE::Editor::DataStorage::Operations
{
	/** Probe call to test superficially if the given input is potentially acceptable for the operation. */
	using FProbeCallback = TFunction<bool(const ICoreProvider&, RowHandle)>;
	/** Test call to query if the operation for the given input can be executed. */
	using FTestCallback  = TFunction<bool(ICoreProvider&, RowHandle)>;
	/** Apply call to execute the operation for the given input. */
	using FApplyCallback = TFunction<TOptional<FResult>(ICoreProvider&, RowHandle)>;
}
