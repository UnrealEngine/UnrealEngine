// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "FieldNotificationDelegate.h"
#include "FieldNotificationId.h"
#include "IFieldNotificationClassDescriptor.h"
#include "INotifyFieldValueChanged.h"

#include "FieldNotifyDataAsset.generated.h"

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
#if WITH_EDITOR
	UMG_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject Interface

private:
	// Name-keyed storage for field-notify listeners observing this asset.
	UE::FieldNotification::FFieldMulticastDelegate NotifyDelegates;
};
