// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"

namespace UE::Editor::DataStorage::Operations
{

enum class EResultType
{
	Created,
	Modified,
	Removed,
};

struct FResultEntry
{
	RowHandle   Row;
	EResultType Type;
};

using FResult = TArray<FResultEntry>;

}
