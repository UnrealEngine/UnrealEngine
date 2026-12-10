// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Blueprint/FieldNotifyDataAsset.h"

#include "Containers/Ticker.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookEvents.h"
#include "UMGPrivate.h"
#include "UObject/PackageReload.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FieldNotifyDataAsset)

#if WITH_EDITOR
namespace UE::FieldNotifyDataAsset::Private
{
	FDelegateHandle PackageReloadedHandle;

	// Reloaded parents collected after reference fix-up, pushed to their children once the old copies are collected.
	TArray<TWeakObjectPtr<UFieldNotifyDataAsset>> ReloadedParentAssets;

	// Children whose parent was not serialized yet during their PostLoad, keyed by that parent. Loading runs on the game thread.
	TMultiMap<TWeakObjectPtr<UFieldNotifyDataAsset>, TWeakObjectPtr<UFieldNotifyDataAsset>>& GetChildrenAwaitingParentLoad()
	{
		static TMultiMap<TWeakObjectPtr<UFieldNotifyDataAsset>, TWeakObjectPtr<UFieldNotifyDataAsset>> ChildrenAwaitingParentLoad;
		return ChildrenAwaitingParentLoad;
	}

	// PostLoad cannot run script or dirty packages, so these follow-ups wait for the core ticker, which fires from the
	// engine tick outside PostLoad routing. Commandlets have no editor to notify and the cooker never pumps the ticker.
	void RunAfterPostLoad(UFieldNotifyDataAsset* Asset, TFunction<void(UFieldNotifyDataAsset&)> Work)
	{
		if (IsRunningCommandlet())
		{
			return;
		}

		TWeakObjectPtr<UFieldNotifyDataAsset> WeakAsset(Asset);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakAsset, Work = MoveTemp(Work)](float)
		{
			UFieldNotifyDataAsset* StrongAsset = WeakAsset.Get();
			if (StrongAsset == nullptr)
			{
				return false;
			}

			// A blocking load inside another tick can still be routing PostLoad, so retry next tick.
			if (FUObjectThreadContext::Get().IsRoutingPostLoad)
			{
				return true;
			}

			Work(*StrongAsset);
			return false;
		}));
	}
}
#endif

void UFieldNotifyDataAsset::FFieldNotificationClassDescriptor::ForEachField(const UClass* Class, TFunctionRef<bool(UE::FieldNotification::FFieldId)> Callback) const
{
	// Expose every Blueprint-visible property as a notifiable field. The bit number
	// is positional and only needs to be stable; matching is by name in the delegate.
	int32 FieldIndex = 0;
	for (TFieldIterator<FProperty> PropertyIt(Class); PropertyIt; ++PropertyIt)
	{
		if (PropertyIt->HasAnyPropertyFlags(CPF_BlueprintVisible))
		{
			if (!Callback(UE::FieldNotification::FFieldId(PropertyIt->GetFName(), FieldIndex)))
			{
				return;
			}
			++FieldIndex;
		}
	}
}

FDelegateHandle UFieldNotifyDataAsset::AddFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FFieldValueChangedDelegate InNewDelegate)
{
	return NotifyDelegates.Add(this, InFieldId, MoveTemp(InNewDelegate));
}

bool UFieldNotifyDataAsset::RemoveFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FDelegateHandle InHandle)
{
	return NotifyDelegates.RemoveFrom(this, InFieldId, InHandle).bRemoved;
}

int32 UFieldNotifyDataAsset::RemoveAllFieldValueChangedDelegates(FDelegateUserObjectConst InUserObject)
{
	return NotifyDelegates.RemoveAll(this, InUserObject).RemoveCount;
}

int32 UFieldNotifyDataAsset::RemoveAllFieldValueChangedDelegates(UE::FieldNotification::FFieldId InFieldId, FDelegateUserObjectConst InUserObject)
{
	return NotifyDelegates.RemoveAll(this, InFieldId, InUserObject).RemoveCount;
}

const UE::FieldNotification::IClassDescriptor& UFieldNotifyDataAsset::GetFieldNotificationDescriptor() const
{
	static FFieldNotificationClassDescriptor Local;
	return Local;
}

void UFieldNotifyDataAsset::BroadcastFieldValueChanged(UE::FieldNotification::FFieldId InFieldId)
{
	NotifyDelegates.Broadcast(this, InFieldId);
}

