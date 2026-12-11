// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTypedElementInterfaces.h"

#include "Components/ActorComponent.h"
#include "Components/ComponentInterfaces.h"
#include "ComponentVisualizers/EntityComponentVisualizer.h" // FindEntityComponentBridgeVisualizer
#include "DataStorage/Features.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "Editor/EditorPerProjectUserSettings.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityProxyActor.h"
#include "EntityReferenceCleanup.h"
#include "EntityTypedElementSupport.h"
#include "Editor.h" // GEditor
#include "Editor/UnrealEdEngine.h"
#include "Elements/Actor/ActorElementWorldInterface.h" // FindSuitableTransformAlongPath_WorldSweep
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementPivotOffsetColumns.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Columns/TypedElementTransformColumns.h" // FTypedElementLockTransformTag
#include "Elements/Framework/EngineElementsLibrary.h" // TODO: remove when not using actor proxy
#include "Elements/Framework/TypedElementList.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementQueryStorageInterfaces.h" //TypedElementDataStorage
#include "Elements/Object/ObjectElementEditorSelectionInterface.h"
#include "Engine/Level.h"
#include "HAL/IConsoleManager.h" // FAutoConsoleVariableRef
#include "IForwardsSelectionToTypedElement.h"
#include "LevelEntity.h" // TODO: remove when not using actor proxy
#include "LevelUtils.h"
#include "MeshEntityComponent.h"
#include "Misc/ITransaction.h" // GUndo usage
#include "PhysicsEntityComponent.h"
#include "PrimitiveSceneProxy.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "TransformElements.h"
#include "TransformEntityComponent.h"
#include "UnrealEdGlobals.h" //GUnrealEd
#include "EditorModeManager.h"
#include "EntityNameHelpers.h"
#include "SceneGraphEditorUIUtil.h"
#include "Elements/Actor/ActorElementData.h"
#include "Elements/Actor/ActorElementDetailsInterface.h"
#include "Elements/Component/ComponentElementData.h"
#include "Toolkits/IToolkitHost.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "Misc/TextBuffer.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/UObjectArchetypeHelper.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityTypedElementInterfaces)

namespace EntityInterfacesLocals
{
	// Dummy value indicating that an entity is at the root rather than a child of it. 
	// This just needs to be something that would never be the output of GetPathName(StopOuter), i.e. something with INVALID_OBJECTPATH_CHARACTERS.
	const FString EmptyPathRelativeRoot("#");

	bool bUseProxyActorSelection = true;
	static FAutoConsoleVariableRef CVarUseProxyActorSelection(
		TEXT("TEDS.UI.UseProxyActorSelection"),
		bUseProxyActorSelection,
		TEXT("Use proxy actor selection in addition to TEDS selection."));

	// Given an entity, get the TEv1 handle of the associated proxy actor. This can be removed once the proxy
	// actor is not used by other editor systems.
	FTypedElementHandle GetProxyActorHandle(const verse::entity* Entity)
	{
		if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			return FTypedElementHandle();
		}
		
		// We don't ensure because it is sometimes convenient to call the method to find out if we have a proxy.
		// The calling code can always ensure on the result if it wants to.
		if (!Entity || !Entity->GetWorld())
		{
			return FTypedElementHandle();
		}

		TNotNull<ALevelEntity*> LevelEntity = ALevelEntity::GetLevelEntityActorChecked(Entity);
		AEntityProxyActor* ProxyActor = LevelEntity->GetEntityProxyFromEntity(Entity);

		if (!ProxyActor)
		{
			return FTypedElementHandle();
		}
		return UEngineElementsLibrary::AcquireEditorActorElementHandle(ProxyActor);

	}

	bool IsEntitySelectedInTEDSWithFallback(TNotNull<const verse::entity*> Entity, FTypedElementListConstPtr InSelectionSet, FName SelectionSetName)
	{
		if (UE::Editor::DataStorage::AreEditorDataStorageFeaturesEnabled())
		{
			return UE::SceneGraphEditorUtil::IsEntitySelectedInTEDS(Entity, SelectionSetName);
		}

		// If TEDS wasn't available, see if the entity is selected in the selection set
		FTypedElementHandle EntityHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, false);
		if (EntityHandle && InSelectionSet->Contains(EntityHandle))
		{
			return true;
		}

		if (UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			// If the entity wasn't in the selection set, look for the proxy actor in the selection set.
			const FTypedElementHandle ProxyActorHandle = GetProxyActorHandle(Entity);
			if (ProxyActorHandle && InSelectionSet->Contains(ProxyActorHandle))
			{
				return true;
			}
		}

		return false;
	};

	// Modeled on FActorElementTransactedElement, returned in CreateTransactedElementImpl(), and presumably used for serializing
	// the element for selection undo/redo?
	class FEntityTransactedElement : public ITypedElementTransactedElement
	{
	private:
		virtual TUniquePtr<ITypedElementTransactedElement> CloneImpl() const override
		{
			return MakeUnique<FEntityTransactedElement>(*this);
		}

		virtual FTypedElementHandle GetElementImpl() const override
		{
			const verse::entity* Entity = EntityPtr.Get(/*bEvenIfPendingKill*/true);
			return Entity
				? UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true)
				: FTypedElementHandle();
		}

		virtual void SetElementImpl(const FTypedElementHandle& InElementHandle) override
		{
			EntityPtr = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
		}

		virtual void SerializeImpl(FArchive& InArchive) override
		{
			InArchive << EntityPtr;
		}

		TWeakObjectPtr<verse::entity> EntityPtr;
	};

	
	class FEntityFrameworkObjectDetailsObject : public ITypedElementDetailsObject
	{
	public:
		explicit FEntityFrameworkObjectDetailsObject(UObject* InObject)
			: Object(InObject)
		{
		}

		virtual UObject* GetObject() override
		{
			return Object.Get();
		}

	private:
		TWeakObjectPtr<UObject> Object;
	};

	// Undoes and redoes an entity's pivot offset: it lives in a TEDS column, which transactions do not capture.
	class FEntityPivotOffsetChange final : public FCommandChange
	{
	public:
		FEntityPivotOffsetChange(const verse::entity* InEntity, const FVector& InOldOffset, const FVector& InNewOffset)
			: EntityPtr(InEntity)
			, OldOffset(InOldOffset)
			, NewOffset(InNewOffset)
		{
		}

		virtual void Apply(UObject* Object) override
		{
			SetOffset(Object, NewOffset);
		}

		virtual void Revert(UObject* Object) override
		{
			SetOffset(Object, OldOffset);
		}

		// Lets undo and redo skip the step once the entity is gone, e.g. replaced by a reinstance.
		virtual bool HasExpired(UObject* Object) const override
		{
			return !EntityPtr.IsValid();
		}

		virtual FString ToString() const override
		{
			return TEXT("EntityPivotOffsetChange");
		}

	private:
		// Object is the world interface the change was stored on. No transaction is open during undo and redo, so this records nothing.
		void SetOffset(UObject* Object, const FVector& Offset) const
		{
			CastChecked<UEntityElementWorldInterface>(Object)->SetPivotOffset(UE::EntityTypedElementSupport::AcquireTypedElementHandle(EntityPtr.Get(), /*bAllowCreate*/ true), Offset);
		}

		TWeakObjectPtr<const verse::entity> EntityPtr;
		FVector OldOffset;
		FVector NewOffset;
	};
}//end EntityInterfacesLocals


// Level editor selection:

bool FEntityElementLevelEditorSelectionCustomization::CanSelectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, const FTypedElementSelectionOptions& InSelectionOptions)
{
	using namespace EntityInterfacesLocals;

	// It seems odd that this GEdSelection lock shows up in the various selection customizations rather than at some higher level... We will
	// do the check as well, though.
	if (GEdSelectionLock)
	{
		return false;
	}

	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementSelectionHandle);
	if (!Entity)
	{
		return false;
	}

	const EObjectFlags InvalidSelectableFlags = RF_BeginDestroyed;
	if (Entity->HasAnyFlags(InvalidSelectableFlags) || (!GIsTransacting && (!IsValidChecked(Entity) || Entity->IsUnreachable())))
	{
		UE_LOGF(LogSceneGraph, Warning, "Cannot select entity because it has invalid flags.");
		return false;
	}

	// The actor version of this customization does some checks on the level (again, a bit odd that this happens in the customization
	// instead of somewhere higher up), and we will do the same.
	// TODO: Should we check the world as well?
	ULevel* Level = Entity->GetLevel();
	
	// The selection set reselects an entity's element when reinstancing points it at the new entity, before the new entity is
	// attached to its parent, so GetLevel() cannot reach the root yet. Its outer chain already leads to the level. Rejecting it
	// here would drop it from the selection set while its data storage row keeps the selection column.
	if (!Level && GIsReinstancing)
	{
		Level = Entity->GetTypedOuter<ULevel>();
	}

	if (!Level)
	{
		return false;
	}

	if (Level->HasAnyFlags(InvalidSelectableFlags) || (!GIsTransacting && (!IsValidChecked(Level) || Level->IsUnreachable())))
	{
		UE_LOGF(LogSceneGraph, Warning, "Cannot select entity because the level has invalid flags.");
		return false;
	}

	// Minor note: the template exception for locked levels here is mostly to line up with what actors do, though it
	//  is possible for it to be relevant if you start edit-in-place before locking the level and then lock the level.
	if (!Entity->IsTemplate() && FLevelUtils::IsLevelLocked(Level))
	{
		UE_CLOGF(InSelectionOptions.WarnIfLocked(), LogSceneGraph, Warning, "Cannot select entity because the level is locked.");
		return false;
	}

	// Allow active modes to determine whether the selection is allowed.
	if (const IToolkitHost* ToolkitHostPtr = GetToolkitHost())
	{
		if (!ToolkitHostPtr->GetEditorModeManager().IsSelectionAllowed(InElementSelectionHandle, true))
		{
			return false;
		}
	}
	
	// TODO: There are additional checks that we do for actors that we currently don't do here. Specifically, actors deal with a root 
	// selection parent, which is meant to deal in part with Level instances. There are also checks for grouping. Perhaps we will need
	// to do that for entities too?
	return true;
}

bool FEntityElementLevelEditorSelectionCustomization::CanDeselectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, const FTypedElementSelectionOptions& InSelectionOptions)
{
	if (GEdSelectionLock)
	{
		return false;
	}

	// TODO: Actor version calls into editor mode manager here. Do we need to do a similar thing for entities?

	return true;
}

bool FEntityElementLevelEditorSelectionCustomization::SelectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListRef InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions)
{
	using namespace EntityInterfacesLocals;

	// The actor version of this function does the following: call into mode manager, jump to root selection parent, 
	// adjust for groups, perform the selection through the element, trigger notifications, and notify scene proxies.

	// TODO: Do we need to let mode manager intercept selection, like we do for actors?

	if (!InElementSelectionHandle.SelectElement(InSelectionSet, InSelectionOptions))
	{
		return false;
	}

	// Not sure whether this is needed, but probably a good idea if we're changing selection away from an actor.
	GUnrealEd->PostActorSelectionChanged();

	if (verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementSelectionHandle))
	{
		UE::SceneGraphUtil::UpdateSelectionRenderData(Entity);
	}
	return true;
}

