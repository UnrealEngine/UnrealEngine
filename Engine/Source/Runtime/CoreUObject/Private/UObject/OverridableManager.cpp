// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/OverridableManager.h"
#include "Cooker/CookDependency.h"
#include "Misc/PackageAccessTracking.h"
#include "Serialization/ArchiveSerializedPropertyChain.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/ObjectVisibility.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/PropertyOptional.h"
#include "UObject/PropertyNames.h"
#include "UObject/UObjectDebugHelpers.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
#include "UObject/PropertyVisitor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OverridableManager)

/*
 *************************************************************************************
 * Overridable serialization is experimental, not supported and use at your own risk *
 *************************************************************************************
 */
 FOverridableManager* FOverridableManager::OverridableManager = nullptr;

void FOverridableManager::Create()
{
	if (!OverridableManager)
	{
		OverridableManager = new FOverridableManager();
#if !UE_BUILD_SHIPPING && WITH_EDITORONLY_DATA
		FUObjectDebugHelpers::RegisterOverridableManager(OverridableManager);
#endif // !UE_BUILD_SHIPPING && WITH_EDITORONLY_DATA
	}
}

bool FOverridableManager::IsEnabled(TNotNull<const UObject*> Object)
{
#if WITH_EDITORONLY_DATA
	return !GetAnnotation(Object).IsDefault();
#else
	return false;
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::Enable(TNotNull<UObject*> Object)
{
#if WITH_EDITORONLY_DATA
	FindOrAdd(Object);
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::Disable(TNotNull<UObject*> Object, bool bPropagateToSubObject/*= false*/)
{
#if WITH_EDITORONLY_DATA
	RemoveAnnotation(Object);

	if (bPropagateToSubObject)
	{
		TArray<UObject*> InstancedSubObjects;
		GetObjectsWithOuter(Object, InstancedSubObjects, EGetObjectsFlags::None);
		for (UObject* InstancedSubObject : InstancedSubObjects)
		{
			checkf(InstancedSubObject, TEXT("Expecting non null SubObjects"));
			DisableInstancedSubObject(Object, InstancedSubObject);
		}
	}
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::DisableInstancedSubObject(TNotNull<const UObject*> Object, TNotNull<UObject*> InstancedSubObject)
{
#if WITH_EDITORONLY_DATA
	if (InstancedSubObject->IsIn(Object))
	{
		Disable(InstancedSubObject, /*bPropagateToSubObject*/ true);
	}
#endif // WITH_EDITORONLY_DATA
}


void FOverridableManager::InheritEnabledFrom(TNotNull<UObject*> Object, const UObject* DefaultData)
{
#if WITH_EDITORONLY_DATA
	if (!IsEnabled(Object))
	{
		const UObject* Outer = Object->GetOuter();
		if ((Outer && IsEnabled(Outer)) || (DefaultData && IsEnabled(DefaultData)))
		{
			Enable(Object);
		}
	}
#endif // WITH_EDITORONLY_DATA
}

bool FOverridableManager::NeedSubObjectTemplateInstantiation(TNotNull<const UObject*> Object)
{
#if WITH_EDITORONLY_DATA
	if (const FOverriddenPropertySet* OverriddenProperties = Find(Object))
	{
		return OverriddenProperties->bNeedsSubobjectTemplateInstantiation;
	}
	return false;
#else
	return NeedsSubobjectTemplateInstantiation.Get(Object);
#endif // WITH_EDITORONLY_DATA
}

FOverriddenPropertySet* FOverridableManager::GetOverriddenPropertiesInternal(TNotNull<UObject*> Object)
{
#if WITH_EDITORONLY_DATA
	return Find(Object);
#else
	return nullptr;
#endif // WITH_EDITORONLY_DATA
}

const FOverriddenPropertySet* FOverridableManager::GetOverriddenPropertiesInternal(TNotNull<const UObject*> Object)
{
#if WITH_EDITORONLY_DATA
	return Find(Object);
#else
	return nullptr;
#endif // WITH_EDITORONLY_DATA
}


FOverriddenPropertySet* FOverridableManager::RestoreOverrideOperation(TNotNull<UObject*> Object, EOverriddenPropertyOperation Operation, const bool bNeedsSubobjectTemplateInstantiation, const bool bDontClearOverrides)
{
	// When sub property overrides are going to be restored, it will turn this object back to modified, so let's not restore that operation.
	// This allows cleanup of the modified state if we end up not overriding any sub properties
	if (Operation == EOverriddenPropertyOperation::Modified)
	{
		Operation = EOverriddenPropertyOperation::None;
	}

#if WITH_EDITORONLY_DATA
	FOverriddenPropertySet& ObjectOverriddenProperties = FindOrAdd(Object);

	// IDOs need to deserialize a couple times in a row and they use ArMergeOverrides to help. This sets the bDontClearOverrides parameter for this function,
	// which tells us not to stomp the existing overrides. if bDontClearOverrides is true, it's important that we don't reset the tree or change non-none 
	// property operations to None.
	if (!bDontClearOverrides)
	{
		ObjectOverriddenProperties.Reset(/*bShouldDirtyObject*/false);
	}

	if (!bDontClearOverrides || ObjectOverriddenProperties.GetOverriddenPropertyOperation(nullptr, nullptr) == EOverriddenPropertyOperation::None)
	{
		ObjectOverriddenProperties.RestoreOverriddenPropertyOperation(Operation, /*CurrentPropertyChain*/nullptr, /*Property*/nullptr);
		ObjectOverriddenProperties.bNeedsSubobjectTemplateInstantiation = bNeedsSubobjectTemplateInstantiation;
	}
	return &ObjectOverriddenProperties;
#else
	if (bNeedsSubobjectTemplateInstantiation)
	{
		NeedsSubobjectTemplateInstantiation.Set(Object);
	}
	else
	{
		NeedsSubobjectTemplateInstantiation.Clear(Object);
	}
	return nullptr;
#endif // WITH_EDITORONLY_DATA

}

void FOverridableManager::RestoreOverrideState(TNotNull<const UObject*> OldObject, TNotNull<UObject*> NewObject)
{
	if (const FOverriddenPropertySet* OldOverriddenProperties = GetOverriddenProperties(OldObject))
	{
		if (FOverriddenPropertySet* NewOverriddenProperties = GetOverriddenProperties(NewObject))
		{
			NewOverriddenProperties->RestoreOverriddenState(*OldOverriddenProperties);
		}
	}
}

EOverriddenState FOverridableManager::GetOverriddenState(TNotNull<UObject*> Object, 
	const TFunction<bool(TNotNull<const FProperty*>)>& ConsiderPropertyForOverriddenState /*= TFunction<bool(TNotNull<const FProperty*>)>*/, 
	const FPropertyVisitorPath& Path /*= FPropertyVisitorPath()*/, bool* bOutInheritedState /*= nullptr*/, bool bSkipAddedState /*= false*/,
	const TFunction<bool(TNotNull<const UObject*>)>& ConsiderSubObjectForOverriddenState /*= {}*/)
{
#if WITH_EDITORONLY_DATA
	if (const FOverriddenPropertySet* OverriddenProperties = GetOverriddenProperties(Object))
	{
		if (Path.Num() == 0)
		{
			// Transient should not affect the overridden state
			if (Object->HasAnyFlags(RF_Transient))
			{
				return EOverriddenState::NoOverrides;
			}

			// Looking if the Archetype of the object was a CDO is not working in the case of a delete and readd.
			// So now we explicitly use the bWasAdded to remember if an object was added.
			if (!bSkipAddedState && OverriddenProperties->WasAdded())
			{
				return EOverriddenState::Added;
			}
		}

		bool bAllOverridden = true;
		bool bHasOverrides = false;
		Object->GetClass()->Visit(Object, [this, Object, OverriddenProperties, Path, &bAllOverridden, &bHasOverrides, &ConsiderPropertyForOverriddenState, &bOutInheritedState, &ConsiderSubObjectForOverriddenState](const FPropertyVisitorContext& Context)
		{
			const EOverriddenPropertyOperation Operation = OverriddenProperties->GetOverriddenPropertyOperation(Context.Path.GetRootIterator());
			bool bIsEqual = false;

			const FProperty* Property = Context.Path.Top().Property;
			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
			const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property);
			const FObjectPropertyBase* ReferencedObjectProperty = ObjectProperty;
			if (OptionalProperty)
			{
				ReferencedObjectProperty = CastField<FObjectPropertyBase>(OptionalProperty->GetValueProperty());
			}

			if (Context.Path.Num() <= Path.Num())
			{
				if (!Context.Path.Contained(Path, &bIsEqual))
				{
					return EPropertyVisitorControlFlow::StepOver;
				}

				// Recurse if we can tell that from the operation that it contains overrides,
				// if the operation is none, still recurse if it is an object property
				if (Operation == EOverriddenPropertyOperation::Modified ||
					(ReferencedObjectProperty && Operation == EOverriddenPropertyOperation::None))
				{
					return EPropertyVisitorControlFlow::StepInto;
				}

				if (Operation == EOverriddenPropertyOperation::Replace)
				{
					bHasOverrides = true;
					if (bOutInheritedState)
					{
						*bOutInheritedState = !bIsEqual;
					}
				}
				else
				{
					bAllOverridden = false;
				}

				return EPropertyVisitorControlFlow::Stop;
			}

			// Skip always overridden properties
			if (Property->HasAnyPropertyFlags(CPF_ExperimentalAlwaysOverriden))
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			// Check if the property should be considered for the overridden state evaluation 
			if (ConsiderPropertyForOverriddenState.IsSet() && !ConsiderPropertyForOverriddenState(Property))
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			// Check if the SubObject should be considered for the overridden state evaluation 
			UObject* SubObject = nullptr;
			if (ObjectProperty)
			{
				SubObject = ObjectProperty->GetObjectPropertyValue(Context.Data.PropertyData);
				if (SubObject)
				{
					if (!SubObject->IsIn(Object))
					{
						SubObject = nullptr;
					}					
					else if (ConsiderSubObjectForOverriddenState && !ConsiderSubObjectForOverriddenState(SubObject))
					{
						return EPropertyVisitorControlFlow::StepOver;
					}
				}
			}
				
			// No need to dig deeper if this is a replace or an add
			if (Operation == EOverriddenPropertyOperation::Replace || 
				Operation == EOverriddenPropertyOperation::Add)
			{
				bHasOverrides = true;
				return !bAllOverridden ? EPropertyVisitorControlFlow::Stop : EPropertyVisitorControlFlow::StepOver;
			}

			// A node existing does not mean the container diverged: PropertyArray.cpp restores a Modified node
			// with an Externalized-only sub-node for every ExperimentalExternalObjects array on load.
			const auto HasAddedOrRemovedElements = [&Context, OverriddenProperties]() -> bool
			{
				FArchiveSerializedPropertyChain CurrentPropertyChain = Context.Path.ToSerializedPropertyChain();
				const FOverriddenPropertyNode* Node = OverriddenProperties->GetOverriddenPropertyNode(&CurrentPropertyChain);
				return Node && Node->GetSubPropertyNodes().ContainsByPredicate([](const FOverriddenPropertyNode& SubNode)
					{
						return SubNode.GetOperation() == EOverriddenPropertyOperation::Remove ||
							SubNode.GetOperation() == EOverriddenPropertyOperation::Add;
					});
			};

			// Recurse if the property contains inner ones
			if (Context.Path.Top().bContainsInnerProperties)
			{
				if (Operation == EOverriddenPropertyOperation::Modified)
				{
					// We will walk through all sub-properties below, except for removed and added elements, so we test for those here.
					bHasOverrides = bHasOverrides || HasAddedOrRemovedElements();
				}

				if (ObjectProperty)
				{
					if (SubObject) // Only recurse on object properties if they point to an instanced subobject.
					{
						switch(GetOverriddenState(SubObject, ConsiderPropertyForOverriddenState, {}, nullptr, false, ConsiderSubObjectForOverriddenState))
						{
						case EOverriddenState::NoOverrides:
							bAllOverridden = false;
							break;
						case EOverriddenState::HasOverrides:
							bAllOverridden = false;
							bHasOverrides = true;
							break;
						case EOverriddenState::AllOverridden:
							bHasOverrides = true;
							break;
						default:
							break;
						}
						return EPropertyVisitorControlFlow::StepOver;
					}
					// SubObject is null — not an owned sub-object of this owner, so it cannot
					// contribute to AllOverridden.
					bAllOverridden = false;
					return EPropertyVisitorControlFlow::StepOver;
				}
				else
				{
					return EPropertyVisitorControlFlow::StepInto;
				}
			}

			
			if (Operation == EOverriddenPropertyOperation::None)
			{
				bAllOverridden = false;
				return bHasOverrides ? EPropertyVisitorControlFlow::Stop : EPropertyVisitorControlFlow::StepOver;
			}

			// Modified over an emptied container: bContainsInnerProperties is (ArrayNum > 0), so a node still
			// marked Modified over empty data lands here. Previously returned Stop without setting either
			// accumulator, ending the walk on stale state.
			bAllOverridden = false;
			bHasOverrides = bHasOverrides || HasAddedOrRemovedElements();
			return bHasOverrides ? EPropertyVisitorControlFlow::Stop : EPropertyVisitorControlFlow::StepOver;
		});

		if (bHasOverrides)
		{
			return bAllOverridden ? EOverriddenState::AllOverridden : EOverriddenState::HasOverrides;
		}
	}
#endif // WITH_EDITORONLY_DATA
	return EOverriddenState::NoOverrides;
}

void FOverridableManager::OverrideAllObjectProperties(TNotNull<UObject*> Object)
{
#if WITH_EDITORONLY_DATA
	if (FOverriddenPropertySet* ThisObjectOverriddenProperties = Find(Object))
	{
		// Passing no property node means we are overriding the object itself
		ThisObjectOverriddenProperties->OverrideProperty(FPropertyVisitorPath::InvalidIterator(), Object);
	}
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::OverrideProperty(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath)
{
#if WITH_EDITORONLY_DATA
	if (FOverriddenPropertySet* ThisObjectOverriddenProperties = Find(Object))
	{
		ThisObjectOverriddenProperties->OverrideProperty(PropertyPath.GetRootIterator(), Object);
	}
#endif // WITH_EDITORONLY_DATA
}

bool FOverridableManager::ClearOverriddenProperty(TNotNull<UObject*> Object, FPropertyVisitorPath::Iterator PropertyIterator)
{
#if WITH_EDITORONLY_DATA
	if (FOverriddenPropertySet* ThisObjectOverriddenProperties = Find(Object))
	{
		return ThisObjectOverriddenProperties->ClearOverriddenProperty(PropertyIterator);
	}
#endif // WITH_EDITORONLY_DATA
	return false;
}

void FOverridableManager::PreOverrideProperty(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath, const EPropertyChangeType::Type ChangeType)
{
#if WITH_EDITORONLY_DATA
	NotifyPropertyChange(EPropertyNotificationType::PreEdit, Object, PropertyPath.GetRootIterator(), ChangeType);
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::PostOverrideProperty(TNotNull<UObject*> Object, const FPropertyVisitorPath& PropertyPath, const EPropertyChangeType::Type ChangeType)
{
#if WITH_EDITORONLY_DATA
	NotifyPropertyChange(EPropertyNotificationType::PostEdit, Object, PropertyPath.GetRootIterator(), ChangeType);
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::NotifyPropertyChange(const EPropertyNotificationType Notification, TNotNull<UObject*> Object, FPropertyVisitorPath::Iterator PropertyIterator, const EPropertyChangeType::Type ChangeType)
{
#if WITH_EDITORONLY_DATA
	if (FOverriddenPropertySet* ThisObjectOverriddenProperties = Find(Object))
	{
		ThisObjectOverriddenProperties->NotifyPropertyChange(Notification, PropertyIterator, ChangeType, Object);
	}
#endif // WITH_EDITORONLY_DATA
}

EOverriddenPropertyOperation FOverridableManager::GetOverriddenPropertyOperation(TNotNull<const UObject*> Object, FPropertyVisitorPath::Iterator PropertyIterator, bool* bOutInheritedOperation, const FOverriddenPropertyNode** OutEndNode)
{
	if (bOutInheritedOperation)
	{
		*bOutInheritedOperation = false;
	}
	if (OutEndNode)
	{
		*OutEndNode = nullptr;
	}

#if WITH_EDITORONLY_DATA
	if (const FOverriddenPropertySet* ThisObjectOverriddenProperties = Find(Object))
	{
		return ThisObjectOverriddenProperties->GetOverriddenPropertyOperation(PropertyIterator, bOutInheritedOperation, OutEndNode);
	}
#endif // WITH_EDITORONLY_DATA
	return EOverriddenPropertyOperation::None;
}

void FOverridableManager::ClearOverrides(TNotNull<UObject*> Object)
{
#if WITH_EDITORONLY_DATA
	if (FOverriddenPropertySet* ThisObjectOverriddenProperties = Find(Object))
	{
		ThisObjectOverriddenProperties->Reset(/*bShouldDirtyObject*/true);
	}
	PropagateClearOverridesToInstancedSubObjects(Object);
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::ClearInstancedSubObjectOverrides(TNotNull<const UObject*> Object, TNotNull<UObject*> InstancedSubObject)
{
#if WITH_EDITORONLY_DATA
	if (InstancedSubObject->IsIn(Object))
	{
		ClearOverrides(InstancedSubObject);
	}
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::PropagateClearOverridesToInstancedSubObjects(TNotNull<UObject*> Object)
{
#if WITH_EDITORONLY_DATA
	// Cannot use TPropertyValueIterator<FObjectProperty> here because the object might not have 
	// the object class setup correctly when this is called from PostInit.
	// @todo: need to figure out why this is a problem. Maybe we should not even this method during PostInit.
	TArray<UObject*> InstancedSubObjects;
	GetObjectsWithOuter(Object, InstancedSubObjects, EGetObjectsFlags::None);
	for (UObject* InstancedSubObject : InstancedSubObjects)
	{
		checkf(InstancedSubObject, TEXT("Expecting non null SubObjects"));

		// There are some cases where the property has information about that should be an instanced subobject, but it is not owned by us.
		ClearInstancedSubObjectOverrides(Object, InstancedSubObject);
	}
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::SerializeOverriddenProperties(TNotNull<UObject*> Object, FStructuredArchive::FRecord ObjectRecord)
{
#if WITH_EDITORONLY_DATA
	const FArchiveState& ArchiveState = ObjectRecord.GetArchiveState();
	FOverriddenPropertySet* OverriddenProperties = ArchiveState.IsSaving() ? GetOverriddenProperties(Object) : nullptr;
	TOptional<FStructuredArchiveSlot> OverriddenPropertiesSlot = ObjectRecord.TryEnterField(TEXT("OverridenProperties"), OverriddenProperties != nullptr);
	if (OverriddenPropertiesSlot.IsSet())
	{
		EOverriddenPropertyOperation Operation = OverriddenProperties ? OverriddenProperties->GetOverriddenPropertyOperation((FArchiveSerializedPropertyChain*)nullptr, (FProperty*)nullptr) : EOverriddenPropertyOperation::None;
		*OverriddenPropertiesSlot << SA_ATTRIBUTE( TEXT("OverriddenOperation"), Operation);

		if (ArchiveState.IsLoading())
		{
			OverriddenProperties = RestoreOverrideOperation(Object, Operation, /*bNeedsSubobjectTemplateInstantiation*/false);
			checkf(OverriddenProperties, TEXT("Expecting a overridden property set returned"));
		}

		if (Operation != EOverriddenPropertyOperation::None)
		{
			FOverriddenPropertySet::StaticStruct()->SerializeItem(*OverriddenPropertiesSlot, OverriddenProperties, /* Defaults */ nullptr);
		}
	}
	else if (ArchiveState.IsLoading())
	{
		Disable(Object);
	}
#endif // WITH_EDITORONLY_DATA
}

FOverridableManager::FOverridableManager()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(this, &FOverridableManager::HandleObjectsReInstantiated);
	FCoreUObjectDelegates::OnVerseDeadObjectReferences.AddRaw(this, &FOverridableManager::HandleDeadObjectReferences);
	FCoreUObjectDelegates::OnPreObjectPropertyChanged.AddRaw(this, &FOverridableManager::PreOverridePropertyChain);
	FCoreUObjectDelegates::OnPostObjectPropertyChanged.AddRaw(this, &FOverridableManager::PostOverrideProperty);
#endif
}

void FOverridableManager::HandleObjectsReInstantiated(const TMap<UObject*, UObject*>& OldToNewInstanceMap)
{
#if WITH_EDITORONLY_DATA
	// Editor data fix-up only; none of these reads are cook dependencies.
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();
	UE::TRWScopeLock AnnotationMapLock(AnnotationMapCritical, SLT_ReadOnly);
	for (const auto& Pair : GetAnnotationMap())
	{
		if (FOverriddenPropertySet* OverriddenProperties = Pair.Value.OverriddenProperties.Get())
		{
			// Skip sets whose owner is still async loading: the loading thread can be mutating their node trees concurrently.
			const UObject* OwnerObject = OverriddenProperties->GetOwner();
			if (OwnerObject && OwnerObject->HasAnyInternalFlags(EInternalObjectFlags::Async | UE::GetAsyncLoadingInternalFlagsExclusion()))
			{
				continue;
			}
			OverriddenProperties->HandleObjectsReInstantiated(OldToNewInstanceMap);
		}
	}
#endif // WITH_EDITORONLY_DATA
}

void FOverridableManager::HandleDeadObjectReferences(const TSet<UClass*>& DeadClasses, const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances)
{
#if WITH_EDITORONLY_DATA
	UE::TRWScopeLock AnnotationMapLock(AnnotationMapCritical, SLT_ReadOnly);
	for (const auto& Pair : GetAnnotationMap())
	{
		if (FOverriddenPropertySet* OverriddenProperties = Pair.Value.OverriddenProperties.Get())
		{
			// Skip sets whose owner is still async loading: the loading thread can be mutating their node trees concurrently.
			const UObject* OwnerObject = OverriddenProperties->GetOwner();
			if (OwnerObject && OwnerObject->HasAnyInternalFlags(EInternalObjectFlags::Async | UE::GetAsyncLoadingInternalFlagsExclusion()))
			{
				continue;
			}
			OverriddenProperties->HandleDeadObjectReferences(ActiveInstances, TemplateInstances);
		}
	}
#endif // WITH_EDITORONLY_DATA
}

#if WITH_EDITORONLY_DATA
FOverriddenPropertySet* FOverridableManager::Find(TNotNull<const UObject*> Object)
{
	FOverriddenPropertyAnnotation Annotation = GetAnnotation(Object);
	return Annotation.OverriddenProperties.Get();
}

FOverriddenPropertySet& FOverridableManager::FindChecked(TNotNull<const UObject*> Object)
{
	FOverriddenPropertyAnnotation Annotation = GetAnnotation(Object);
	checkf(!Annotation.IsDefault(), TEXT("Caller is expecting the object to have overridable serialization enabled"));
	return *Annotation.OverriddenProperties.Get();
}

FOverriddenPropertySet& FOverridableManager::FindOrAdd(TNotNull<UObject*> Object)
{
	FOverriddenPropertyAnnotation Annotation = GetAnnotation(Object);
	if (Annotation.IsDefault())
	{
		Annotation.OverriddenProperties = MakeShared<FOverriddenPropertySet>(Object);
		AddAnnotation(Object, Annotation);
	}

	return *Annotation.OverriddenProperties;
}

namespace UE::OverridableManager::Private
{
	/**
	 * Whether Data, of type Struct, can be serialized as a delta without an owner: instanced subobjects need an outer, and external objects
	 * read the serialized object. Visits the data, so dynamic payloads (instanced structs) are checked; the properties of elements a
	 * container does not hold are not visited, which is harmless to a writer (nothing to write).
	 */
	static bool SupportsFreeStructDelta(const UScriptStruct* Struct, const void* Data)
	{
		if (Struct->StructFlags & STRUCT_Immutable)
		{
			return false;
		}
		bool bSupported = true;
		// Both property flags are on object references, so the visit can follow only the properties that may hold one
		Struct->Visit(const_cast<void*>(Data), [&bSupported](const FPropertyVisitorContext& Context)
		{
			const FProperty* Property = Context.Path.Top().Property;
			if (Property->HasAnyPropertyFlags(CPF_PersistentInstance | CPF_ExperimentalExternalObjects))
			{
				bSupported = false;
				return EPropertyVisitorControlFlow::Stop;
			}
			// A referenced object is not part of the struct: stepping into it would walk the object graph
			return Property->IsA<FObjectPropertyBase>() ? EPropertyVisitorControlFlow::StepOver : EPropertyVisitorControlFlow::StepInto;
		}, FPropertyVisitorContext::EScope::ObjectRefs);
		return bSupported;
	}

	/** The first instanced subobject Data, of type Struct, references, null when there is none. Visits the data, as SupportsFreeStructDelta does. */
	static const UObject* FindInstancedSubObject(const UScriptStruct* Struct, const void* Data)
	{
		const UObject* SubObject = nullptr;
		Struct->Visit(const_cast<void*>(Data), [&SubObject](const FPropertyVisitorContext& Context)
		{
			const FProperty* Property = Context.Path.Top().Property;
			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property);
			if (!ObjectProperty)
			{
				return EPropertyVisitorControlFlow::StepInto;
			}
			if (Property->HasAnyPropertyFlags(CPF_PersistentInstance))
			{
				SubObject = ObjectProperty->GetObjectPropertyValue(Context.Data.PropertyData);
			}
			// A referenced object is not part of the struct: stepping into it would walk the object graph
			return SubObject ? EPropertyVisitorControlFlow::Stop : EPropertyVisitorControlFlow::StepOver;
		}, FPropertyVisitorContext::EScope::ObjectRefs);
		return SubObject;
	}

	/** Keeps a free struct out of the serialized object's property path, tracking and placeholder loading, and restores them on exit. */
	struct FFreeStructSerializationScope
	{
		UE_NONCOPYABLE(FFreeStructSerializationScope);

		/** @param bStartNewChain the struct's properties start the chain, as override lookups walk it from its root */
		FFreeStructSerializationScope(FArchive& InAr, bool bStartNewChain)
			: Ar(InAr)
			, SerializedProperty(InAr.GetSerializedProperty())
			, Context(FUObjectThreadContext::Get().GetSerializeContext())
			, bRestoreChain(bStartNewChain)
		{
			if (bStartNewChain)
			{
				if (const FArchiveSerializedPropertyChain* Chain = Ar.GetSerializedPropertyChain())
				{
					SerializedPropertyChain.Emplace(*Chain);
				}
				// Drops the object's editor-only state: SerializeStruct is meant for top-level structs (see CL 59069904)
				Ar.SetSerializedPropertyChain(nullptr);
			}

			if (Context)
			{
				Swap(SerializedPropertyPath, Context->SerializedPropertyPath);
				bTrackSerializedPropertyPath = Context->bTrackSerializedPropertyPath;
				bTrackInitializedProperties = Context->bTrackInitializedProperties;
				bTrackSerializedProperties = Context->bTrackSerializedProperties;
				bTrackUnknownProperties = Context->bTrackUnknownProperties;
				bTrackUnknownEnumNames = Context->bTrackUnknownEnumNames;
				bImpersonateProperties = Context->bImpersonateProperties;
				bIsLoadingToPropertyBagObject = Context->bIsLoadingToPropertyBagObject;
				bIsLoadingToUnknownPropertyTree = Context->bIsLoadingToUnknownPropertyTree;

				Context->bTrackSerializedPropertyPath = false;
				Context->bTrackInitializedProperties = false;
				Context->bTrackSerializedProperties = false;
				Context->bTrackUnknownProperties = false;
				Context->bTrackUnknownEnumNames = false;
				Context->bImpersonateProperties = false;
				Context->bIsLoadingToPropertyBagObject = false;
				Context->bIsLoadingToUnknownPropertyTree = false;
			}
		}

		~FFreeStructSerializationScope()
		{
			if (Context)
			{
				Context->SerializedPropertyPath = MoveTemp(SerializedPropertyPath);
				Context->bTrackSerializedPropertyPath = bTrackSerializedPropertyPath;
				Context->bTrackInitializedProperties = bTrackInitializedProperties;
				Context->bTrackSerializedProperties = bTrackSerializedProperties;
				Context->bTrackUnknownProperties = bTrackUnknownProperties;
				Context->bTrackUnknownEnumNames = bTrackUnknownEnumNames;
				Context->bImpersonateProperties = bImpersonateProperties;
				Context->bIsLoadingToPropertyBagObject = bIsLoadingToPropertyBagObject;
				Context->bIsLoadingToUnknownPropertyTree = bIsLoadingToUnknownPropertyTree;
			}
			if (bRestoreChain)
			{
				Ar.SetSerializedPropertyChain(SerializedPropertyChain.GetPtrOrNull(), SerializedProperty);
			}
		}

		FArchive& Ar;
		FProperty* SerializedProperty;
		TOptional<FArchiveSerializedPropertyChain> SerializedPropertyChain;
		FUObjectSerializeContext* Context;
		bool bRestoreChain = false;
		UE::FPropertyPathName SerializedPropertyPath;
		bool bTrackSerializedPropertyPath = false;
		bool bTrackInitializedProperties = false;
		bool bTrackSerializedProperties = false;
		bool bTrackUnknownProperties = false;
		bool bTrackUnknownEnumNames = false;
		bool bImpersonateProperties = false;
		bool bIsLoadingToPropertyBagObject = false;
		bool bIsLoadingToUnknownPropertyTree = false;
	};

	/** Turns overridable serialization off, and restores it on exit. */
	struct FDisableOverridableSerializationScope
	{
		UE_NONCOPYABLE(FDisableOverridableSerializationScope);

		FDisableOverridableSerializationScope()
		{
			if (FOverridableSerializationLogic::IsEnabled())
			{
				bWasEnabled = true;
				SavedOverriddenProperties = FOverridableSerializationLogic::GetOverriddenProperties();
				FOverridableSerializationLogic::Disable();
			}
		}

		~FDisableOverridableSerializationScope()
		{
			if (bWasEnabled)
			{
				FOverridableSerializationLogic::Enable(SavedOverriddenProperties);
			}
		}

		FOverriddenPropertySet* SavedOverriddenProperties = nullptr;
		bool bWasEnabled = false;
	};

	/** First in the stream, so a reader follows the writer. A saved format never changes: a new layout appends a value. */
	enum class EFreeStructFormat : uint8
	{
		/** The root operation, then the whole value, without sub property operations. */
		Whole,
		/** The root operation, then the overridden properties as tags. */
		TaggedDelta,
		/** The root operation, then the native serializer's whole value when the root is overridden (Replace). */
		Native,

		Count
	};

	/** Serializes Data whole, outside overridable serialization. Its properties go on the object's chain, which no override lookup walks. */
	static void SerializeWhole(FStructuredArchive::FSlot Slot, UScriptStruct* Struct, void* Data)
	{
		FFreeStructSerializationScope IsolationScope(Slot.GetUnderlyingArchive(), /*bStartNewChain*/false);
		FDisableOverridableSerializationScope DisableScope;
		Struct->SerializeItem(Slot, Data, /*Defaults*/nullptr);
	}

	/** Serializes the operations of a set without an owner, as SerializeOverriddenProperties does for an object's. Loading replaces them. */
	static void SerializeOperations(FStructuredArchive::FSlot Slot, FOverriddenPropertySet& Overrides)
	{
		FFreeStructSerializationScope IsolationScope(Slot.GetUnderlyingArchive(), /*bStartNewChain*/false);
		FDisableOverridableSerializationScope DisableScope;
		if (Slot.GetUnderlyingArchive().IsLoading())
		{
			Overrides.Reset();
		}
		FOverriddenPropertyNode::StaticStruct()->SerializeItem(Slot, &Overrides.GetRootOverriddenPropertyNode(), /*Defaults*/nullptr);
	}
} // UE::OverridableManager::Private

bool FOverridableManager::SerializeStruct(FStructuredArchive::FSlot Slot, TNotNull<const UScriptStruct*> Struct, TNotNull<void*> Data, const void* Defaults, FOverriddenPropertySet& Overrides)
{
	using namespace UE::OverridableManager::Private;

	FArchive& Ar = Slot.GetUnderlyingArchive();
	// SerializeItem is not const, though it leaves the type as it is
	UScriptStruct* MutableStruct = const_cast<UScriptStruct*>(NotNullGet(Struct));

	// A struct without an owner cannot own a subobject: saving one is an error. The value is still written, so the stream stays aligned.
	if (Ar.IsSaving() && !Ar.IsTransacting() && !Ar.IsObjectReferenceCollector() && !Overrides.GetOwner())
	{
		if (const UObject* SubObject = FindInstancedSubObject(Struct, Data))
		{
			ensureMsgf(false, TEXT("%hs: %s holds the instanced subobject %s; a struct without an owner cannot save subobjects."),
				__FUNCTION__, *Struct->GetName(), *SubObject->GetPathName());
			Ar.SetError();
		}
	}

	// Archives whose writer and reader always agree get the plain value
	if (!(Ar.IsSaving() || Ar.IsLoading()) || Ar.IsTextFormat() || Ar.UseUnversionedPropertySerialization() || Ar.WantBinaryPropertySerialization() || Ar.IsTransacting())
	{
		// Duplication (unversioned) and transactions also carry the operations, as UObject::Serialize does for an object's: the reader's
		// set would otherwise keep its own, and lose the overrides of a duplicate or disagree with an undone value
		const bool bWithOperations = (Ar.IsSaving() || Ar.IsLoading()) && !Ar.IsTextFormat() && !Ar.IsCooking() && !Ar.IsLoadingFromCookedPackage()
			&& (Ar.UseUnversionedPropertySerialization() || Ar.IsTransacting()) && !Overrides.GetOwner();
		if (bWithOperations)
		{
			FStructuredArchive::FRecord Record = Slot.EnterRecord();
			SerializeWhole(Record.EnterField(TEXT("Value")), MutableStruct, Data);
			SerializeOperations(Record.EnterField(TEXT("Operations")), Overrides);
		}
		else
		{
			SerializeWhole(Slot, MutableStruct, Data);
		}
		return false;
	}

	FStructuredArchive::FRecord Record = Slot.EnterRecord();

	const bool bOwnerless = ensureMsgf(!Overrides.GetOwner(), TEXT("%hs: the override set of a struct must have no owner."), __FUNCTION__);
	// A natively serialized struct has no tags: it is written whole
	const bool bNative = Struct->UseNativeSerialization();

	// Loading starts from Defaults, so a stream that cannot be applied leaves the value of Defaults without operations
	auto LoadDefaults = [&]()
	{
		if (Defaults)
		{
			Struct->CopyScriptStruct(Data, Defaults);
		}
		else
		{
			Struct->ClearScriptStruct(Data);
		}
		if (bOwnerless)
		{
			Overrides.Reset();
		}
	};

	// Operations travel in tags, which only delta serialization writes. The delta's size is patched in after it, which needs Tell and Seek.
	// A persistent reference collector (the package harvester) cannot Tell but must see what the save writes: the names and objects of
	// the delta's operations, such as a removed map key. Its stream is not read back, so it gets the delta without the size.
	EFreeStructFormat Format = EFreeStructFormat::Whole;
	const bool bCollectsForSave = Ar.IsObjectReferenceCollector() && Ar.IsPersistent();
	if (Ar.IsSaving() && bOwnerless && Ar.DoDelta() && (Ar.Tell() != INDEX_NONE || bCollectsForSave))
	{
		// Depends on the data (instanced struct payloads, container elements), so an edit can turn it off
		if (SupportsFreeStructDelta(Struct, Data))
		{
			Format = bNative ? EFreeStructFormat::Native : EFreeStructFormat::TaggedDelta;
		}
		else
		{
			UE_LOGF(LogSerialization, Log, "%hs: %ls is immutable, or holds instanced subobjects or external objects: it is written whole.", __FUNCTION__, *Struct->GetName());
		}
	}
	Record << SA_VALUE(TEXT("Format"), Format);
	if (!ensureMsgf(Format < EFreeStructFormat::Count, TEXT("%hs: unknown format %d."), __FUNCTION__, static_cast<int32>(Format)))
	{
		Ar.SetError();
		if (Ar.IsLoading())
		{
			LoadDefaults();
		}
		return false;
	}

	if (Format == EFreeStructFormat::Whole)
	{
		EOverriddenPropertyOperation RootOperation = Overrides.GetRootOverriddenPropertyNode().GetOperation();
		if (Ar.IsSaving() && !bOwnerless)
		{
			// An owned set does not describe the struct: its value is the instance's own
			RootOperation = EOverriddenPropertyOperation::Replace;
		}
		Record << SA_VALUE(TEXT("OverridableOperation"), RootOperation);
		if (Ar.IsSaving())
		{
			SerializeWhole(Record.EnterField(TEXT("Value")), MutableStruct, Data);
		}
		else if (RootOperation == EOverriddenPropertyOperation::None)
		{
			// Not overridden: the value is that of Defaults, as in a delta without operations, except for the always overridden properties,
			// which never inherit. Only the struct's own properties, as for objects.
			SerializeWhole(Record.EnterField(TEXT("Value")), MutableStruct, Data);
			TArray<const FProperty*, TInlineAllocator<4>> AlwaysOverridden;
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				if (It->HasAnyPropertyFlags(CPF_ExperimentalAlwaysOverriden))
				{
					AlwaysOverridden.Add(*It);
				}
			}
			if (AlwaysOverridden.IsEmpty())
			{
				LoadDefaults();
			}
			else
			{
				FStructOnScope Read(Struct);
				Struct->CopyScriptStruct(Read.GetStructMemory(), Data);
				LoadDefaults();
				for (const FProperty* Property : AlwaysOverridden)
				{
					Property->CopyCompleteValue_InContainer(Data, Read.GetStructMemory());
				}
			}
		}
		else
		{
			// Properties the stream does not hold (added since the save) keep the value of Defaults, as in a delta
			LoadDefaults();
			SerializeWhole(Record.EnterField(TEXT("Value")), MutableStruct, Data);
			if (bOwnerless)
			{
				// The sub property operations are not in the stream: a Modified root owns its whole value
				Overrides.GetRootOverriddenPropertyNode().SetOperation(EOverriddenPropertyOperation::Replace);
			}
		}
		return false;
	}

	// The struct's defaults, when there are no Defaults
	TOptional<FStructOnScope> DefaultInstance;
	if (!Defaults)
	{
		DefaultInstance.Emplace(Struct);
		Defaults = DefaultInstance->GetStructMemory();
	}

	// The size lets a reader that cannot apply the delta skip it
	const int64 SizeOffset = Ar.Tell();
	int64 Size = 0;
	Record << SA_VALUE(TEXT("Size"), Size);
	const int64 Start = Ar.Tell();
	if (Ar.IsLoading())
	{
		// Bounds Start + Size by the archive's size, or by the largest offset when it does not know it, without overflowing
		const int64 TotalSize = Ar.TotalSize();
		const int64 MaxEnd = TotalSize < 0 ? MAX_int64 : TotalSize;
		if (!ensureMsgf(Size >= 0 && Size <= MaxEnd - Start, TEXT("%hs: invalid size %lld at offset %lld of %lld."), __FUNCTION__, Size, Start, TotalSize))
		{
			Ar.SetError();
			LoadDefaults();
			return false;
		}
		// The writer only wrote a delta for data it supports, and tags record how each property was written (overridable logic, external
		// objects): only a change of the type's serialization invalidates the delta
		if (!bOwnerless || bNative != (Format == EFreeStructFormat::Native) || (Struct->StructFlags & STRUCT_Immutable))
		{
			UE_LOGF(LogSerialization, Warning, "%hs: skipped the overrides of %ls in %ls: the struct no longer supports them, or changed between native and tagged serialization.",
				__FUNCTION__, *Struct->GetName(), *Ar.GetArchiveName());
			Ar.Seek(Start + Size);
			LoadDefaults();
			return false;
		}
	}

	// A native struct is written whole when overridden, and not at all otherwise
	EOverriddenPropertyOperation RootOperation = Overrides.GetRootOverriddenPropertyNode().GetOperation();
	if (Ar.IsSaving() && bNative && RootOperation != EOverriddenPropertyOperation::None)
	{
		RootOperation = EOverriddenPropertyOperation::Replace;
	}
	Record << SA_VALUE(TEXT("OverridableOperation"), RootOperation);

	FOverriddenPropertySet NativeOverrides;
	FOverriddenPropertySet* ScopeOverrides = &Overrides;
	if (Ar.IsLoading())
	{
		LoadDefaults();
		// A root Modified is restored by its sub properties, and stays None when none of them is overridden
		if (RootOperation != EOverriddenPropertyOperation::None && RootOperation != EOverriddenPropertyOperation::Modified)
		{
			Overrides.GetRootOverriddenPropertyNode().SetOperation(RootOperation);
		}
	}
	else if (bNative)
	{
		// In case the native serializer falls back to tags, every property must be written
		NativeOverrides.GetRootOverriddenPropertyNode().SetOperation(EOverriddenPropertyOperation::Replace);
		ScopeOverrides = &NativeOverrides;
	}

	if (!bNative || RootOperation != EOverriddenPropertyOperation::None)
	{
		FFreeStructSerializationScope IsolationScope(Ar, /*bStartNewChain*/true);
		FEnableOverridableSerializationScope OverridableScope(/*bEnableOverridableSerialization*/true, ScopeOverrides);
		MutableStruct->SerializeItem(Record.EnterField(TEXT("Properties")), Data, Defaults);
	}

	const int64 End = Ar.Tell();
	if (Ar.IsSaving())
	{
		if (SizeOffset != INDEX_NONE)
		{
			Size = End - Start;
			Ar.Seek(SizeOffset);
			Ar << Size;
			Ar.Seek(End);
		}
	}
	else if (End != Start + Size || Ar.IsError())
	{
		// A misread delta may be half applied: the value of Defaults replaces it
		if (End != Start + Size)
		{
			UE_LOGF(LogSerialization, Warning, "%hs: read %lld bytes of the overrides of %ls in %ls, out of %lld.", __FUNCTION__, End - Start, *Struct->GetName(), *Ar.GetArchiveName(), Size);
			Ar.Seek(Start + Size);
		}
		LoadDefaults();
		return false;
	}

	return !Ar.IsError();
}
#endif // WITH_EDITORONLY_DATA