void UFieldNotifyDataAsset::K2_BroadcastFieldValueChanged(FFieldNotificationId FieldId)
{
	const UE::FieldNotification::FFieldId Field = GetFieldNotificationDescriptor().GetField(GetClass(), FieldId.GetFieldName());
	if (Field.IsValid())
	{
		BroadcastFieldValueChanged(Field);
	}
}

void UFieldNotifyDataAsset::BroadcastAllFieldValuesChanged()
{
	GetFieldNotificationDescriptor().ForEachField(GetClass(), [this](UE::FieldNotification::FFieldId FieldId)
	{
		BroadcastFieldValueChanged(FieldId);
		return true;
	});
}

void UFieldNotifyDataAsset::PostInitProperties()
{
	Super::PostInitProperties();

#if WITH_EDITOR
	// The class default object owns the reload hook, as USkeleton does, so no editor module needs to know this class.
	if (HasAnyFlags(RF_ClassDefaultObject) && GetClass() == StaticClass())
	{
		UE::FieldNotifyDataAsset::Private::PackageReloadedHandle = FCoreUObjectDelegates::OnPackageReloaded.AddStatic(&UFieldNotifyDataAsset::HandlePackageReloaded);
	}
#endif
}

void UFieldNotifyDataAsset::BeginDestroy()
{
#if WITH_EDITOR
	if (HasAnyFlags(RF_ClassDefaultObject) && GetClass() == StaticClass())
	{
		FCoreUObjectDelegates::OnPackageReloaded.Remove(UE::FieldNotifyDataAsset::Private::PackageReloadedHandle);
	}
#endif

	Super::BeginDestroy();
}

void UFieldNotifyDataAsset::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
	RemapRenamedOverrides();

	// Separate submits can save a cycle or a mismatched class that no single edit allowed. As with a circular
	// material instance parent, the saved link stays and is ignored by every sync, so load order cannot matter.
	if (ParentAsset && !IsValidParent(ParentAsset))
	{
		const bool bClassMismatch = !GetClass()->IsChildOf(ParentAsset->GetClass());
		UE_LOGF(LogUMG, Warning, "'%ls' ignores its parent '%ls' because %ls. Pick a valid parent to inherit again.", *GetPathName(), *ParentAsset->GetPathName(),
			bClassMismatch ? TEXT("the parent must be the same class or a parent class of this asset's class") : TEXT("the parent inherits from this asset, which would form a cycle"));
	}
	else if (ParentAsset && ParentAsset->HasAnyFlags(RF_NeedLoad))
	{
		// A parent that never finishes loading leaves a dead entry, so dead entries are pruned as new ones arrive.
		TMultiMap<TWeakObjectPtr<UFieldNotifyDataAsset>, TWeakObjectPtr<UFieldNotifyDataAsset>>& ChildrenAwaitingParentLoad = UE::FieldNotifyDataAsset::Private::GetChildrenAwaitingParentLoad();
		for (auto EntryIt = ChildrenAwaitingParentLoad.CreateIterator(); EntryIt; ++EntryIt)
		{
			if (!EntryIt.Key().IsValid() || !EntryIt.Value().IsValid())
			{
				EntryIt.RemoveCurrent();
			}
		}
		ChildrenAwaitingParentLoad.Add(ParentAsset, this);
	}
	else if (ParentAsset)
	{
		// The parent can finish loading after this asset. Sync it from its own parent first.
		ParentAsset->ConditionalPostLoad();
		CopyInheritedValuesFromParent();
	}

	// One walk from this parent syncs every waiting child, and descendants that copied a waiting child's saved values.
	// Their hooks run on the next tick, once PostLoad routing ends.
	if (UE::FieldNotifyDataAsset::Private::GetChildrenAwaitingParentLoad().Remove(this) > 0)
	{
		PropagateToLoadedChildren(true);
	}
#endif
}

#if WITH_EDITOR
void UFieldNotifyDataAsset::PreEditChange(FProperty* PropertyAboutToChange)
{
	Super::PreEditChange(PropertyAboutToChange);

	if (PropertyAboutToChange && PropertyAboutToChange->GetFName() == GET_MEMBER_NAME_CHECKED(UFieldNotifyDataAsset, ParentAsset))
	{
		PreviousParentAsset = ParentAsset;
	}
}

