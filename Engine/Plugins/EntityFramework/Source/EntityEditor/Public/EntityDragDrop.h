// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

struct FTypedElementHandle;
class  FDragDropOperation;
class  ULevel;
namespace verse
{
class entity;
}

#define UE_API ENTITYEDITOR_API

namespace UE::Editor::Entity
{
	
struct FDropResult
{
	/** A list of elements that were created by the drop operation. */
	TArray<FTypedElementHandle> Elements;
};

/** Checks if the given drop operation may be applied to the target entity.
 * @param Target The target entity that the drop would be applied to.
 * @param Operation The drop data that would be applied.
 * @param OutError [optional] On failure, the text to receive a description of why the operation would fail.
 * @returns True if the operation may be applied to the target entity, otherwise false.
 */
UE_API bool CanDrop(TNotNull<const verse::entity*> Target, const FDragDropOperation& Operation, FText* OutError = nullptr);
	
/** Tries to apply the given drop operation to the target entity.
 * @param Target The target entity that the drop is applied to.
 * @param Operation The drop data that is applied.
 * @param OutError [optional] On failure, the text to receive a description of why the operation failed.
 * @returns A valid drop result if the operation was successful, otherwise false.
 */
UE_API TOptional<FDropResult> Drop(TNotNull<verse::entity*> Target, const FDragDropOperation& Operation, FText* OutError = nullptr);
	
/** Checks if the given drop operation may be applied to the target level.
 * @param Target The target level that the drop would be applied to.
 * @param Operation The drop data that would be applied.
 * @param OutError [optional] On failure, the text to receive a description of why the operation would fail.
 * @returns True if the operation may be applied to the target level, otherwise false.
 */
UE_API bool CanDrop(TNotNull<const ULevel*> Target, const FDragDropOperation& Operation, FText* OutError = nullptr);

/** Tries to apply the given drop operation to the target level.
 * @param Target The target level that the drop is applied to.
 * @param Operation The drop data that is applied.
 * @param OutError [optional] On failure, the text to receive a description of why the operation failed.
 * @returns A valid drop result if the operation was successful, otherwise false.
 */
UE_API TOptional<FDropResult> Drop(TNotNull<ULevel*> Target, const FDragDropOperation& Operation, FText* OutError = nullptr);

}

#undef UE_API
