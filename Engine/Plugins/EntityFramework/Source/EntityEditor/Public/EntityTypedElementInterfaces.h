// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Framework/TypedElementSelectionSet.h" // FTypedElementSelectionCustomization
#include "Elements/Framework/TypedElementAssetEditorToolkitHostMixin.h"
#include "Elements/Framework/TypedElementViewportInteraction.h"
#include "Elements/Interfaces/TedsTypedElementBridgeInterface.h"
#include "Elements/Interfaces/TypedElementAssetDataInterface.h"
#include "Elements/Interfaces/TypedElementDetailsInterface.h"
#include "Elements/Interfaces/TypedElementEditorVisualizerInterface.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Elements/Interfaces/TypedElementSelectionInterface.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Elements/Actor/ActorElementEditorWorldInterface.h"
#include "Elements/Component/ComponentElementEditorSelectionInterface.h"
#include "Entity.h"
#include "Exporters/Exporter.h"
#include "UObject/NameTypes.h"

#include "EntityTypedElementInterfaces.generated.h"

/**
 * Injects entity-specific code into the level editor selection behavior, for instance allowing a prefab to be
 * selected when one of its children is clicked.
 */
class FEntityElementLevelEditorSelectionCustomization : public FTypedElementSelectionCustomization, public FTypedElementAssetEditorToolkitHostMixin
{
public:
	ENTITYEDITOR_API virtual bool CanSelectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool CanDeselectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool SelectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListRef InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool DeselectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListRef InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool AllowSelectionModifiers(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InSelectionSet) override;
	ENTITYEDITOR_API virtual FTypedElementHandle GetSelectionElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) override;
	ENTITYEDITOR_API virtual void GetNormalizedElements(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InSelectionSet, const FTypedElementSelectionNormalizationOptions& InNormalizationOptions, FTypedElementListRef OutNormalizedElements) override;

private:
	friend class FEntityElementPrefabEditorSelectionCustomization;
	// Implementation of GetNormalizedElements is static so that FEntityElementPrefabEditorSelectionCustomization can reuse it without inheriting the rest
	ENTITYEDITOR_API static void GetNormalizedElementsImpl(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InSelectionSet, const FTypedElementSelectionNormalizationOptions& InNormalizationOptions, FTypedElementListRef OutNormalizedElements);
};

/**
 * Handles low level selection behavior for entities (marking them selected in TEDS, etc). Currently has fallbacks to the
 * (temporary) proxy actor system.
 */