bool FEntityElementLevelEditorSelectionCustomization::DeselectElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListRef InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions)
{
	using namespace EntityInterfacesLocals;

	// The actor version of this function does the same thing as SelectElement except deselects.

	// TODO: Do we need to let mode manager intercept selection, like we do for actors?

	if (!InElementSelectionHandle.DeselectElement(InSelectionSet, InSelectionOptions))
	{
		return false;
	}

	// Not sure whether this is needed, but probably a good idea if we're changing selection away from an actor.
	GUnrealEd->PostActorSelectionChanged();

	if (verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementSelectionHandle))
	{
		UE::SceneGraphUtil::UpdateSelectionRenderData(Entity);
	}

	return true;
}

bool FEntityElementLevelEditorSelectionCustomization::AllowSelectionModifiers(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InSelectionSet)
{
	// We do not yet have a reason to disallow Ctrl or Shift selection modifiers.
	return true;
}

FTypedElementHandle FEntityElementLevelEditorSelectionCustomization::GetSelectionElement(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod)
{
	// Here we can modify the selection in a custom way. In our case, we can go up the hierarchy to try to select a prefab instead.

	using namespace EntityInterfacesLocals;

	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementSelectionHandle);
	if (!Entity)
	{
		// This might be an entity that got deleted and the element hasn't been thrown out yet.
		return FTypedElementHandle();
	}

	UE::SceneGraphEditorUtil::FGetHierarchyEntityToSelectOptions Options;
	Options.EditingScopeRow = UE::Editor::DataStorage::Scope::GetCurrentScope();
	// Needed because when going up the hierarchy to select something implicitly, we might go to something that is not selectable
	//  (e.g. when dealing with a nested prefab in edit-in-place).
	Options.CanImplicitlySelect = [this, &InCurrentSelection](TNotNull<verse::entity*> Prefab) -> bool
	{
		const FTypedElementHandle Handle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Prefab, /*bAllowCreate =*/ true);
		if (!Handle)
		{
			return false;
		}

		const TTypedElement<ITypedElementSelectionInterface> SelectionHandle = InCurrentSelection->GetElement<ITypedElementSelectionInterface>(Handle);
		return SelectionHandle && CanSelectElement(SelectionHandle, FTypedElementSelectionOptions());
	};

	// This goes up the hierarchy to select a parent prefab if needed, then to the nearest ancestor the current editing scope can read
	verse::entity* EntityToSelect = UE::SceneGraphEditorUtil::GetHierarchyEntityToSelect(Entity, Options);

	if (!EntityToSelect)
	{
		// Nothing up the chain may be reachable from the current scope, so leave selection empty
		return FTypedElementHandle();
	}

	// Convert result back to typed element thing so we can pass it to the appropriate interface
	return UE::EntityTypedElementSupport::AcquireTypedElementHandle(EntityToSelect, true);
}
void FEntityElementLevelEditorSelectionCustomization::GetNormalizedElements(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InSelectionSet, const FTypedElementSelectionNormalizationOptions& InNormalizationOptions, FTypedElementListRef OutNormalizedElements)
{
	GetNormalizedElementsImpl(InElementSelectionHandle, InSelectionSet, InNormalizationOptions, OutNormalizedElements);
}

// Static holder of the function so that the prefab editor can reuse it without inheriting from our class
void FEntityElementLevelEditorSelectionCustomization::GetNormalizedElementsImpl(const TTypedElement<ITypedElementSelectionInterface>& InElementSelectionHandle, FTypedElementListConstRef InSelectionSet, const FTypedElementSelectionNormalizationOptions& InNormalizationOptions, FTypedElementListRef OutNormalizedElements)
{
	// This function adjusts selection for certain operations (delete, move, etc). Namely it deals with groups (which we don't
	// currently support for entities) and deals with cases where selection exists at different levels in the same hierarchy.

	// Note: for following attachment (i.e. for normalizing multi-level selections) there are two hierarchies we could follow:
	//  the normal entity parenting hierarchy, or the transform hierarchy (which may be different due to the ability to set the
	//  "origin" of a transform component to a different entity).
	// Properly speaking, we should probably have an enum describing the attachment type to use. This does not currently exist, and
	//  moreover this function is currently called with InNormalizationOptions.FollowAttachment() == true when translating and with 
	//  InNormalizationOptions.FollowAttachment() == false when duplicating, despite the fact that we do indeed want to still 
	//  normalize the selection during duplication. So, to work with the current setup, we will take the FollowAttachment=false
	//  case to mean follow parent attachment rather than transform attachment.

	using namespace EntityInterfacesLocals;

	verse::entity* CurrentEntity = UE::EntityTypedElementSupport::GetEntity(InElementSelectionHandle);
	if (!CurrentEntity)
	{
		// This is probably an entity that got deleted and its handle hasn't yet been thrown out of the selection set
		return;
	}

	auto GetParent = InNormalizationOptions.FollowAttachment() ?
		// If following transform attachment, use the "transform origin" if it exists if able
		[](const verse::entity* Entity) -> verse::entity*
		{
			const TOptional<TInterfaceInstance<verse::origin>> Origin = UE::SceneGraphAPI::GetTransformOrigin(Entity);
			if (Origin.IsSet())
			{
				const UObject* const OptionalObject = Origin.GetValue().GetObject();
				if (const verse::entity_origin* const EntityOrigin = Cast<verse::entity_origin>(OptionalObject))
				{
					return EntityOrigin->GetEntityNative();
				}
				else
				{
					// TODO: actor_origin, socket_origin?
				}
			}

			return Entity->GetParentNative();
		}
		// For regular attachment, just use entity parent.
		: [](const verse::entity* Entity) -> verse::entity*
		{
			return Entity->GetParentNative();
		};

	const int32 SanityCheckLimit = 500;
	for (int32 SanityCheck = 0; ensure(SanityCheck <= SanityCheckLimit); ++SanityCheck)
	{
		// Advance to next entity up the hierarchy
		CurrentEntity = GetParent(CurrentEntity);
		if (!CurrentEntity || CurrentEntity->IsRootEntity())
		{
			// We got to the top of the hierarchy
			break;
		}

		if (IsEntitySelectedInTEDSWithFallback(CurrentEntity, InSelectionSet.ToSharedPtr(), InNormalizationOptions.GetNameForTEDSIntegration()))
		{
			// This is a parent entity that is already selected, so we shouldn't include the child entity that we've been passed
			// in. Return without adding the passed in entity.
			return;
		}
	}

	// If we got here, the entity can be added
	OutNormalizedElements->Add(InElementSelectionHandle);

	// TODO: We don't currently support groups for entities, but maybe will someday?
	//if (InNormalizationOptions.ExpandGroups())...
}



// Element selection interface:

bool UEntityElementEditorSelectionInterface::SelectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions)
{
	using namespace EntityInterfacesLocals;
	using namespace UE::Editor::DataStorage;

	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!InSelectionSet || !Entity)
	{
		return false;
	}

	// Add a selection column in TEDS
	if (const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
	{
		RowHandle Row = Compatibility->FindRowWithCompatibleObject(Entity);
		if (Row != InvalidRowHandle)
		{
			if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				DataStorage->AddColumn(Row, FTypedElementSelectionColumn{ .SelectionSet = InSelectionOptions.GetNameForTEDSIntegration() });
			}
		}
	}

	if (bUseProxyActorSelection && UE::SceneGraph::AreEntityProxyActorsEnabled()) // Default to true for now, driven by CVar
	{
		// Instead of adding the actual verse::entity to InSelectionSet, add its proxy actor for now. Once we make 
		// the widget, outliner, and detail panel not rely on the proxy actors, we'll be able to remove this path.
		const FTypedElementHandle ProxyActorHandle = GetProxyActorHandle(Entity);
		if (!ensureMsgf(ProxyActorHandle, TEXT("We cound not find actor proxy this this entity %s"), *GetNameSafe(Entity)))
		{
			return false;
		}
		return ITypedElementSelectionInterface::SelectElement(ProxyActorHandle, InSelectionSet, InSelectionOptions);
	}
	return ITypedElementSelectionInterface::SelectElement(InElementHandle, InSelectionSet, InSelectionOptions);
}

bool UEntityElementEditorSelectionInterface::DeselectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions)
{
	using namespace EntityInterfacesLocals;
	using namespace UE::Editor::DataStorage;

	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!InSelectionSet || !Entity)
	{
		return false;
	}

	bool bSelectionEdited = false;

	// Remove selection column in TEDS
	if (const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
	{
		RowHandle Row = Compatibility->FindRowWithCompatibleObject(Entity);
		if (Row != InvalidRowHandle)
		{
			if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				if (FTypedElementSelectionColumn* SelectionColumn = DataStorage->GetColumn<FTypedElementSelectionColumn>(Row))
				{
					if (SelectionColumn->SelectionSet == InSelectionOptions.GetNameForTEDSIntegration())
					{
						DataStorage->RemoveColumn<FTypedElementSelectionColumn>(Row);
						bSelectionEdited = true;
					}
				}
			}
		}
	}

	// If bUseProxyActorSelection is or was true, we might have used proxy actor selection, so make sure
	// to clear that as well.
	const FTypedElementHandle ProxyActorHandle = GetProxyActorHandle(Entity);
	// No ensure here because caller might have dealt with the proxy actor itself and it might no longer be available
	if (ProxyActorHandle)
	{
		bSelectionEdited = ITypedElementSelectionInterface::DeselectElement(ProxyActorHandle, InSelectionSet, InSelectionOptions);
	}

	return ITypedElementSelectionInterface::DeselectElement(InElementHandle, InSelectionSet, InSelectionOptions) || bSelectionEdited;
}

bool UEntityElementEditorSelectionInterface::IsElementSelected(const FTypedElementHandle& InElementHandle, const FTypedElementListConstPtr& SelectionSetPtr, const FTypedElementIsSelectedOptions& InSelectionOptions)
{
	using namespace EntityInterfacesLocals;

	// TODO: TEDS doesn't yet track where a selection was made, so we might not be able to use the same approach in asset editors,
	// as the selection storage is shared with the level editor. In the future we will query in a way that checks the selection
	// source as well.
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	return Entity && IsEntitySelectedInTEDSWithFallback(Entity, SelectionSetPtr, InSelectionOptions.GetNameForTEDSIntegration());
}

bool UEntityElementEditorSelectionInterface::ShouldPreventTransactions(const FTypedElementHandle& InElementHandle)
{
	// Same as UActorElementEditorSelectionInterface::ShouldPreventTransactions
	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	return Entity && UObjectElementEditorSelectionInterface::ShouldObjectPreventTransactions(Entity);
}

