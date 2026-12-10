// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/DataAsset.h"
#include "FieldNotificationDelegate.h"
#include "FieldNotificationId.h"
#include "IFieldNotificationClassDescriptor.h"
#include "INotifyFieldValueChanged.h"
#include "Misc/Guid.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_EDITOR
#include "AssetRegistry/AssetData.h"
#endif

#include "FieldNotifyDataAsset.generated.h"

class FPackageReloadedEvent;
enum class EPackageReloadPhase : uint8;

/**
 * Data asset whose Blueprint-visible properties are all observable through field notifies.
 *
 * Subclass (typically in Blueprint) and add properties - every Blueprint-visible property is
 * exposed as a notifiable field with no per-property FieldNotify flag, because a data asset is
 * leaf data and each property is observable state by definition. That lets MVVM, or any
 * INotifyFieldValueChanged listener, bind to and observe asset properties directly - including
 * a path binding such as ViewModel.Asset.SomeProperty - because the binding's leaf lives on a
 * real notify source. In the editor, any property edit broadcasts every field so bound widgets
 * refresh live with no per-property or per-widget wiring.
 */
UCLASS(MinimalAPI, Abstract, BlueprintType, Blueprintable)
class UFieldNotifyDataAsset : public UDataAsset, public INotifyFieldValueChanged
{
	GENERATED_BODY()

public:
	// Treats every Blueprint-visible property on the class (including properties added by
	// Blueprint subclasses) as a notifiable field, so none of them need a FieldNotify flag
	// to be observable.
	struct FFieldNotificationClassDescriptor : public ::UE::FieldNotification::IClassDescriptor
	{
		UMG_API virtual void ForEachField(const UClass* Class, TFunctionRef<bool(::UE::FieldNotification::FFieldId FieldId)> Callback) const override;
	};

	//~ Begin INotifyFieldValueChanged Interface
	UMG_API virtual FDelegateHandle AddFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FFieldValueChangedDelegate InNewDelegate) override final;
	UMG_API virtual bool RemoveFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FDelegateHandle InHandle) override final;
	UMG_API virtual int32 RemoveAllFieldValueChangedDelegates(FDelegateUserObjectConst InUserObject) override final;
	UMG_API virtual int32 RemoveAllFieldValueChangedDelegates(UE::FieldNotification::FFieldId InFieldId, FDelegateUserObjectConst InUserObject) override final;
	UMG_API virtual const UE::FieldNotification::IClassDescriptor& GetFieldNotificationDescriptor() const override;
	UMG_API virtual void BroadcastFieldValueChanged(UE::FieldNotification::FFieldId InFieldId) override;
	//~ End INotifyFieldValueChanged Interface

	/** Broadcasts a single field so listeners re-read any binding on it. Unlike viewmodels,
	 *  properties here carry no FieldNotify flag, so Blueprint setters do not auto-broadcast;
	 *  call this after changing a property at runtime. */
	UFUNCTION(BlueprintCallable, Category = "FieldNotify", meta = (DisplayName = "Broadcast Field Value Changed", ScriptName = "BroadcastFieldValueChanged"))
	UMG_API void K2_BroadcastFieldValueChanged(FFieldNotificationId FieldId);

	/** Broadcasts every notifiable field so listeners re-read all bindings on this asset. */
	UFUNCTION(BlueprintCallable, Category = "FieldNotify")
	UMG_API void BroadcastAllFieldValuesChanged();

	//~ Begin UObject Interface
	UMG_API virtual void PostInitProperties() override;
	UMG_API virtual void BeginDestroy() override;
	UMG_API virtual void PostLoad() override;
#if WITH_EDITOR
	UMG_API virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	UMG_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UMG_API virtual void OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) override;
#endif
	//~ End UObject Interface

#if WITH_EDITOR
	/** True for properties a child asset copies from its parent unless it overrides them.
	 *  Requires Blueprint visibility, matching the notifiable fields, so editable C++-only properties are not inherited. */
	UMG_API static bool CanInheritProperty(const FProperty& Property);

	/** Compares a property between two containers, including every element of a fixed-size array. */
	UMG_API static bool IsPropertyValueIdentical(const FProperty& Property, const void* ContainerA, const void* ContainerB);

	UMG_API static FName GetParentAssetPropertyName();
	UMG_API UFieldNotifyDataAsset* GetParentAsset() const;

	/** False when the saved parent is an incompatible class or forms a cycle; such a link is kept but ignored. */
	UMG_API bool HasValidParent() const;

	/** Rejects a parent of an unrelated class or one that would form a cycle. */
	UMG_API void SetParentAsset(UFieldNotifyDataAsset* NewParentAsset);

	UMG_API bool IsPropertyOverridden(FName PropertyName) const;

	/** Turning an override on keeps the current value; turning it off copies the parent's value back.
	 *  Code must call this or send PostEditChangeProperty for the property, or the parent's value wins on the next sync. */
	UMG_API void SetPropertyOverridden(FName PropertyName, bool bOverridden);

	/** Drops the override on a property and copies the parent's value back. */
	UMG_API void ResetPropertyToParent(FName PropertyName);
#endif

protected:
#if WITH_EDITOR
	/** Called after a parent sync changes values here, from an editor edit or from a parent that finished loading after this asset
	 *  (a package import cycle). The load case runs on the next tick, so script may run, and never runs in commandlets. */
	UMG_API virtual void PostParentValuesSynced(TConstArrayView<FName> ChangedPropertyNames);
#endif

private:
#if WITH_EDITOR
	UFUNCTION()
	bool ShouldFilterParentAsset(const FAssetData& AssetData) const;

	bool IsValidParent(const UFieldNotifyDataAsset* Candidate) const;
	static bool ReferencesObjectInsidePackage(const FProperty& Property, const void* Container, const UPackage* Package);

	// Copies this asset's values into loaded descendants that inherit them. Load already syncs children.
	void PropagateToLoadedChildren(bool bDeferNotify = false);
	static void HandlePackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event);
	void ApplyParentAssetChange(UFieldNotifyDataAsset* FallbackParentAsset);
	void SyncFromParent();
	TArray<FName> CopyInheritedValuesFromParent();
	void AddOverride(FName PropertyName);
	FName FindOverrideKey(FName PropertyName) const;
	void RemapRenamedOverrides();

	// Restored when a details panel pick is rejected.
	TWeakObjectPtr<UFieldNotifyDataAsset> PreviousParentAsset;

	// Properties already reported as kept because the parent's value lives inside the parent's package.
	TSet<FName> WarnedInPackageProperties;
#endif

#if WITH_EDITORONLY_DATA
	/** Asset this one inherits values from. Properties not overridden here track the parent.
	 *  Instance only: a class default parent would reach every instance that never saved its own. */
	UPROPERTY(EditInstanceOnly, Category = "Inheritance", meta = (GetAssetFilter = "ShouldFilterParentAsset"))
	TObjectPtr<UFieldNotifyDataAsset> ParentAsset;

	// Properties edited on this asset while it had a parent, which keep their own value. Like a material instance,
	// assigning a parent replaces values that are not overridden. The guid tracks renamed Blueprint variables.
	UPROPERTY()
	TMap<FName, FGuid> OverriddenProperties;
#endif

	// Name-keyed storage for field-notify listeners observing this asset.
	UE::FieldNotification::FFieldMulticastDelegate NotifyDelegates;
};
