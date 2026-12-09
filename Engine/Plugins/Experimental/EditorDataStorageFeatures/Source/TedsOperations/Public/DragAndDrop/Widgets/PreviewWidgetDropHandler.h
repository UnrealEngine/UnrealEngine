// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DragAndDrop/Widgets/WidgetDropHandler.h"

#define UE_API TEDSOPERATIONS_API

struct FTypedElementHandle;

namespace SceneGraphMassEditorTests
{
	class FPreviewWidgetDropHandlerUnderTest;
}

namespace UE::Editor
{

/**
 * Utility type for widgets that accepts drag&drop-events and preview creation on drag-over using teds operations.
 */
class FPreviewWidgetDropHandler : public FWidgetDropHandler
{
public:
	UE_API FPreviewWidgetDropHandler(TWeakObjectPtr<UTypedElementSelectionSet> SelectionSet);
	UE_API virtual ~FPreviewWidgetDropHandler() override;

	bool HasPreviews() const { return !PreviewInputRows.IsEmpty(); }
	
protected:
	UE_API virtual FDropResult ResetOperations(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem) override;	
	UE_API virtual TOptional<FDropResult> Update(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, const FGeometry& Geometry,
		const FDragDropEvent& InputEvent) override;
	UE_API virtual void Stop(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem) override;
	UE_API virtual void Drop(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, const FGeometry& Geometry,
		const FDragDropEvent& InputEvent) override;
	
	UE_API virtual void CreatePreviews(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem);
	UE_API virtual void UpdatePreviews(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem);
	UE_API virtual void RemovePreviews(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem);

	UE_API void GetPreviewRows(DataStorage::FRowHandleArray& OutRows, DataStorage::ICoreProvider& Storage) const;

	UE_API virtual int32 ExecutePreviewDrop(DataStorage::ICoreProvider& Storage, UDropOperationSystem& DropSystem, DataStorage::FRowHandleArrayView InputRows);

private:
	friend class ::SceneGraphMassEditorTests::FPreviewWidgetDropHandlerUnderTest;

	/** Keeps the editor world ticking while this handler owns previews. */
	UE_API void HoldEditorTick();
	/** Releases the hold taken by HoldEditorTick, a no-op when none is held. */
	UE_API void ReleaseEditorTick();

	DataStorage::FRowHandleArray PreviewInputRows;

	TArray<FTypedElementHandle> PreviewElements;

	bool bHoldsEditorTick = false;
};

}

#undef UE_API