void UFieldNotifyDataAsset::OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext)
{
	Super::OnCookEvent(CookEvent, CookContext);

	// Children are not resaved when a parent changes, so the parent's package must trigger a recook of this one.
	if (CookEvent == UE::Cook::ECookEvent::PlatformCookDependencies && CookContext.IsCooking() && ParentAsset && ParentAsset->GetPackage() != GetPackage())
	{
		CookContext.AddLoadBuildDependency(UE::Cook::FCookDependency::TransitiveBuild(ParentAsset->GetPackage()->GetFName()));
	}
}

void UFieldNotifyDataAsset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName MemberPropertyName = PropertyChangedEvent.GetMemberPropertyName();
	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UFieldNotifyDataAsset, ParentAsset))
	{
		ApplyParentAssetChange(PreviousParentAsset.Get());
		PreviousParentAsset.Reset();
	}
	else if (MemberPropertyName.IsNone())
	{
		// Undo, reference replacement and other code send no property, and may have repointed the parent.
		// As with material instance parameters, only explicit overrides keep their value. The rest resync.
		// Only a pick is rejected; a saved link that is invalid stays in place and is ignored by the sync.
		SyncFromParent();
	}
	else if (HasValidParent() && PropertyChangedEvent.MemberProperty && CanInheritProperty(*PropertyChangedEvent.MemberProperty) && ParentAsset->GetClass()->IsChildOf(PropertyChangedEvent.MemberProperty->GetOwnerClass()) && !IsPropertyOverridden(MemberPropertyName))
	{
		AddOverride(MemberPropertyName);
	}

	// An edit can change any number of dependent properties (subclasses may derive values from
	// the edited one), so broadcast every field so listeners re-read all bindings and any
	// design-time preview refreshes. Editor-only cost.
	BroadcastAllFieldValuesChanged();

	// Children catch up once a drag ends, so scrubbing a slider does not rescan every asset each tick. Every committed
	// edit pushes, because a subclass may derive inheritable values from a property that is not inheritable itself.
	if ((PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive) == 0)
	{
		PropagateToLoadedChildren();
	}
}

bool UFieldNotifyDataAsset::CanInheritProperty(const FProperty& Property)
{
	// Blueprint variables without Instance Editable still show on data assets, so DisableEditOnInstance is not excluded.
	// Transient values are derived per asset, and instanced subobjects are owned per asset.
	return Property.HasAllPropertyFlags(CPF_Edit | CPF_BlueprintVisible)
		&& !Property.HasAnyPropertyFlags(CPF_EditConst | CPF_Transient | CPF_InstancedReference | CPF_ContainsInstancedReference);
}

FName UFieldNotifyDataAsset::GetParentAssetPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UFieldNotifyDataAsset, ParentAsset);
}

UFieldNotifyDataAsset* UFieldNotifyDataAsset::GetParentAsset() const
{
	return ParentAsset;
}

bool UFieldNotifyDataAsset::HasValidParent() const
{
	return ParentAsset && IsValidParent(ParentAsset);
}

void UFieldNotifyDataAsset::SetParentAsset(UFieldNotifyDataAsset* NewParentAsset)
{
	UFieldNotifyDataAsset* CurrentParentAsset = ParentAsset;
	Modify();
	ParentAsset = NewParentAsset;
	ApplyParentAssetChange(CurrentParentAsset);
	PropagateToLoadedChildren();
}

bool UFieldNotifyDataAsset::IsPropertyOverridden(FName PropertyName) const
{
	return !FindOverrideKey(PropertyName).IsNone();
}

void UFieldNotifyDataAsset::SetPropertyOverridden(FName PropertyName, bool bOverridden)
{
	if (!bOverridden)
	{
		ResetPropertyToParent(PropertyName);
		return;
	}

	if (!IsPropertyOverridden(PropertyName))
	{
		Modify();
		AddOverride(PropertyName);
	}
}

void UFieldNotifyDataAsset::ResetPropertyToParent(FName PropertyName)
{
	const FName OverrideKey = FindOverrideKey(PropertyName);
	if (OverrideKey.IsNone())
	{
		return;
	}

	Modify();
	OverriddenProperties.Remove(OverrideKey);

	const TArray<FName> ChangedPropertyNames = CopyInheritedValuesFromParent();
	if (!ChangedPropertyNames.IsEmpty())
	{
		PostParentValuesSynced(ChangedPropertyNames);
		PropagateToLoadedChildren();
	}
}