TUniquePtr<ITypedElementTransactedElement> UEntityElementEditorSelectionInterface::CreateTransactedElementImpl()
{
	return MakeUnique<EntityInterfacesLocals::FEntityTransactedElement>();
}

// Entity exporting to T3D uses an outer "Begin Entity" that wraps inner "Begin Object" subobjects
// The first "Begin Object" is the root entity that is being copied, the outer "Begin Entity" is a placeholder that the 
// EntityElementsExporterT3D and FEntityElementEditorPasteImporter utilities use to be invoked
// The reasoning for this choice is that copy paste of entities at the time of writing is wrapped in an outer EntityProxyActor
// This EntityProxyActor is being removed.
constexpr int32 EntityT3DVersion = 1;

UEntityElementsExporterT3D::UEntityElementsExporterT3D(const FObjectInitializer& ObjectInitializer)
{
	SupportedClass = UEntityElementsCopy::StaticClass();
	bText = true;
	PreferredFormatIndex = 0;
	FormatExtension.Add(TEXT("COPY"));
	FormatDescription.Add(TEXT("Unreal entity text"));
}

bool UEntityElementsExporterT3D::ExportText(const FExportObjectInnerContext* Context, UObject* Object, const TCHAR* Type, FOutputDevice& Out,
	FFeedbackContext* Warn, uint32 PortFlags)
{
	UEntityElementsCopy* EntityElementsCopy = Cast<UEntityElementsCopy>(Object);
	if (!EntityElementsCopy)
	{
		return false;
	}
	
	FString EntityClass;
	
	for (verse::entity* Entity : EntityElementsCopy->Entities)
	{
		Out.Logf(TEXT("%sBegin Entity Version=%d"),
				FCString::Spc(TextIndent), 
				EntityT3DVersion);
		
		Out.Logf(LINE_TERMINATOR);
		
		if (!Entity->HasAnyFlags(RF_TextExportTransient))
		{
			ExportRootScope = Entity;
			UExporter::ExportToOutputDevice(nullptr, Entity, nullptr, Out, Type, TextIndent, PortFlags);
			ExportRootScope = nullptr;
		}
		
		Out.Logf(TEXT("%sEnd Entity\r\n"), FCString::Spc(TextIndent));
	}
	return true;
}

FEntityElementEditorPasteImporter::~FEntityElementEditorPasteImporter()
{
}

namespace EntityElementParseHelpers
{
	//
	// Consumes from stream if it starts with Command and next non-whitespace characters match Expression
	// Returns true if consumed, false if not.
	// If consumed, Stream is advanced to the next position after Expression.
	//
	static bool ConsumeCommandAndExpression(const TCHAR** Stream, const TCHAR* Command, const TCHAR* Expression)
	{
		const TCHAR* Original = *Stream;
		if( FParse::Command( Stream, Command ) && FParse::Command( Stream, Expression ) )
			return true;
		*Stream = Original;
		return false;
	}
	
}

void FEntityElementEditorPasteImporter::Import(FContext& InContext)
{
	World = InContext.World;
	FStringView InText = InContext.Text;
	
	if (!InContext.World || InText.IsEmpty())
	{
		return;
	}
	
	// Parse text of entities
	const TCHAR* TextStart = InText.GetData();
	const TCHAR** CurrentPos = &TextStart;
	const TCHAR* EndPos = InText.GetData() + InText.Len();
	FStringView Line;
	
	FImportedVerseEntity* CurrentRecord = nullptr;

	const TCHAR* StartOfCurrentEntityInner = nullptr;
	const TCHAR* EndOfPreviousLine = *CurrentPos;
	
	FString Parent;
	FString Guid;
	
	// Pasting typically tries to paste entities as siblings of the copied entity. This is what actors do, and it allows
	//  for copying entities that are not a single subtree.
	// However, when we don't find a sibling to paste next to, we use a fallback
	verse::entity* FallbackDestinationEntity = nullptr;
	if (InContext.PasteUnder)
	{
		FTypedElementListConstPtr CurrentSelection = InContext.CurrentSelection;
		if (UTypedElementRegistry* Registry = CurrentSelection ? CurrentSelection->GetRegistry() : UTypedElementRegistry::GetInstance())
		{
			if (TTypedElement<ITypedElementObjectInterface> ObjectInterface = Registry->GetElement<ITypedElementObjectInterface>(InContext.PasteUnder))
			{
				FallbackDestinationEntity = ObjectInterface.GetObjectAs<verse::entity>();
			}
		}
	}
	// Fallback to pasting it into the world
	if (FallbackDestinationEntity == nullptr)
	{
		if (ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(TNotNull<ULevel*>(World->PersistentLevel)))
		{
			FallbackDestinationEntity = LevelEntityActor->GetLevelEntity();
		}
	}
	if (!FallbackDestinationEntity)
	{
		return;
	}

	ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(FallbackDestinationEntity);
	if (!LevelEntityActor)
	{
		return;
	}
	verse::entity* LevelEntity = LevelEntityActor->GetLevelEntity();
	TArray<TNonNullPtr<verse::entity>> Entities;
	LevelEntity->GetEntities(Entities);
	
	// Figure out what context we're pasting in
	UObject* OuterForRestoreParent = LevelEntityActor->GetPackage(); // default to level
	bool bIsInPrefabEditor = InContext.World->WorldType == EWorldType::EditorPreview;
	bool bIsInEditInPlace = false;
	if (bIsInPrefabEditor)
	{
		if (!ensure(!Entities.IsEmpty()))
		{
			return;
		}
		OuterForRestoreParent = Entities[0];
	}
	else
	{
		// See if edit-in-place is active
		FEditorModeTools& EditorModeTools = GLevelEditorModeTools();
		if (UEntityPrefabEditorMode* EditInPlaceMode = Cast<UEntityPrefabEditorMode>(
			EditorModeTools.GetActiveScriptableMode(UEntityPrefabEditorMode::EM_EntityPrefabEditorModeId)))
		{
			verse::entity* EditedPrefab = EditInPlaceMode->GetCurrentArchetype();
			if (ensure(EditedPrefab))
			{
				OuterForRestoreParent = EditedPrefab;
				bIsInEditInPlace = true;
			}
		}
	}

	using namespace EntityElementParseHelpers;
	while (*CurrentPos < EndPos && FParse::Line(CurrentPos, Line))
	{
		const TCHAR* LineStart = Line.GetData();
		const TCHAR** LinePos = &LineStart;
		if (Line.GetData() + Line.Len() <= EndPos)
		{
			// Parsing the inner fields of the entity (ie. between BEGIN Entity and END Entity)
			if (CurrentRecord)
			{
				if (!StartOfCurrentEntityInner)
				{
					StartOfCurrentEntityInner = Line.GetData();
				}
				if (ConsumeCommandAndExpression(LinePos, TEXT("End"), TEXT("Entity")))
				{
					// Handle empty entity case (Begin immediately followed by End) to avoid underflow
					if (EndOfPreviousLine >= StartOfCurrentEntityInner)
					{
						CurrentRecord->InnerText = FStringView(StartOfCurrentEntityInner, uint32(EndOfPreviousLine - StartOfCurrentEntityInner));
					}
					else
					{
						CurrentRecord->InnerText = FStringView();
					}
					
					StartOfCurrentEntityInner = nullptr;
					CurrentRecord = nullptr;
					
				}
			}
			else if (ConsumeCommandAndExpression(LinePos, TEXT("Begin"), TEXT("Entity")))
			{
				CurrentRecord = &(ImportedEntities.AddDefaulted_GetRef());
				int32 Version = -1;
				
				if (FParse::Value(*LinePos, TEXT("Version="), Version))
				{
					CurrentRecord->Version = Version;
				}
				
			}
		}
		
		EndOfPreviousLine = Line.GetData() + Line.Len();
	}
	
	// Handle case where there is a missing/malformed END
	if (CurrentRecord)
	{
		ImportedEntities.Pop();
	}
	
	UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
	TMap<FSoftObjectPath, UObject*> ExportedPathToObjectCreated;

	TMap<UObject*, FObjectInstancingGraph> ShimInstanceGraphs;
	ShimInstanceGraphs.Reserve(ImportedEntities.Num());

	// Step 1: Create the objects from the text representation
	// Not all parameters of FMultiStepsImportObjectParams are used in this process
	for (FImportedVerseEntity& Record : ImportedEntities)
	{
		// Create an object that we will use as a shim
		// The entities are all imported as "subobjects", even the root one
		// This shim becomes the outer for every imported entity
		// Subsequent steps are taken to then rename the tree under this and reparent it to the destination entity
		// Adding RF_Transactional to NewObject makes sure that copied objects also have it  immediately at creation, not just set on them later.
		// This isn't critical for undo (since we transact their parents), but it is needed to capture them properly for other systems (e.g. Concert)
		UEntityElementsCopy* PasteShim = NewObject<UEntityElementsCopy>(GetTransientPackage(), NAME_None, RF_Transactional);
		Record.ImportedEntityFakeParent = PasteShim;
		
		EditorUtilities::FMultiStepsImportObjectParams Params;
		Params.SourceText = Record.InnerText;
		Params.ObjectStruct = PasteShim->GetClass();
		Params.SubobjectRoot = PasteShim;
		Params.SubobjectOuter = PasteShim;
		
		Params.Warn = GWarn;
		Params.ObjectRemapper = &ExportedPathToObjectCreated;
		Params.InInstanceGraph = &ShimInstanceGraphs.Add(PasteShim);
		(void)Params;
		if (!EditorUtilities::ImportCreateObjectsStep(Params))
		{
			continue;
		}

		// Find the entity that was imported with this block by getting the immediate outer objects of the shim
		// Store that in the record for the next step of importing properties
		verse::entity* NewlyCreatedEntity = nullptr;
		ForEachObjectWithOuterBreakable(PasteShim, 
			[&NewlyCreatedEntity](UObject* Object)->bool
				{
					verse::entity* Entity = Cast<verse::entity>(Object);
					if (Entity)
					{
						NewlyCreatedEntity = Entity;
					}
					return true;
				},
			EGetObjectsFlags::None);
		
		Record.ImportedEntity = NewlyCreatedEntity;
	}
	
	// Step 2: Set the parameters for the created objects
	// The two step process ensures that properties that point to other imported objects are remapped correctly
	for (FImportedVerseEntity& Record : ImportedEntities)
	{
		if (!Record.ImportedEntity)
		{
			continue;
		}
		
		UObject* PasteShim = Record.ImportedEntityFakeParent;
		
		// Import the properties for the entity
		
		EditorUtilities::FMultiStepsImportObjectParams Params;
		Params.DestData = static_cast<uint8*>(static_cast<void*>(PasteShim));		
		Params.SourceText = Record.InnerText;
		Params.ObjectStruct = PasteShim->GetClass();
		Params.SubobjectRoot = PasteShim;
		Params.SubobjectOuter = PasteShim;
		Params.Warn = GWarn;
		Params.ObjectRemapper = &ExportedPathToObjectCreated;
		Params.InInstanceGraph = ShimInstanceGraphs.Find(PasteShim);

		if (!EditorUtilities::ImportObjectsPropertiesStep(Params))
		{
			Record.ImportedEntity->EditorDestroy(ReferenceCleanup);
			Record.ImportedEntity = nullptr;
			continue;
		}

		// The import leaves bShouldCallEditChange off, so no object in the tree has been told it was imported.  Objects that
		// derive transient state from imported properties rely on PostEditImport for that (e.g. UVerseAssetPtr dropping the
		// cached asset the import doesn't carry), and it must happen before AddEntity below initializes the components that read it.
		// Pre/PostEditChange are deliberately not called, as the tree isn't in the world yet.
		//
		// The tree is gathered up front rather than visited with ForEachObjectWithOuter, as PostEditImport may create,
		// rename, or destroy objects, which isn't allowed while the object hash is being iterated.  Gathering first also
		// limits the notification to objects the paste actually imported.
		TArray<UObject*> ImportedObjects;
		GetObjectsWithOuter(Record.ImportedEntity, ImportedObjects, EGetObjectsFlags::IncludeNestedObjects, RF_NoFlags, EInternalObjectFlags::Garbage);

		// Subobjects before their outers, root last, matching the order a regular import notifies in:
		TArray<TPair<int32, UObject*>> ImportedObjectsByDepth;
		ImportedObjectsByDepth.Reserve(ImportedObjects.Num());
		for (UObject* ImportedObject : ImportedObjects)
		{
			int32 Depth = 0;
			for (const UObject* Outer = ImportedObject; Outer && Outer != Record.ImportedEntity; Outer = Outer->GetOuter())
			{
				++Depth;
			}
			ImportedObjectsByDepth.Emplace(Depth, ImportedObject);
		}
		ImportedObjectsByDepth.StableSort([](const TPair<int32, UObject*>& A, const TPair<int32, UObject*>& B) { return A.Key > B.Key; });

		for (const TPair<int32, UObject*>& Entry : ImportedObjectsByDepth)
		{
			// An earlier PostEditImport may have destroyed it.
			if (IsValid(Entry.Value))
			{
				Entry.Value->PostEditImport();
			}
		}
		Record.ImportedEntity->PostEditImport();
	}
	
	// Each entity needs a universally unique name within its outer context, to allow multiple users to create
	// entities in parallel without name conflicts. Thus, we rename the whole tree after duplication.
	// This is also the step where the entity is reparented to the destination.  After this step, the PasteShim is no longer useful
	
	// map of duplicate suffix sets to be reused in duplicate name generation
	TMap<const verse::entity*, TMap<FString, TSet<int32>>> LocalDuplicateSuffixesMap;
	
	int32 EntityCount = 0;
	for (FImportedVerseEntity& Record : ImportedEntities)
	{
		if (Record.ImportedEntity)
		{
			if (bIsInPrefabEditor || bIsInEditInPlace)
			{
				Record.ImportedEntity->SetFlags(RF_ArchetypeObject);
			}

			// Get the destination to use
			verse::entity* DestinationEntity = Record.ImportedEntity->GetParentNative();
			if (!IsValid(DestinationEntity))
			{
				// Try the RestoreParent that was saved in the paste buffer
				if (FEntityPasteAccess::GetRestoreParentForPaste(*Record.ImportedEntity) == EntityInterfacesLocals::EmptyPathRelativeRoot)
				{
					DestinationEntity = Cast<verse::entity>(OuterForRestoreParent);
				}
				else
				{
					DestinationEntity = FindObject<verse::entity>(OuterForRestoreParent, FEntityPasteAccess::GetRestoreParentForPaste(*Record.ImportedEntity));
				}
			}
			// Otherwise, use the fallback
			if (!IsValid(DestinationEntity))
			{
				DestinationEntity = FallbackDestinationEntity;
			}

			FText ErrorForLog;
			if (!UE::SceneGraphUtil::CanParent(DestinationEntity, Record.ImportedEntity, &ErrorForLog))
			{
				UE_LOGF(LogSceneGraph, Warning, "Unable to paste entity: %ls", *ErrorForLog.ToString());
				Record.ImportedEntity->EditorDestroy(ReferenceCleanup);
				Record.ImportedEntity = nullptr;
				continue;
			}

			TNotNull<verse::entity*> NotNullEntity(Record.ImportedEntity);
			AEntityProxyActor* NullProxyActor = nullptr;
			FName DuplicateNameOverride = UE::EntityNameHelpers::GetEntityNameWithoutGuid(NotNullEntity->GetFName());
			DuplicateNameOverride = UE::EntityNameHelpers::MakeIncrementedEntityName(DestinationEntity, DuplicateNameOverride.ToString(), &LocalDuplicateSuffixesMap);

			LevelEntityActor->RenameDuplicatedEntityTree(NotNullEntity, NullProxyActor, DestinationEntity, DuplicateNameOverride);
			if (!ensure(UE::SceneGraphAPI::AddEntity(DestinationEntity, NotNullEntity)))
			{
				Record.ImportedEntity->EditorDestroy(ReferenceCleanup);
				Record.ImportedEntity = nullptr;
				continue;
			}
			++EntityCount;

			// Reset the cached path after to prevent accidental reuse.
			FEntityPasteAccess::ResetRestoreParentForPaste(*Record.ImportedEntity);
		}
	}
	
	// Finally get the TypedElement handles for the imported entities
	PostProcessedHandles.Reserve(EntityCount);
	for (FImportedVerseEntity& Record : ImportedEntities)
	{
		if (Record.ImportedEntity)
		{
			FTypedElementHandle EntityHandle  = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Record.ImportedEntity, true);
			PostProcessedHandles.Add(EntityHandle);
		}
	}
}