// This is a UObject to allow it to be registered with UTypedElementRegistry
UCLASS(MinimalAPI)
class UEntityElementEditorSelectionInterface : public UObject, public ITypedElementSelectionInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual bool SelectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool DeselectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool IsElementSelected(const FTypedElementHandle& InElementHandle, const FTypedElementListConstPtr& SelectionSetPtr, const FTypedElementIsSelectedOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool ShouldPreventTransactions(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual TUniquePtr<ITypedElementTransactedElement> CreateTransactedElementImpl() override;
};

/**
 * A class that is used to hold a reference to the verse::entities that are to be copied.
 * It is used with an appropriate UExporter to write out the verse::entities to a string format appropriate
 * for copy/paste to a clipboard
 */
UCLASS(MinimalAPI)
class UEntityElementsCopy : public UObject
{
	GENERATED_BODY()

public:
	TArray<TObjectPtr<verse::entity>> Entities;
};

UCLASS(MinimalAPI)
class UEntityElementsExporterT3D : public UExporter
{
public:
	GENERATED_BODY()

public:
	ENTITYEDITOR_API UEntityElementsExporterT3D(const FObjectInitializer& ObjectInitializer = FObjectInitializer());

	//~ Begin UExporter Interface
	ENTITYEDITOR_API virtual bool ExportText(const FExportObjectInnerContext* Context, UObject* Object, const TCHAR* Type, FOutputDevice& Out, FFeedbackContext* Warn, uint32 PortFlags = 0) override;
	//~ End UExporter Interface
};

struct FEntityElementEditorPasteImporter : public FWorldElementPasteImporter
{
	virtual ~FEntityElementEditorPasteImporter() override;
	virtual void Import(FContext& Context) override;
	virtual TArray<FTypedElementHandle> GetImportedElements() override;
private:
	
	struct FImportedVerseEntity
	{
		int32 Version;
		
		FStringView InnerText;
		
		// This is a UObject that serves as the outer for the entity while it is being imported
		// Once the entity is imported, then it is renamed and reparented onto the paste destination
		// It isn't possible to import directly onto the destination since it we may be effectively duplicating an object
		// that already exists and the duplicated object name will clash - causing importing to fail
		UObject* ImportedEntityFakeParent = nullptr;
		verse::entity* ImportedEntity = nullptr;
	};
	
	// Cached World from the FContext during import.  Needed when building the entities
	UWorld* World = nullptr;

	TArray<FImportedVerseEntity> ImportedEntities;
	
	TMap<FString, verse::entity*> OldPathToNewEntity;
	TMap<FString, FString> OldPathToParentPath;
	
	TArray<FTypedElementHandle> PostProcessedHandles;
};

/**
 * Handles a variety of operations on entities in the world, including movement, copying, deleting, etc.
 */
UCLASS(MinimalAPI)
class UEntityElementWorldInterface : public UObject, public ITypedElementWorldInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual bool IsTemplateElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual ULevel* GetOwnerLevel(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual UWorld* GetOwnerWorld(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual bool GetBounds(const FTypedElementHandle& InElementHandle, FBoxSphereBounds& OutBounds) override;
	ENTITYEDITOR_API virtual bool CanMoveElement(const FTypedElementHandle& InElementHandle, const ETypedElementWorldType InWorldType) override;
	ENTITYEDITOR_API virtual bool CanScaleElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual bool GetWorldTransform(const FTypedElementHandle& InElementHandle, FTransform& OutTransform) override;
	ENTITYEDITOR_API virtual bool SetWorldTransform(const FTypedElementHandle& InElementHandle, const FTransform& InTransform) override;
	ENTITYEDITOR_API virtual bool GetRelativeTransform(const FTypedElementHandle& InElementHandle, FTransform& OutTransform) override;
	ENTITYEDITOR_API virtual bool SetRelativeTransform(const FTypedElementHandle& InElementHandle, const FTransform& InTransform) override;
	ENTITYEDITOR_API virtual bool FindSuitableTransformAtPoint(const FTypedElementHandle& InElementHandle, const FTransform& InPotentialTransform, FTransform& OutSuitableTransform) override;
	ENTITYEDITOR_API virtual bool FindSuitableTransformAlongPath(const FTypedElementHandle& InElementHandle, const FVector& InPathStart, const FVector& InPathEnd, const FCollisionShape& InTestShape, TArrayView<const FTypedElementHandle> InElementsToIgnore, FTransform& OutSuitableTransform) override;
	ENTITYEDITOR_API virtual bool AddIgnoredElementToCollisionQueryParams(const FTypedElementHandle& InElementHandle, FCollisionQueryParams& InOutParams, bool bAlsoIgnoreSubElements = true) override;
	ENTITYEDITOR_API virtual bool GetPrimitiveIdsToIgnore(const FTypedElementHandle& InElementHandle, TSet<FPrimitiveComponentId>& OutPrimitiveIds, bool bAlsoIgnoreSubElements = true) override;
	ENTITYEDITOR_API virtual TArray<FTypedElementHandle> GetSelectionElementsFromSelectionFunction(const FTypedElementHandle& InElementHandle, const FWorldSelectionElementArgs& SelectionArgs, const TFunction<bool(const FTypedElementHandle&, const FWorldSelectionElementArgs&)>& SelectionFunction) override;
	
	ENTITYEDITOR_API virtual bool GetPivotOffset(const FTypedElementHandle& InElementHandle, FVector& OutPivotOffset) override;
	ENTITYEDITOR_API virtual bool SetPivotOffset(const FTypedElementHandle& InElementHandle, const FVector& InPivotOffset) override;
	ENTITYEDITOR_API virtual void NotifyMovementStarted(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual void NotifyMovementOngoing(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual void NotifyMovementEnded(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual bool CanDeleteElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual bool DeleteElements(TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, UTypedElementSelectionSet* InSelectionSet, const FTypedElementDeletionOptions& InDeletionOptions) override;
	ENTITYEDITOR_API virtual bool CanDuplicateElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual void DuplicateElements(TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, const FVector& InLocationOffset, TArray<FTypedElementHandle>& OutNewElements) override;
	ENTITYEDITOR_API virtual bool CanCopyElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual void CopyElements(TArrayView<const FTypedElementHandle> InElementHandles, FOutputDevice& Out) override;
	ENTITYEDITOR_API virtual TSharedPtr<FWorldElementPasteImporter> GetPasteImporter() override;
	ENTITYEDITOR_API virtual bool IsElementInConvexVolume(const FTypedElementHandle& Handle, const FConvexVolume& InVolume, bool bMustEncompassEntireElement = false) override;
	ENTITYEDITOR_API virtual bool IsElementInBox(const FTypedElementHandle& Handle, const FBox& InBox, bool bMustEncompassEntireElement = false) override;
};

/**
 * Handles gizmo movement of verse entities to avoid full reinitialization during a gizmo drag.
 */
class FEntityElementEditorViewportInteractionCustomization : public FTypedElementViewportInteractionCustomization
{
public:
	ENTITYEDITOR_API virtual void GizmoManipulationDeltaUpdate(const TTypedElement<ITypedElementWorldInterface>& InElementWorldHandle,
		const UE::Widget::EWidgetMode InWidgetMode,
		const EAxisList::Type InDragAxis,
		const FInputDeviceState& InInputState,
		const FTransform& InDeltaTransform,
		const FVector& InPivotLocation) override;
	ENTITYEDITOR_API virtual void GizmoManipulationStopped(const TTypedElement<ITypedElementWorldInterface>& InElementWorldHandle,
		const UE::Widget::EWidgetMode InWidgetMode,
		const ETypedElementViewportInteractionGizmoManipulationType InManipulationType) override;
};

/**
 * Allows entity selections to be passed to a details panel.
 */
UCLASS(MinimalAPI)
class UEntityElementDetailsInterface : public UObject, public ITypedElementDetailsInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual bool IsTopLevelElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual TUniquePtr<ITypedElementDetailsObject> GetDetailsObject(const FTypedElementHandle& InElementHandle) override;
};

/**
 * Used by some editor functions to convert entity selections to UObjects. For instance, this allows 
 * UTypedElementSelectionSet::ForEachSelectedObject to work.
 */
UCLASS(MinimalAPI)
class UEntityElementObjectInterface : public UObject, public ITypedElementObjectInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual UObject* GetObject(const FTypedElementHandle& InElementHandle) override;
};

/**
 * Used to allow "browse to asset" and other asset actions to target prefabs.
 */
UCLASS(MinimalAPI)
class UEntityElementAssetDataInterface : public UObject, public ITypedElementAssetDataInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual TArray<FAssetData> GetAllReferencedAssetDatas(const FTypedElementHandle& InElementHandle, const FTypedElementAssetDataReferencedOptions& InOptions) override;
	ENTITYEDITOR_API virtual FAssetData GetAssetData(const FTypedElementHandle& InElementHandle) override;
};

UCLASS(MinimalAPI)
class UEntityTedsTypedElementBridgeInterface : public UObject, public ITedsTypedElementBridgeInterface
{
	GENERATED_BODY()
public:
	virtual FTedsRowHandle GetRowHandle(const FTypedElementHandle& InElementHandle) const override;
};

UCLASS(MinimalAPI)
class UEntityTypedElementEditorVisualizerInterface : public UObject, public ITypedElementEditorVisualizerInterface
{
	GENERATED_BODY()
public:
	virtual bool GetComponentVisualizersToUse(const FTypedElementHandle& InElementHandle, const UTypedElementSelectionSet* SelectionSet, 
		TArray<FComponentVisualizerForSelection>& VisualizersOut) const override;
};

UCLASS(MinimalAPI)
class UEntityComponentElementEditorSelectionInterface : public UObject, public ITypedElementSelectionInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual bool SelectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool DeselectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions) override;
};