void UFieldNotifyDataAsset::PostParentValuesSynced(TConstArrayView<FName> ChangedPropertyNames)
{
	const UE::FieldNotification::IClassDescriptor& Descriptor = GetFieldNotificationDescriptor();
	for (const FName PropertyName : ChangedPropertyNames)
	{
		const UE::FieldNotification::FFieldId FieldId = Descriptor.GetField(GetClass(), PropertyName);
		if (FieldId.IsValid())
		{
			BroadcastFieldValueChanged(FieldId);
		}
	}
}

bool UFieldNotifyDataAsset::ShouldFilterParentAsset(const FAssetData& AssetData) const
{
	if (AssetData.GetSoftObjectPath() == FSoftObjectPath(this))
	{
		return true;
	}

	// Compare class paths up this asset's own class chain, which is always loaded. Asking the asset data for its class
	// returns null for an unloaded Blueprint class, and filtering on that let unrelated assets through.
	// The walk stops at this base class, so assets of plain engine bases such as UDataAsset are never offered.
	for (const UClass* Class = GetClass(); Class != nullptr && Class->IsChildOf(UFieldNotifyDataAsset::StaticClass()); Class = Class->GetSuperClass())
	{
		if (Class->GetClassPathName() == AssetData.AssetClassPath)
		{
			return false;
		}
	}
	return true;
}

bool UFieldNotifyDataAsset::IsValidParent(const UFieldNotifyDataAsset* Candidate) const
{
	if (Candidate == nullptr || !GetClass()->IsChildOf(Candidate->GetClass()))
	{
		return false;
	}

	// Only a cycle through this asset makes the parent invalid. A cycle higher up is cleared by those ancestors' own PostLoad.
	TSet<const UFieldNotifyDataAsset*> VisitedAncestors;
	for (const UFieldNotifyDataAsset* Ancestor = Candidate; Ancestor != nullptr; Ancestor = Ancestor->ParentAsset)
	{
		if (Ancestor == this)
		{
			return false;
		}

		bool bAlreadyVisited = false;
		VisitedAncestors.Add(Ancestor, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			break;
		}
	}
	return true;
}

void UFieldNotifyDataAsset::ApplyParentAssetChange(UFieldNotifyDataAsset* FallbackParentAsset)
{
	if (ParentAsset && !IsValidParent(ParentAsset))
	{
		const bool bKeepsFallback = IsValidParent(FallbackParentAsset);
		const bool bClassMismatch = !GetClass()->IsChildOf(ParentAsset->GetClass());
		UE_LOGF(LogUMG, Warning, "'%ls' cannot use '%ls' as its parent because %ls, so it %ls.", *GetPathName(), *ParentAsset->GetPathName(),
			bClassMismatch ? TEXT("the parent must be the same class or a parent class of this asset's class") : TEXT("the parent inherits from this asset, which would form a cycle"),
			bKeepsFallback ? TEXT("keeps its current parent") : TEXT("has no parent"));
		ParentAsset = bKeepsFallback ? FallbackParentAsset : nullptr;
	}

	SyncFromParent();
}

void UFieldNotifyDataAsset::SyncFromParent()
{
	const TArray<FName> ChangedPropertyNames = CopyInheritedValuesFromParent();
	if (!ChangedPropertyNames.IsEmpty())
	{
		PostParentValuesSynced(ChangedPropertyNames);
	}
}

TArray<FName> UFieldNotifyDataAsset::CopyInheritedValuesFromParent()
{
	TArray<FName> ChangedPropertyNames;

	// A saved cycle or class mismatch is ignored here rather than repaired, so no sync path depends on load order.
	if (!HasValidParent())
	{
		return ChangedPropertyNames;
	}

	const UClass* ParentClass = ParentAsset->GetClass();
	for (TFieldIterator<FProperty> PropertyIt(GetClass()); PropertyIt; ++PropertyIt)
	{
		const FProperty* Property = *PropertyIt;
		if (!CanInheritProperty(*Property) || !ParentClass->IsChildOf(Property->GetOwnerClass()) || IsPropertyOverridden(Property->GetFName()))
		{
			continue;
		}

		if (IsPropertyValueIdentical(*Property, this, ParentAsset))
		{
			continue;
		}

		// The child keeps its own value, but overrides stay explicit: this runs during load and inside the parent's
		// transaction, where recording one on the child could be neither transacted nor saved.
		if (ReferencesObjectInsidePackage(*Property, ParentAsset, ParentAsset->GetPackage()))
		{
			// Every later sync reaches this branch again, so the warning is logged once per property.
			bool bAlreadyWarned = false;
			WarnedInPackageProperties.Add(Property->GetFName(), &bAlreadyWarned);
			if (!bAlreadyWarned)
			{
				UE_LOGF(LogUMG, Warning, "'%ls' keeps its own '%ls' because the parent's value is an object inside the parent's package. Override the property to stop this warning.", *GetPathName(), *Property->GetName());
			}
			continue;
		}

		Property->CopyCompleteValue_InContainer(this, ParentAsset);
		ChangedPropertyNames.Add(Property->GetFName());
	}
	return ChangedPropertyNames;
}