TArray<FTypedElementHandle> FEntityElementEditorPasteImporter::GetImportedElements()
{
	return PostProcessedHandles;
}


// Element world interface:

bool UEntityElementWorldInterface::IsTemplateElement(const FTypedElementHandle& InElementHandle)
{
	// Same approach as UActorElementWorldInterface
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	return Entity && Entity->IsTemplate();
}

ULevel* UEntityElementWorldInterface::GetOwnerLevel(const FTypedElementHandle& InElementHandle)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	return Entity ? Entity->GetLevel() : nullptr;
}
UWorld* UEntityElementWorldInterface::GetOwnerWorld(const FTypedElementHandle& InElementHandle)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	return Entity ? Entity->GetWorld() : nullptr;
}

// Called when dropping via End button (and likely elsewhere)
bool UEntityElementWorldInterface::GetBounds(const FTypedElementHandle& InElementHandle, FBoxSphereBounds& OutBounds)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity)
	{
		return false;
	}

	UE::SceneGraphUtil::FGetEntityBoundsOptions Options;
	Options.bIncludeTransformComponents = true;

	return UE::SceneGraphUtil::GetEntityBounds(Entity, OutBounds, Options);
}

// Called when determining movable items for gizmo and other movement interactions
bool UEntityElementWorldInterface::CanMoveElement(const FTypedElementHandle& InElementHandle, const ETypedElementWorldType InWorldType)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!ensure(Entity))
	{
		return false;
	}

	if (Entity->IsA<verse::level_entity>())
	{
		return false;
	}

	using namespace UE::Editor::DataStorage;
	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (!Compatibility || !DataStorage) 
	{ 
		// Won't disallow movement
		return true; 
	}

	RowHandle Row = Compatibility->FindRowWithCompatibleObject(Entity);
	bool bIsTransformLocked = (Row != InvalidRowHandle) && DataStorage->HasColumns<FTypedElementLockTransformTag>(Row);

	return !bIsTransformLocked;
}

// Called when determining scalable items for gizmo interactions
bool UEntityElementWorldInterface::CanScaleElement(const FTypedElementHandle& InElementHandle)
{
	// TODO: Actors check CanEditChange(RelativeScale3D) on their root components. We may have something similar for entities.
	return true;
}

// Called when determining gizmo location on selection change
bool UEntityElementWorldInterface::GetWorldTransform(const FTypedElementHandle& InElementHandle, FTransform& OutTransform)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity)
	{
		return false;
	}

	if (verse::transform_component* TransformComp = Entity->GetComponentByType<verse::transform_component>())
	{
		OutTransform = TransformComp->GetGlobalFTransform();
		return true;
	}

	return false;
}

// Called during gizmo transforms and dropping via End button
bool UEntityElementWorldInterface::SetWorldTransform(const FTypedElementHandle& InElementHandle, const FTransform& InTransform)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity)
	{
		return false;
	}

	if (verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>())
	{
		// Only override the elements of the transform that actually changed
		const ETransformElements ChangedElements = GetChangedTransformElements(TransformComponent->GetGlobalFTransform(), InTransform);
		if (ChangedElements != ETransformElements::None)
		{
			UE::SceneGraphAPI::SetGlobalTransformOnComponent(TransformComponent, InTransform, ChangedElements);
		}
		return true;
	}

	return false;
}

bool UEntityElementWorldInterface::GetRelativeTransform(const FTypedElementHandle& InElementHandle, FTransform& OutTransform)
{
	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity)
	{
		return false;
	}

	const verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>();
	if (!TransformComponent)
	{
		return false;
	}
	OutTransform = TransformComponent->GetLocalFTransform();

	FTransform OwnerTransform;
	if (UE::SceneGraphUtil::GetParentTransform(Entity, OwnerTransform))
	{
		OutTransform = OutTransform.GetRelativeTransform(OwnerTransform);
	}

	return true;
}

bool UEntityElementWorldInterface::SetRelativeTransform(const FTypedElementHandle& InElementHandle, const FTransform& InTransform)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity)
	{
		return false;
	}

	verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>();
	if (!TransformComponent)
	{
		return false;
	}

	FTransform ResultTransform = InTransform; // Will be adjusted via Owner transform

	FTransform OwnerTransform;
	if (UE::SceneGraphUtil::GetParentTransform(Entity, OwnerTransform))
	{
		ResultTransform = ResultTransform * OwnerTransform;
	}

	// Only override the elements of the transform that actually changed
	const ETransformElements ChangedElements = GetChangedTransformElements(TransformComponent->GetGlobalFTransform(), ResultTransform);
	if (ChangedElements != ETransformElements::None)
	{
		UE::SceneGraphAPI::SetGlobalTransformOnComponent(TransformComponent, ResultTransform, ChangedElements);
	}
	return true;
}

bool UEntityElementWorldInterface::FindSuitableTransformAtPoint(const FTypedElementHandle& InElementHandle, const FTransform& InPotentialTransform, FTransform& OutSuitableTransform)
{
	// TODO: Not implemented
	return false;
}