/**
 * Allows entity component selections to be passed to a details panel.
 */
UCLASS(MinimalAPI)
class UEntityComponentElementDetailsInterface : public UObject, public ITypedElementDetailsInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual bool IsTopLevelElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual TUniquePtr<ITypedElementDetailsObject> GetDetailsObject(const FTypedElementHandle& InElementHandle) override;
};

/**
 * Used by some editor functions to convert entity selections to UObjects. For instance, this allows 
 * UTypedElementSelectionSet::ForEachSelectedObject to work.
 */
UCLASS(MinimalAPI)
class UEntityComponentElementObjectInterface : public UObject, public ITypedElementObjectInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual UObject* GetObject(const FTypedElementHandle& InElementHandle) override;
};

UCLASS(MinimalAPI)
class UEntityComponentTedsTypedElementBridgeInterface : public UObject, public ITedsTypedElementBridgeInterface
{
	GENERATED_BODY()
public:
	virtual FTedsRowHandle GetRowHandle(const FTypedElementHandle& InElementHandle) const override;
};

UCLASS(MinimalAPI)
class UEntityProxyActorElementDetailsInterface : public UObject, public ITypedElementDetailsInterface
{
	GENERATED_BODY()
public:
	ENTITYEDITOR_API virtual TUniquePtr<ITypedElementDetailsObject> GetDetailsObject(const FTypedElementHandle& InElementHandle) override;
};