bool UFieldNotifyDataAsset::IsPropertyValueIdentical(const FProperty& Property, const void* ContainerA, const void* ContainerB)
{
	// Identical_InContainer compares one element, so fixed-size arrays check each one.
	for (int32 ArrayIndex = 0; ArrayIndex < Property.ArrayDim; ++ArrayIndex)
	{
		if (!Property.Identical_InContainer(ContainerA, ContainerB, ArrayIndex))
		{
			return false;
		}
	}
	return true;
}

bool UFieldNotifyDataAsset::ReferencesObjectInsidePackage(const FProperty& Property, const void* Container, const UPackage* Package)
{
	// Copying a pointer to an object owned by the parent's package would tie the child's saved data to that package.
	// Nested references inside structs and containers are not checked; data asset tokens normally reference standalone assets.
	const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&Property);
	if (ObjectProperty == nullptr)
	{
		return false;
	}

	for (int32 ArrayIndex = 0; ArrayIndex < Property.ArrayDim; ++ArrayIndex)
	{
		const UObject* ReferencedObject = ObjectProperty->GetObjectPropertyValue_InContainer(Container, ArrayIndex);
		if (ReferencedObject && ReferencedObject->GetPackage() == Package && !ReferencedObject->IsAsset())
		{
			return true;
		}
	}
	return false;
}

void UFieldNotifyDataAsset::AddOverride(FName PropertyName)
{
	const FGuid PropertyGuid = GetClass()->FindPropertyGuidFromName(PropertyName);

	// A renamed variable's entry can still sit under this name, so move it to the renamed property first.
	const FGuid* StoredGuid = OverriddenProperties.Find(PropertyName);
	if (StoredGuid && StoredGuid->IsValid() && *StoredGuid != PropertyGuid)
	{
		const FGuid RenamedGuid = *StoredGuid;
		const FName RenamedName = GetClass()->FindPropertyNameFromGuid(RenamedGuid);
		if (!RenamedName.IsNone() && RenamedName != PropertyName)
		{
			OverriddenProperties.Add(RenamedName, RenamedGuid);
		}
	}

	OverriddenProperties.Add(PropertyName, PropertyGuid);
}

FName UFieldNotifyDataAsset::FindOverrideKey(FName PropertyName) const
{
	const FGuid PropertyGuid = GetClass()->FindPropertyGuidFromName(PropertyName);

	// A new variable can reuse a renamed variable's old name, so the guid must agree too.
	if (const FGuid* StoredGuid = OverriddenProperties.Find(PropertyName))
	{
		if (!StoredGuid->IsValid() || !PropertyGuid.IsValid() || *StoredGuid == PropertyGuid)
		{
			return PropertyName;
		}
	}

	// A renamed Blueprint variable keeps its guid, so match on that when the stored name is stale.
	if (PropertyGuid.IsValid())
	{
		if (const FName* StaleName = OverriddenProperties.FindKey(PropertyGuid))
		{
			return *StaleName;
		}
	}
	return NAME_None;
}

void UFieldNotifyDataAsset::RemapRenamedOverrides()
{
	// Entries whose guid still resolves go first, so a deleted variable's entry never displaces a live one under the same name.
	TMap<FName, FGuid> RemappedOverrides;
	RemappedOverrides.Reserve(OverriddenProperties.Num());
	TArray<TPair<FName, FGuid>> UnresolvedOverrides;
	for (const TPair<FName, FGuid>& Override : OverriddenProperties)
	{
		const FName CurrentName = Override.Value.IsValid() ? GetClass()->FindPropertyNameFromGuid(Override.Value) : NAME_None;
		if (CurrentName.IsNone())
		{
			UnresolvedOverrides.Add(Override);
		}
		else
		{
			RemappedOverrides.Add(CurrentName, Override.Value);
		}
	}

	for (const TPair<FName, FGuid>& Override : UnresolvedOverrides)
	{
		if (!RemappedOverrides.Contains(Override.Key))
		{
			RemappedOverrides.Add(Override.Key, Override.Value);
		}
	}
	OverriddenProperties = MoveTemp(RemappedOverrides);
}