// Called when dropping via End button
bool UEntityElementWorldInterface::FindSuitableTransformAlongPath(const FTypedElementHandle& InElementHandle, 
	const FVector& InPathStart, const FVector& InPathEnd, const FCollisionShape& InTestShape, 
	TArrayView<const FTypedElementHandle> InElementsToIgnore, FTransform& OutSuitableTransform)
{
	using namespace EntityInterfacesLocals;

	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity)
	{
		return false;
	}

	UWorld* World = Entity->GetWorld();
	if (!World)
	{
		return false;
	}

	FCollisionQueryParams CollisionParams;
	AddIgnoredElementToCollisionQueryParams(InElementHandle, CollisionParams, /*bAlsoIgnoreSubElements =*/ true);

	// TODO: This helper isn't really actor-specific, so it shouldn't live in UActorElementWorldInterface
	return UActorElementWorldInterface::FindSuitableTransformAlongPath_WorldSweep(
		World, InPathStart, InPathEnd, InTestShape, InElementsToIgnore, CollisionParams, OutSuitableTransform);
}

bool UEntityElementWorldInterface::AddIgnoredElementToCollisionQueryParams(const FTypedElementHandle& InElementHandle, 
	FCollisionQueryParams& InOutParams, bool bAlsoIgnoreSubElements)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity)
	{
		return false;
	}

	bool bModifiedOutput = false;

	if (bAlsoIgnoreSubElements)
	{
		UE::SceneGraphUtil::ForEachComponentInSubtreeOfType<verse::physics_component>(Entity, 
			[&InOutParams, &bModifiedOutput](TNotNull<const verse::physics_component*> Component)
		{
			InOutParams.AddIgnoredSourceObject(static_cast<const verse::physics_component*>(Component));
			bModifiedOutput = true;
			return true;
		});

		UE::SceneGraphUtil::ForEachComponentInSubtreeOfType<verse::mesh_component>(Entity,
			[&InOutParams, &bModifiedOutput](TNotNull<const verse::mesh_component*> Component)
			{
				InOutParams.AddIgnoredSourceObject(static_cast<const verse::mesh_component*>(Component));
				bModifiedOutput = true;
				return true;
			});
	}
	else
	{
		if (verse::physics_component* PhysicsComponent = Entity->GetComponentByType<verse::physics_component>())
		{
			InOutParams.AddIgnoredSourceObject(PhysicsComponent);
			bModifiedOutput = true;
		}
		if (verse::mesh_component* MeshComponent = Entity->GetComponentByType<verse::mesh_component>())
		{
			InOutParams.AddIgnoredSourceObject(MeshComponent);
			bModifiedOutput = true;
		}
	}

	return bModifiedOutput;
}

bool UEntityElementWorldInterface::GetPrimitiveIdsToIgnore(const FTypedElementHandle& InElementHandle, TSet<FPrimitiveComponentId>& OutPrimitiveIds, bool bAlsoIgnoreSubElements)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity)
	{
		return false;
	}

	bool bModifiedOutput = false;

	auto AddPrimitiveIdsToIgnore = [&OutPrimitiveIds, &bModifiedOutput](verse::mesh_component& MeshComponent)
	{
		TComponentInterfaceProvider<IPrimitiveComponent>::Provides(&MeshComponent, [&OutPrimitiveIds, &bModifiedOutput](IPrimitiveComponent* Primitive)
		{
			if (FPrimitiveSceneProxy* Proxy = Primitive->GetSceneProxy())
			{
				OutPrimitiveIds.Add(Proxy->GetPrimitiveComponentId());
				bModifiedOutput = true;
			}
			return EIteration::Continue;
		});
	};

	if (bAlsoIgnoreSubElements)
	{
		UE::SceneGraphUtil::ForEachComponentInSubtreeOfType<verse::mesh_component>(Entity,
			[&AddPrimitiveIdsToIgnore](TNotNull<verse::mesh_component*> Component)
		{
			AddPrimitiveIdsToIgnore(*Component);
			return true; // continue iterating
		});
	}
	else
	{
		if (verse::mesh_component* MeshComponent = Entity->GetComponentByType<verse::mesh_component>())
		{
			AddPrimitiveIdsToIgnore(*MeshComponent);
		}
	}

	return bModifiedOutput;
}

TArray<FTypedElementHandle> UEntityElementWorldInterface::GetSelectionElementsFromSelectionFunction(const FTypedElementHandle& InElementHandle, const FWorldSelectionElementArgs& SelectionArgs, const TFunction<bool(const FTypedElementHandle&, const FWorldSelectionElementArgs&)>& SelectionFunction)
{
	// TODO: Here we would impose filtering based on entities being hidden in the world, I think.
	return ITypedElementWorldInterface::GetSelectionElementsFromSelectionFunction(InElementHandle, SelectionArgs, SelectionFunction);
}

bool UEntityElementWorldInterface::GetPivotOffset(const FTypedElementHandle& InElementHandle, FVector& OutPivotOffset)
{
	using namespace UE::Editor::DataStorage;

	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (!Compatibility || !DataStorage) { return false; }
	
	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity) { return false; }
	
	RowHandle Row = Compatibility->FindRowWithCompatibleObject(Entity);

	const FTypedElementPivotOffset* PivotOffsetColumn = DataStorage->GetColumn<FTypedElementPivotOffset>(Row);
	if (!PivotOffsetColumn) { return false; }

	OutPivotOffset = PivotOffsetColumn->Offset;
	return true;
}

bool UEntityElementWorldInterface::SetPivotOffset(const FTypedElementHandle& InElementHandle, const FVector& InPivotOffset)
{
	using namespace UE::Editor::DataStorage;

	const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	if (!Compatibility || !DataStorage) { return false; }
	
	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	if (!Entity) { return false; }

	UE::Editor::DataStorage::RowHandle Row = Compatibility->FindRowWithCompatibleObject(Entity);

	FVector OldOffset = FVector::ZeroVector;
	GetPivotOffset(InElementHandle, OldOffset);
	if (OldOffset == InPivotOffset) { return true; }

	DataStorage->AddColumn(Row, FTypedElementPivotOffset{ .Offset = InPivotOffset });

	// Stored on this object, not on the entity: once an object has a custom change, the transaction no longer snapshots it on Modify().
	if (GUndo)
	{
		GUndo->StoreUndo(this, MakeUnique<EntityInterfacesLocals::FEntityPivotOffsetChange>(Entity, OldOffset, InPivotOffset));
	}
	return true;
}

void UEntityElementWorldInterface::NotifyMovementStarted(const FTypedElementHandle& InElementHandle)
{
	// We'll trigger the same editor notification that actors do, since it seems to be for any UObject...
	if (verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle))
	{
		GEditor->BroadcastBeginObjectMovement(*Entity);
	}
}

void UEntityElementWorldInterface::NotifyMovementOngoing(const FTypedElementHandle& InElementHandle)
{
	// TODO: Here, actors call PostEditMove, which triggers construction scripts and issues various notifications,
	// but that is an actor, not UObject function...
}

void UEntityElementWorldInterface::NotifyMovementEnded(const FTypedElementHandle& InElementHandle)
{
	if (verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle))
	{
		GEditor->BroadcastEndObjectMovement(*Entity);
	}

	// TODO: Actors do more here, including PostEditMove and marking the package as dirty.
}

void FEntityElementEditorViewportInteractionCustomization::GizmoManipulationDeltaUpdate(const TTypedElement<ITypedElementWorldInterface>& InElementWorldHandle,
	const UE::Widget::EWidgetMode InWidgetMode,
	const EAxisList::Type InDragAxis,
	const FInputDeviceState& InInputState,
	const FTransform& InDeltaTransform,
	const FVector& InPivotLocation)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementWorldHandle);
	verse::transform_component* TransformComponent = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
	if (!TransformComponent)
	{
		FTypedElementViewportInteractionCustomization::GizmoManipulationDeltaUpdate(InElementWorldHandle, InWidgetMode, InDragAxis, InInputState, InDeltaTransform, InPivotLocation);
		return;
	}

	if (GUndo && !GUndo->ContainsObject(TransformComponent))
	{
		// It's tempting to do this in GizmoManipulationStarted with a bAlwaysMarkModified=false, but that currently
		//  happens to not always be called inside a transaction in the legacy gizmo case.
		TransformComponent->Modify();
	}

	const FTransform StartTransform = TransformComponent->GetGlobalFTransform();
	const FTransform ElementWorldTransform = ApplyGizmoDeltaTransform(StartTransform, InDeltaTransform, InPivotLocation);

	// Only override the elements of the transform that actually changed
	const ETransformElements ChangedElements = GetChangedTransformElements(StartTransform, ElementWorldTransform);
	if (ChangedElements != ETransformElements::None)
	{
		// Avoid reinitialization, which will happen in GizmoManipulationStopped via NotifyTransformEditComplete
		constexpr bool bInteractive = true;

		UE::SceneGraphAPI::SetGlobalTransformOnComponent(TransformComponent, ElementWorldTransform, ChangedElements, bInteractive);
	}

	InElementWorldHandle.NotifyMovementOngoing();
}

void FEntityElementEditorViewportInteractionCustomization::GizmoManipulationStopped(const TTypedElement<ITypedElementWorldInterface>& InElementWorldHandle,
	const UE::Widget::EWidgetMode InWidgetMode,
	const ETypedElementViewportInteractionGizmoManipulationType InManipulationType)
{
	FTypedElementViewportInteractionCustomization::GizmoManipulationStopped(InElementWorldHandle, InWidgetMode, InManipulationType);

	if (InManipulationType != ETypedElementViewportInteractionGizmoManipulationType::Drag)
	{
		// Don't need to issue the notification if we clicked the gizmo without actually dragging it
		return;
	}

	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementWorldHandle);
	verse::transform_component* TransformComponent = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
	if (TransformComponent)
	{
		UE::SceneGraphAPI::NotifyTransformEditComplete(TransformComponent);
	}
}

bool UEntityElementWorldInterface::CanDeleteElement(const FTypedElementHandle& InElementHandle)
{
	// TODO: Actors call GUnrealEd->CanDeleteActor(Actor) here, or allow it if they are marked as "editor preview actor"
	// A class default object is a prefab's root, in a world only while the prefab is being edited. It goes away with the asset.
	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	return Entity && !Entity->IsA<verse::level_entity>() && !Entity->HasAnyFlags(RF_ClassDefaultObject);
}

