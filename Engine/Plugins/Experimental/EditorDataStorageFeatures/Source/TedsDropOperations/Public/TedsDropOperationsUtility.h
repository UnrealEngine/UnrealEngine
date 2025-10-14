// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#define UE_API TEDSDROPOPERATIONS_API

class FDragDropOperation;
namespace UE::Editor::DataStorage
{
class FRowHandleArray;
}

namespace UE::Editor::DataStorage::DragAndDrop
{

UE_API void GetRowsFromData(FRowHandleArray& OutRows, const FDragDropOperation& InData);

}

#undef UE_API