void UFieldNotifyDataAsset::PropagateToLoadedChildren(bool bDeferNotify)
{
	// Children are not dirtied. Their saved copies refresh on their next load.
	// Descendants are always this class or a subclass, so one scan of this class's loaded assets per committed edit finds them all.
	TArray<UObject*> LoadedAssets;
	GetObjectsOfClass(GetClass(), LoadedAssets, true, RF_ClassDefaultObject, EInternalObjectFlags::Garbage);

	TMultiMap<const UFieldNotifyDataAsset*, UFieldNotifyDataAsset*> ChildrenByParent;
	for (UObject* LoadedAsset : LoadedAssets)
	{
		UFieldNotifyDataAsset* Asset = CastChecked<UFieldNotifyDataAsset>(LoadedAsset);

		// Assets that are still loading sync from their parent in their own PostLoad. Class defaults are never children.
		if (Asset->ParentAsset && !Asset->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad | RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			ChildrenByParent.Add(Asset->ParentAsset, Asset);
		}
	}

	TArray<const UFieldNotifyDataAsset*> PendingParents = { this };
	TSet<const UFieldNotifyDataAsset*> VisitedParents = { this };
	while (!PendingParents.IsEmpty())
	{
		const UFieldNotifyDataAsset* Parent = PendingParents.Pop();
		for (TMultiMap<const UFieldNotifyDataAsset*, UFieldNotifyDataAsset*>::TConstKeyIterator ChildIt(ChildrenByParent, Parent); ChildIt; ++ChildIt)
		{
			UFieldNotifyDataAsset* Child = ChildIt.Value();
			const TArray<FName> ChangedPropertyNames = Child->CopyInheritedValuesFromParent();
			if (ChangedPropertyNames.IsEmpty())
			{
				continue;
			}

			// PostLoad cannot run script, and the hook may, so the load walk runs it on the next tick.
			if (bDeferNotify)
			{
				UE::FieldNotifyDataAsset::Private::RunAfterPostLoad(Child, [ChangedPropertyNames](UFieldNotifyDataAsset& Asset)
				{
					Asset.PostParentValuesSynced(ChangedPropertyNames);
				});
			}
			else
			{
				Child->PostParentValuesSynced(ChangedPropertyNames);
			}

			bool bAlreadyVisited = false;
			VisitedParents.Add(Child, &bAlreadyVisited);
			if (!bAlreadyVisited)
			{
				PendingParents.Add(Child);
			}
		}
	}
}

void UFieldNotifyDataAsset::HandlePackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
{
	// Children point at the reloaded parent only after fix-up, and the old copies must be gone before the walk.
	TArray<TWeakObjectPtr<UFieldNotifyDataAsset>>& ReloadedParentAssets = UE::FieldNotifyDataAsset::Private::ReloadedParentAssets;
	if (Phase == EPackageReloadPhase::PostPackageFixup && Event != nullptr)
	{
		for (const TPair<UObject*, UObject*>& RepointedObject : Event->GetRepointedObjects())
		{
			// Class defaults and archetypes are never anyone's parent, so they skip the scan.
			UFieldNotifyDataAsset* ReloadedAsset = Cast<UFieldNotifyDataAsset>(RepointedObject.Value);
			if (ReloadedAsset && !ReloadedAsset->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
			{
				ReloadedParentAssets.AddUnique(ReloadedAsset);
			}
		}
	}
	else if (Phase == EPackageReloadPhase::PostBatchPostGC)
	{
		for (const TWeakObjectPtr<UFieldNotifyDataAsset>& WeakReloadedAsset : ReloadedParentAssets)
		{
			if (UFieldNotifyDataAsset* ReloadedAsset = WeakReloadedAsset.Get())
			{
				ReloadedAsset->PropagateToLoadedChildren();
			}
		}
		ReloadedParentAssets.Reset();
	}
}
#endif // WITH_EDITOR