bool UEntityElementWorldInterface::DeleteElements(TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, UTypedElementSelectionSet* InSelectionSet, const FTypedElementDeletionOptions& InDeletionOptions)
{
	if (!ensureMsgf(InWorld, TEXT("We expect to have a world when deleting elements")))
	{
		return false;
	}

	TArray<TNotNull<verse::entity*>> Entities;
	for (const FTypedElementHandle& Handle : InElementHandles)
	{
		verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(Handle);
		// Delete commands are enabled when any selected element can be deleted, so the ones that can't still get here.
		if (!ensureMsgf(Entity, TEXT("We don't expect to be dealing with an element that isn't representing an entity, "
			"or trying to delete an already-deleted entity.")) || !CanDeleteElement(Handle))
		{
			continue;
		}
		Entities.Add(Entity);
	}

	if (Entities.IsEmpty())
	{
		return false;
	}

	UE::SceneGraphEditorUtil::FDeleteEntitiesActionOptions Options;
	Options.SelectionSetToRemoveFrom = InSelectionSet;
	Options.bWarnAboutReferences = InDeletionOptions.WarnAboutReferences();
	// A selected child whose ancestor is also selected would otherwise be destroyed twice.
	Options.bNormalizeSelection = true;
	return UE::SceneGraphEditorUtil::DeleteEntities_UIAction(Entities, Options);
}

bool UEntityElementWorldInterface::CanDuplicateElement(const FTypedElementHandle& InElementHandle)
{
	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	// Duplication goes through CopyElements, so it is subject to the same export rules as copying.
	return Entity && !Entity->IsA<verse::level_entity>() && UE::SceneGraphUtil::CanExportEntity(Entity);
}

void UEntityElementWorldInterface::DuplicateElements(TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, const FVector& InLocationOffset, TArray<FTypedElementHandle>& OutNewElements)
{
	UTextBuffer* TextBuffer = NewObject<UTextBuffer>();
	
	CopyElements(InElementHandles, *TextBuffer);
	
	TSharedPtr<FWorldElementPasteImporter> Importer = GetPasteImporter();
	
	FWorldElementPasteImporter::FContext Context;
	Context.World = InWorld;
	Context.Text = FStringView(TextBuffer->GetText());
	Importer->Import(Context);
	OutNewElements = Importer->GetImportedElements();
}

bool UEntityElementWorldInterface::CanCopyElement(const FTypedElementHandle& InElementHandle)
{
	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);
	return Entity && !Entity->IsA<verse::level_entity>() && UE::SceneGraphUtil::CanExportEntity(Entity);
}

void UEntityElementWorldInterface::CopyElements(TArrayView<const FTypedElementHandle> InElementHandles, FOutputDevice& Out)
{
	UEntityElementsCopy* EntityElementsCopy = NewObject<UEntityElementsCopy>();
	
	TArray<TObjectPtr<verse::entity>> OriginalEntities;
	for (const FTypedElementHandle& Handle : InElementHandles)
	{
		if (verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(Handle))
		{
			OriginalEntities.Add(Entity);
		}
	}
	
	EntityElementsCopy->Entities.Reserve(OriginalEntities.Num());
	
	for (verse::entity* Entity : OriginalEntities)
	{
		// Embedding a copy of the entity into the proxy, so that the copy actor operation copies it along.
		UObject* Parent = Entity->GetParentNative();
		if (!Parent)
		{
			continue;
		}
		
		// NOTE:
		// This comes from the original mechanism used in the AEntityProxyActor - it was required that the entity being copied was
		// outered to the actor in order for it to be exported to text.  The duplicated entity is tossed after copy/duplication.
		// The reason that this was retained in the Entity copy elements was that the subsequent modification of the entity
		// to set all object properties as overridden would not be appropriate to do on the original entity.
		// It isn't clear if this is the best approach to take to copy/pasting referenced subobjects in the long run but
		// was retained at the time of this refactor to avoid introducing additional unknowns and to keep the same behaviour.
		verse::entity* DuplicatedEntity = static_cast<verse::entity*>(StaticDuplicateObject(Entity, GetTransientPackage(), NAME_None, 
			// This duplicated entity will be thrown away at the end of this function, and the output text theoretically
			//   shouldn't depend on them. In fact, if we include RF_Public, we'll hit an ensure in the constructor in
			//   the prefab editor unless we also include RF_ArchetypeObject, which we would need to strip below to handle
			//   overrides.
			RF_NoFlags));
		EntityElementsCopy->Entities.Add(DuplicatedEntity);
		
		// We shouldn't need these clears as long as we used RF_NoFlags when duplicating, but we'll keep this in case
		//  someone changes the above.
		DuplicatedEntity->ClearFlags(RF_ArchetypeObject);
		ForEachObjectWithOuter(DuplicatedEntity, [](UObject* SubObject)
		{
			SubObject->ClearFlags(RF_ArchetypeObject);
		});

		// Store the parent if we have one so we can paste next to it.
		FEntityPasteAccess::ResetRestoreParentForPaste(*DuplicatedEntity);
		verse::entity* ParentEntity = Entity->GetParentNative();
		if (ParentEntity)
		{
			// An entity that is a template indicates that we are copying an entity from the PrefabEditor
			//  or during edit-in-place. In that case, we want to fetch only the path relative to the root
			//  prefab, so we can apply that relative path in the target.
			// Otherwise, (i.e., LevelEditor) we fetch the path relative to the package.
			const UObject* RootForRelativePath = Entity->GetPackage();
			if (Entity->IsTemplate())
			{
				// At the time of writing this code, both edit-in-place and prefab editor use a CDO (in the case of edit-in-place,
				//  we might actually have a nested CDO situation after a step-in). We go up until we find the CDO. Once that is
				//  changed, we will need some other marker (likely stored in TEDS) to tell us what the root edited item is.
				verse::entity* CurrentParent = ParentEntity;
				verse::entity* NextParent = CurrentParent->GetParentNative();
				const int32 SanityCheckLimit = 10000;
				int32 Count = 0;
				while (ensure(NextParent)
					&& !CurrentParent->HasAnyFlags(RF_ClassDefaultObject)
					&& !NextParent->IsRootEntity()
					&& ensure(Count++ < SanityCheckLimit))
				{
					CurrentParent = NextParent;
					NextParent = CurrentParent->GetParentNative();
				}

				RootForRelativePath = CurrentParent;
			}

			if (ParentEntity == RootForRelativePath)
			{
				FEntityPasteAccess::SetRestoreParentForPaste(*DuplicatedEntity, EntityInterfacesLocals::EmptyPathRelativeRoot);
			}
			else
			{
				FEntityPasteAccess::SetRestoreParentForPaste(*DuplicatedEntity, ParentEntity->GetPathName(RootForRelativePath));
			}
		}

		if (FOverridableSerializationLogic::HasCapabilities(FOverridableSerializationLogic::ECapabilities::T3DSerialization))
		{
			UObject* Archetype = Entity->GetArchetype();
			// Temporary fake the archetype of this object, so we output only the overridden values
			FEditorCacheArchetypeManager::Get().CacheArchetype(DuplicatedEntity, Archetype);

			// If the archetype is not a CDO, it is not possible to keep the inheritance chain then just make as if everything was done from scratch for now.
			// @TODO We should go up the Archetype hierarchy until we hit the CDO and cumulate all the overrides.
			if (!Archetype->HasAnyFlags(RF_ClassDefaultObject))
			{
				FOverridableManager::Get().OverrideAllObjectProperties(DuplicatedEntity);
			}
		}
		else
		{
			// Make sure everything is overridden for now so that it will be restored completely
			// PS This is not working until we get the T3D protocol supporting the overridable serialization
			// Instead we will rely temporary on delta serialization and upon loading we will mark the entire object as overridden
			FOverridableManager::Get().OverrideAllObjectProperties(DuplicatedEntity);
		}
	}
	
	constexpr int32 Indent = 3;
	UExporter::ExportToOutputDevice(nullptr, EntityElementsCopy, nullptr, Out, TEXT("copy"), Indent, PPF_DeepCompareInstances | PPF_ExportsNotFullyQualified);

	for (verse::entity* DuplicatedEntity : EntityElementsCopy->Entities)
	{
		DuplicatedEntity->MarkAsGarbage();
	}

}

TSharedPtr<FWorldElementPasteImporter> UEntityElementWorldInterface::GetPasteImporter()
{
	return MakeShared<FEntityElementEditorPasteImporter>();
}

bool UEntityElementWorldInterface::IsElementInConvexVolume(const FTypedElementHandle& InHandle, const FConvexVolume& InVolume, bool bMustEncompassEntireElement)
{
	// TODO: Once components have some kind of interface to query this information (similar to verse::bounded for bounds),
	//  we would use that here. For now, we fall back to the base implementation, which queries against the bounding box.
	return ITypedElementWorldInterface::IsElementInConvexVolume(InHandle, InVolume, bMustEncompassEntireElement);
}

bool UEntityElementWorldInterface::IsElementInBox(const FTypedElementHandle& InHandle, const FBox& InBox, bool bMustEncompassEntireElement)
{
	// TODO: Once components have some kind of interface to query this information (similar to verse::bounded for bounds),
	//  we would use that here. For now, we fall back to the base implementation, which queries against the bounding box.
	return ITypedElementWorldInterface::IsElementInBox(InHandle, InBox, bMustEncompassEntireElement);
}

bool UEntityElementDetailsInterface::IsTopLevelElement(const FTypedElementHandle& InElementHandle)
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);

	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		return Entity && Entity->GetWorld() && Entity->GetParentNative() && Entity->GetParentNative()->IsRootEntity();
	}
	else
	{
		return Entity != nullptr;
	}
}

TUniquePtr<ITypedElementDetailsObject> UEntityElementDetailsInterface::GetDetailsObject(const FTypedElementHandle& InElementHandle)
{
	return MakeUnique<EntityInterfacesLocals::FEntityFrameworkObjectDetailsObject>(UE::EntityTypedElementSupport::GetEntity(InElementHandle));
}


// UObject getter interface

UObject* UEntityElementObjectInterface::GetObject(const FTypedElementHandle& InElementHandle)
{
	return UE::EntityTypedElementSupport::GetEntity(InElementHandle);
}

TArray<FAssetData> UEntityElementAssetDataInterface::GetAllReferencedAssetDatas(const FTypedElementHandle& InElementHandle, const FTypedElementAssetDataReferencedOptions& InOptions)
{
	TArray<FAssetData> AssetDatas;
	if (FAssetData PrefabAssetData = GetAssetData(InElementHandle); PrefabAssetData.IsValid())
	{
		AssetDatas.Emplace(MoveTemp(PrefabAssetData));
	}
	return AssetDatas;
}

FAssetData UEntityElementAssetDataInterface::GetAssetData(const FTypedElementHandle& InElementHandle)
{
	if (verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle))
	{
		// Search nested so a nested prefab resolves to its own asset, not the outer prefab.
		if (UEntityPrefab* Prefab = UE::SceneGraphUtil::GetPrefab(Entity, /*bSearchNested=*/true))
		{
			return FAssetData(Prefab, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering);
		}
	}
	return FAssetData();
}