UCLASS(MinimalAPI)
class UEntityProxyActorWorldInterface : public UActorElementEditorWorldInterface
{
	GENERATED_BODY()
public:
	ENTITYEDITOR_API virtual bool AddIgnoredElementToCollisionQueryParams(const FTypedElementHandle& InElementHandle,
		FCollisionQueryParams& InOutParams, bool bAlsoIgnoreSubElements = true) override;
	ENTITYEDITOR_API virtual bool GetPrimitiveIdsToIgnore(const FTypedElementHandle& InElementHandle,
		TSet<FPrimitiveComponentId>& OutPrimitiveIds, bool bAlsoIgnoreSubElements = true) override;

	//~ See comment in cpp file
	ENTITYEDITOR_API virtual TArray<FTypedElementHandle> GetSelectionElementsFromSelectionFunction(
		const FTypedElementHandle& Handle,
		const FWorldSelectionElementArgs& SelectionArgs,
		const TFunction<bool(const FTypedElementHandle& /*ElementHandle*/, const FWorldSelectionElementArgs& /*SelectionArgs*/)>& SelectionFunction) override;
};

// This overrides the default UComponentElementEditorSelectionInterface in the editor (see registration in 
//  EntityEditorModule
UCLASS(MinimalAPI)
class USceneGraphComponentTypedElementSelectionInterface : public UComponentElementEditorSelectionInterface
{
	GENERATED_BODY()
public:
	ENTITYEDITOR_API virtual FTypedElementHandle GetSelectionElement(const FTypedElementHandle& InElementHandle,
		const FTypedElementListConstPtr& InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod) override;
};


UCLASS(MinimalAPI)
class UEntityComponentElementWorldInterface : public UObject, public ITypedElementWorldInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual ULevel* GetOwnerLevel(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual UWorld* GetOwnerWorld(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual bool CanMoveElement(const FTypedElementHandle& InElementHandle, const ETypedElementWorldType InWorldType) override;
	ENTITYEDITOR_API virtual bool CanScaleElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual bool GetWorldTransform(const FTypedElementHandle& InElementHandle, FTransform& OutTransform) override;
	ENTITYEDITOR_API virtual bool SetWorldTransform(const FTypedElementHandle& InElementHandle, const FTransform& InTransform) override;
	ENTITYEDITOR_API virtual bool GetRelativeTransform(const FTypedElementHandle& InElementHandle, FTransform& OutTransform) override;
	ENTITYEDITOR_API virtual bool SetRelativeTransform(const FTypedElementHandle& InElementHandle, const FTransform& InTransform) override;
	ENTITYEDITOR_API virtual bool CanDeleteElement(const FTypedElementHandle& InElementHandle) override;
	ENTITYEDITOR_API virtual bool DeleteElements(TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, UTypedElementSelectionSet* InSelectionSet, const FTypedElementDeletionOptions& InDeletionOptions) override;

};

/**
 * Interfaces for removed entity/component ghost display rows. Ghost rows are tracked in TEDS but are not UObject based
 */
UCLASS(MinimalAPI)
class URemovedRowElementObjectInterface : public UObject, public ITypedElementObjectInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual UObject* GetObject(const FTypedElementHandle& InElementHandle) override;
};

UCLASS(MinimalAPI)
class URemovedRowElementSelectionInterface : public UObject, public ITypedElementSelectionInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual bool CanSelectElement(const FTypedElementHandle& InElementHandle, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool SelectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions) override;
	ENTITYEDITOR_API virtual bool IsElementSelected(const FTypedElementHandle& InElementHandle, const FTypedElementListConstPtr& InSelectionSet, const FTypedElementIsSelectedOptions& InSelectionOptions) override;
};

UCLASS(MinimalAPI)
class URemovedRowTedsTypedElementBridgeInterface : public UObject, public ITedsTypedElementBridgeInterface
{
	GENERATED_BODY()

public:
	ENTITYEDITOR_API virtual FTedsRowHandle GetRowHandle(const FTypedElementHandle& InElementHandle) const override;
};