FTedsRowHandle UEntityTedsTypedElementBridgeInterface::GetRowHandle(const FTypedElementHandle& InElementHandle) const
{
	const verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);

	using namespace UE::Editor::DataStorage;
	ICompatibilityProvider* CompatibilityProvider = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	RowHandle Handle = CompatibilityProvider->FindRowWithCompatibleObject(Entity);
	
	return FTedsRowHandle(Handle);
}

UObject* URemovedRowElementObjectInterface::GetObject(const FTypedElementHandle&)
{
	// Ghost rows have no live UObject backing
	return nullptr;
}

bool URemovedRowElementSelectionInterface::CanSelectElement(const FTypedElementHandle& InElementHandle, const FTypedElementSelectionOptions&)
{
	// Removed entity/component ghost rows are currently used to display data in a read-only state
	return false;
}

bool URemovedRowElementSelectionInterface::SelectElement(const FTypedElementHandle&, const FTypedElementListPtr&, const FTypedElementSelectionOptions&)
{
	return false;
}

bool URemovedRowElementSelectionInterface::IsElementSelected(const FTypedElementHandle&, const FTypedElementListConstPtr&, const FTypedElementIsSelectedOptions&)
{
	return false;
}

FTedsRowHandle URemovedRowTedsTypedElementBridgeInterface::GetRowHandle(const FTypedElementHandle& InElementHandle) const
{
	return FTedsRowHandle(UE::EntityTypedElementSupport::GetRemovedRow(InElementHandle));
}

bool UEntityTypedElementEditorVisualizerInterface::GetComponentVisualizersToUse(const FTypedElementHandle& InElementHandle, 
	const UTypedElementSelectionSet* SelectionSet, 
	TArray<ITypedElementEditorVisualizerInterface::FComponentVisualizerForSelection>& VisualizersOut) const
{
	verse::entity* Entity = UE::EntityTypedElementSupport::GetEntity(InElementHandle);

	if (!ensure(Entity))
	{
		return false;
	}

	// TODO: There are several routes we could go with regarding when to visualize what. For instance,
	//  do we visualize all component on the entity, or require the component to be individually selected
	//  in the subobject outliner? Do we include child entities or exclude them, or do we include them
	//  only when the target is a prefab?
	// The below follows what we've done so far with actor proxy-forwarded visualizers, where all the
	//  bridge components of that one entity are considered indirectly selected (i.e. the visualizers
	//  are queried for ShouldShowForSelectedSubcomponents). We may change this, but it might not
	//  matter in the long run, where visualization should be done through a different system, not
	//  via actor component visualizers.

	int32 OriginalNumVisualizers = VisualizersOut.Num();

	FForEachEntityComponentHelper::ForEachComponent(Entity,
		[&VisualizersOut](TNotNull<verse::component*> Component)
	{
		if (!ensure(Component->GetClass()))
		{
			return true; // continue iterating
		}

		TOptional<TPair<TSharedPtr<FComponentVisualizer>, const UActorComponent*>> VisualizerData = UE::SceneGraphEditorUtil::FindBridgeVisualizer(
			Component->GetClass()->GetFName(), Component);
		if (VisualizerData && VisualizerData->Key && VisualizerData->Value)
		{
			FComponentVisualizerForSelection& VisForSelection = VisualizersOut.Emplace_GetRef(
				FCachedComponentVisualizer({ const_cast<UActorComponent*>(VisualizerData->Value), VisualizerData->Key }));
			
			// The below matches what is done in UUnrealEdEngine::OnEditorElementSelectionChanged::GetVisualizersForSelection,
			//  except that we omit the check for bIsSelectedComponent because only the root proxy component (which doesn't
			//  correspond to any entity component) is currently ever directly selected for proxy actors.
			VisForSelection.IsEnabledDelegate.Emplace([
				WeakViz = TWeakPtr<FComponentVisualizer>(VisualizerData->Key), 
				CompPath = FComponentPropertyPath(VisualizerData->Value)]()
			{
				if (GetDefault<UEditorPerProjectUserSettings>()->bShowSelectionSubcomponents == false)
				{
					return false;
				}

				bool bShouldShowWithSelection = true;
				if (TSharedPtr<FComponentVisualizer> PinnedViz = WeakViz.Pin())
				{
					bShouldShowWithSelection = PinnedViz->ShouldShowForSelectedSubcomponents(CompPath.GetComponent());
				}
				return bShouldShowWithSelection;
			});
		}
		return true; // continue iterating
	});//end for each component
	
	return OriginalNumVisualizers != VisualizersOut.Num();
}

bool UEntityComponentElementDetailsInterface::IsTopLevelElement(const FTypedElementHandle& InElementHandle)
{
	return false;
}

TUniquePtr<ITypedElementDetailsObject> UEntityComponentElementDetailsInterface::GetDetailsObject(const FTypedElementHandle& InElementHandle)
{
	return MakeUnique<EntityInterfacesLocals::FEntityFrameworkObjectDetailsObject>(UE::EntityTypedElementSupport::GetComponent(InElementHandle));
}

UObject* UEntityComponentElementObjectInterface::GetObject(const FTypedElementHandle& InElementHandle)
{
	return UE::EntityTypedElementSupport::GetComponent(InElementHandle);
}

FTedsRowHandle UEntityComponentTedsTypedElementBridgeInterface::GetRowHandle(const FTypedElementHandle& InElementHandle) const
{
	const verse::component* Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);

	using namespace UE::Editor::DataStorage;
	ICompatibilityProvider* CompatibilityProvider = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	RowHandle Handle = CompatibilityProvider->FindRowWithCompatibleObject(Component);
	
	return FTedsRowHandle(Handle);
}

TUniquePtr<ITypedElementDetailsObject> UEntityProxyActorElementDetailsInterface::GetDetailsObject(const FTypedElementHandle& InElementHandle)
{
	// TODO: Could we make this interface an extensible factory?
	// What I mean here - we could register a TEDS query with a method of creating ITypedElementDetailsObject
	// We can then convert the handle to a RowHandle and build the appropriate object - finding first or best match
	if (AActor* Actor = ActorElementDataUtil::GetActorFromHandle(InElementHandle))
	{
		if (AEntityProxyActor* ProxyActor = Cast<AEntityProxyActor>(Actor))
		{
			verse::entity* Entity = ProxyActor->GetEntity();
			if (Entity)
			{
				return MakeUnique<EntityInterfacesLocals::FEntityFrameworkObjectDetailsObject>(Entity);
			}
			return nullptr;
		}
		return MakeUnique<EntityInterfacesLocals::FEntityFrameworkObjectDetailsObject>(Actor);
	}
	return nullptr;
}

bool UEntityProxyActorWorldInterface::AddIgnoredElementToCollisionQueryParams(const FTypedElementHandle& InElementHandle,
	FCollisionQueryParams& InOutParams, bool bAlsoIgnoreSubElements)
{
	if (UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance())
	{
		if (AEntityProxyActor* Actor = Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(InElementHandle)))
		{
			if (verse::entity* Entity = Actor->GetEntity())
			{
				if (FTypedElementHandle EntityElement = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true))
				{
					if (TTypedElement<ITypedElementWorldInterface> WorldEntityElement = Registry->GetElement<ITypedElementWorldInterface>(EntityElement))
					{
						return WorldEntityElement.AddIgnoredElementToCollisionQueryParams(InOutParams, bAlsoIgnoreSubElements);
					}
				}
			}
		}
	}
	return Super::AddIgnoredElementToCollisionQueryParams(InElementHandle, InOutParams, bAlsoIgnoreSubElements);
}

bool UEntityProxyActorWorldInterface::GetPrimitiveIdsToIgnore(const FTypedElementHandle& InElementHandle,
	TSet<FPrimitiveComponentId>& OutPrimitiveIds, bool bAlsoIgnoreSubElements)
{
	if (UTypedElementRegistry* Registry = UTypedElementRegistry::GetInstance())
	{
		if (AEntityProxyActor* Actor = Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(InElementHandle)))
		{
			if (verse::entity* Entity = Actor->GetEntity())
			{
				if (FTypedElementHandle EntityElement = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true))
				{
					if (TTypedElement<ITypedElementWorldInterface> WorldEntityElement = Registry->GetElement<ITypedElementWorldInterface>(EntityElement))
					{
						return WorldEntityElement.GetPrimitiveIdsToIgnore(OutPrimitiveIds, bAlsoIgnoreSubElements);
					}
				}
			}
		}
	}
	return Super::GetPrimitiveIdsToIgnore(InElementHandle, OutPrimitiveIds, bAlsoIgnoreSubElements);
}

TArray<FTypedElementHandle> UEntityProxyActorWorldInterface::GetSelectionElementsFromSelectionFunction(
	const FTypedElementHandle& InElementHandle, const FWorldSelectionElementArgs& InSelectionArgs,
	const TFunction<bool(const FTypedElementHandle&, const FWorldSelectionElementArgs&)>& SelectionFunction)
{
	// Certain selection operations (box and frustum selection with bTransparentBoxSelection) operate by 
	//  iterating through all the actors in the world. In the presence of actor proxies, this works since
	//  the proxies forward the selection onward. Without them, however, we either need to also explicitly
	//  iterate through entities at the operation level (which would need to be done in some registerable way,
	//  since we are in a plugin), or allow ALevelEntity to forward the selection request to the entities,
	//  as it serves as the link to the world. Currently, we do the latter.
	// We should remove this if we change the iteration to include the entities in some other way (by changing
	//  the box/frustum select operations or perhaps by changing GetChildElements for ALevelEntity), as it would
	//  result in double selecting entities.
	
	// Nothing to be done if we're still using actor proxies
	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		return Super::GetSelectionElementsFromSelectionFunction(InElementHandle, InSelectionArgs, SelectionFunction);
	}
	
	// Forward request to entities through ALevelEntity
	if (ALevelEntity* LevelEntityActor = Cast<ALevelEntity>(ActorElementDataUtil::GetActorFromHandle(InElementHandle)))
	{
		TArray<FTypedElementHandle> ToReturn;
		FForEachEntityHelper::ForEachEntity(LevelEntityActor->GetLevelEntity(), 
			[this, &ToReturn, &InSelectionArgs, &SelectionFunction](verse::entity* Entity)
			{
				ToReturn.Append(ITypedElementWorldInterface::GetSelectionElementsFromSelectionFunction(
					UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, /*bAllowCreate*/ true), 
					InSelectionArgs, SelectionFunction));
				return true;
			});
		// Hard to say whether doing the super call is helpful, since currently the level entity actor shouldn't have other selectable
		//  elements. We'll do it just in case.
		ToReturn.Append(Super::GetSelectionElementsFromSelectionFunction(InElementHandle, InSelectionArgs, SelectionFunction));
		return ToReturn;
	}

	return Super::GetSelectionElementsFromSelectionFunction(InElementHandle, InSelectionArgs, SelectionFunction);
}

// Overrides default UComponentElementEditorSelectionInterface function in editor
FTypedElementHandle USceneGraphComponentTypedElementSelectionInterface::GetSelectionElement(const FTypedElementHandle& InElementHandle,
	const FTypedElementListConstPtr& InCurrentSelection, const ETypedElementSelectionMethod InSelectionMethod)
{
	// Allow either the component or its parent actor to forward to another element, because we currently
	//  use some actors/components to implement entity component functionality.
	if (const UActorComponent* ActorComponent = ComponentElementDataUtil::GetComponentFromHandle(InElementHandle))
	{
		const IForwardsSelectionToTypedElement* SelectionForwarder = Cast<IForwardsSelectionToTypedElement>(ActorComponent);
		// Walk up from the clicked component because Verse bridge (NOT proxy) actors can nest: the
		// primitive may belong to a descendant of the actor that holds the forwarding. Fall back to
		// GetParentActor() when there is no owner, because UChildActorComponent defaults bSetOwner to
		// false and links its child actor by parent component instead
		constexpr int32 MaxSelectionForwarderDepth = 8;
		const AActor* CurrentOwner = ActorComponent->GetOwner();
		for (int32 Depth = 0; CurrentOwner && !SelectionForwarder && Depth < MaxSelectionForwarderDepth; ++Depth)
		{
			SelectionForwarder = Cast<IForwardsSelectionToTypedElement>(CurrentOwner);

			const AActor* ParentActor = CurrentOwner->GetParentActor();
			const AActor* NextOwner = CurrentOwner->GetOwner();
			CurrentOwner = NextOwner ? NextOwner : ParentActor;
		}
		if (SelectionForwarder)
		{
			return SelectionForwarder->GetSelectionElement(InCurrentSelection, InSelectionMethod);
		}
	}

	return Super::GetSelectionElement(InElementHandle, InCurrentSelection, InSelectionMethod);
}

//
// Component selection interface
//

namespace ComponentInterfacesLocals
{
	// Given a component, get the TEv1 handle of the associated proxy actor component. This can be removed once the proxy
	// actor/component are not used by other editor systems.
	FTypedElementHandle GetProxyActorComponentHandle(const verse::component* Component)
	{
		if (!UE::SceneGraph::AreEntityProxyActorsEnabled())
		{
			return FTypedElementHandle();
		}

		if (!Component || !Component->GetWorld())
		{
			return FTypedElementHandle();
		}

		ALevelEntity* const LevelEntity = ALevelEntity::GetLevelEntityActor(Component->Entity);
		if (!LevelEntity)
		{
			return FTypedElementHandle();
		}
		
		const AEntityProxyActor* const ProxyActor = LevelEntity->GetEntityProxyFromEntity(Component->Entity);
		if (!ProxyActor)
		{
			return FTypedElementHandle();
		}

		const UEntityProxyActorComponent* ProxyActorComponent = nullptr;
		ProxyActor->ForEachComponent<UEntityProxyActorComponent>(/*bIncludeFromChildActors =*/false, [Component, &ProxyActorComponent](const UEntityProxyActorComponent* InProxyActorComponent)
		{
			if (InProxyActorComponent->GetEntityComponent() == Component)
			{
				ProxyActorComponent = InProxyActorComponent;
			}
		});

		if (!ProxyActorComponent)
		{
			return FTypedElementHandle();
		}

		return UEngineElementsLibrary::AcquireEditorComponentElementHandle(ProxyActorComponent);
	}

}	// namespace ComponentInterfacesLocals

bool UEntityComponentElementEditorSelectionInterface::SelectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions)
{
	using namespace EntityInterfacesLocals;
	using namespace ComponentInterfacesLocals;
	using namespace UE::Editor::DataStorage;

	const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	if (!InSelectionSet || !Component)
	{
		return false;
	}

	bool bIsPlaceholder = false;

	// Add a selection column in TEDS
	if (const ICompatibilityProvider* const Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
	{
		const RowHandle Row = Compatibility->FindRowWithCompatibleObject(Component);
		if (Row != InvalidRowHandle)
		{
			if (ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				DataStorage->AddColumn<FTypedElementSelectionColumn>(Row, FTypedElementSelectionColumn{ .SelectionSet = InSelectionOptions.GetNameForTEDSIntegration() });

				bIsPlaceholder = DataStorage->HasColumns<FTypedElementPropertyBagPlaceholderTag>(Row);
			}
		}
	}

	if (!bIsPlaceholder && bUseProxyActorSelection && UE::SceneGraph::AreEntityProxyActorsEnabled()) // Default to true for now, driven by CVar
	{
		// Instead of adding the actual verse::component to InSelectionSet, add its proxy actor component for now. Once we make 
		// the widget, outliner, and detail panel not rely on the proxy actors, we'll be able to remove this path.	
		const FTypedElementHandle ProxyActorComponentHandle = GetProxyActorComponentHandle(Component);
		if (!ensureMsgf(ProxyActorComponentHandle, TEXT("We could not find an actor proxy component with this component: %s"), *GetNameSafe(Component)))
		{
			return false;
		}
		return ITypedElementSelectionInterface::SelectElement(ProxyActorComponentHandle, InSelectionSet, InSelectionOptions);
	}
	return ITypedElementSelectionInterface::SelectElement(InElementHandle, InSelectionSet, InSelectionOptions);
}

bool UEntityComponentElementEditorSelectionInterface::DeselectElement(const FTypedElementHandle& InElementHandle, const FTypedElementListPtr& InSelectionSet, const FTypedElementSelectionOptions& InSelectionOptions)
{
	using namespace EntityInterfacesLocals;
	using namespace ComponentInterfacesLocals;
	using namespace UE::Editor::DataStorage;

	const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	if (!InSelectionSet || !Component)
	{
		return false;
	}

	bool bSelectionEdited = false;

	// Remove selection column in TEDS
	if (const ICompatibilityProvider* const Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
	{
		const RowHandle Row = Compatibility->FindRowWithCompatibleObject(Component);
		if (Row != InvalidRowHandle)
		{
			if (ICoreProvider* const DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				if (const FTypedElementSelectionColumn* const SelectionColumn = DataStorage->GetColumn<FTypedElementSelectionColumn>(Row))
				{
					if (SelectionColumn->SelectionSet == InSelectionOptions.GetNameForTEDSIntegration())
					{
						DataStorage->RemoveColumn<FTypedElementSelectionColumn>(Row);
						bSelectionEdited = true;
					}
				}
			}
		}
	}

	// If bUseProxyActorSelection is or was true, we might have used proxy actor selection, so make sure
	// to clear that as well.
	const FTypedElementHandle ProxyActorComponentHandle = GetProxyActorComponentHandle(Component);
	if (ProxyActorComponentHandle)
	{
		bSelectionEdited = bSelectionEdited || ITypedElementSelectionInterface::DeselectElement(ProxyActorComponentHandle, InSelectionSet, InSelectionOptions);
	}

	return ITypedElementSelectionInterface::DeselectElement(InElementHandle, InSelectionSet, InSelectionOptions) || bSelectionEdited;
}



//
// Component world interface
//

ULevel* UEntityComponentElementWorldInterface::GetOwnerLevel(const FTypedElementHandle& InElementHandle)
{
	const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	return Component->Entity->GetLevel();
}

UWorld* UEntityComponentElementWorldInterface::GetOwnerWorld(const FTypedElementHandle& InElementHandle)
{
	const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	return Component->GetWorld();
}

bool UEntityComponentElementWorldInterface::CanMoveElement(const FTypedElementHandle& InElementHandle, const ETypedElementWorldType InWorldType)
{
	const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	return (Component->GetClass() == verse::transform_component::StaticClass());
}

bool UEntityComponentElementWorldInterface::CanScaleElement(const FTypedElementHandle& InElementHandle)
{
	const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	return (Component->GetClass() == verse::transform_component::StaticClass());
}

bool UEntityComponentElementWorldInterface::GetWorldTransform(const FTypedElementHandle& InElementHandle, FTransform& OutTransform)
{
	const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	if (const verse::transform_component* const TransformComponent = Cast<verse::transform_component>(Component))
	{
		OutTransform = TransformComponent->GetGlobalFTransform();
		return true;
	}
	return false;
}

bool UEntityComponentElementWorldInterface::SetWorldTransform(const FTypedElementHandle& InElementHandle, const FTransform& InTransform)
{
	verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	if (verse::transform_component* const TransformComponent = Cast<verse::transform_component>(Component))
	{
		TransformComponent->Modify();
		TransformComponent->SetGlobalFTransform(InTransform);
		return true;
	}
	return false;
}

bool UEntityComponentElementWorldInterface::GetRelativeTransform(const FTypedElementHandle& InElementHandle, FTransform& OutTransform)
{
	const verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	if (const verse::transform_component* const TransformComponent = Cast<verse::transform_component>(Component))
	{
		OutTransform = TransformComponent->GetLocalFTransform();
		return true;
	}
	return false;
}

bool UEntityComponentElementWorldInterface::SetRelativeTransform(const FTypedElementHandle& InElementHandle, const FTransform& InTransform)
{
	verse::component* const Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	if (verse::transform_component* const TransformComponent = Cast<verse::transform_component>(Component))
	{
		TransformComponent->Modify();
		TransformComponent->SetLocalFTransform(InTransform);
		return true;
	}
	return false;
}

bool UEntityComponentElementWorldInterface::CanDeleteElement(const FTypedElementHandle& InElementHandle)
{
	const verse::component* Component = UE::EntityTypedElementSupport::GetComponent(InElementHandle);
	if (!IsValid(Component) || !Component->IsInEntity())
	{
		return false;
	}

	const verse::entity* Entity = Component->GetEntity();
	return IsValid(Entity) && !Entity->IsA<verse::level_entity>();
}

bool UEntityComponentElementWorldInterface::DeleteElements(TArrayView<const FTypedElementHandle> InElementHandles, UWorld* InWorld, UTypedElementSelectionSet* InSelectionSet, const FTypedElementDeletionOptions& InDeletionOptions)
{
	bool bDestroyedAny = false;

	// Batch the reference cleanup for the whole deletion into a single pass.
	UE::SceneGraphAPI::FScopedEntityReferenceCleanup ReferenceCleanup;
	for (const FTypedElementHandle& Handle : InElementHandles)
	{
		// Skips components that an earlier batch of the same delete already destroyed along with their owner entity.
		if (!CanDeleteElement(Handle))
		{
			continue;
		}

		verse::component* Component = UE::EntityTypedElementSupport::GetComponent(Handle);
		verse::entity* Entity = Component->GetEntity();

		// Deselect before destroying so the selection set and the TEDS selection column stay in sync. Otherwise undo restores the
		// destroyed row's selection column with no matching selection-set entry, and a later ClearSelection can't remove it.
		if (InSelectionSet)
		{
			InSelectionSet->DeselectElement(Handle, FTypedElementSelectionOptions());
		}

		Entity->Modify();
		bDestroyedAny |= UE::SceneGraphAPI::DestroyComponent(Entity, Component, &ReferenceCleanup);
	}

	return bDestroyedAny;
}
