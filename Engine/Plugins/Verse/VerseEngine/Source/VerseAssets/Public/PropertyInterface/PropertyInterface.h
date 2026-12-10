// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/BlueprintGeneratedClass.h"
#include "FieldNotificationDeclaration.h"
#include "FieldNotificationDelegate.h"
#include "IFieldNotificationClassDescriptor.h"
#include "INotifyFieldValueChanged.h"

#include "PropertyInterface.generated.h"

#define UE_API VERSEASSETS_API

/**
 * Base class for the UE5 property_interface object instance.
 */
UCLASS(Abstract, MinimalAPI, meta = (MVVMAllowedContextCreationType = "Manual|Resolver"))
class UPropertyInterface : public UObject, public INotifyFieldValueChanged
{
	GENERATED_BODY()

public:
	struct FFieldNotificationClassDescriptor : public ::UE::FieldNotification::IClassDescriptor
	{
		virtual void ForEachField(const UClass* Class, TFunctionRef<bool(UE::FieldNotification::FFieldId FielId)> Callback) const override;
	};

public:
	//~ Begin INotifyFieldValueChanged Interface
	VERSEASSETS_API virtual FDelegateHandle AddFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FFieldValueChangedDelegate InNewDelegate) override final;
	VERSEASSETS_API virtual bool RemoveFieldValueChangedDelegate(UE::FieldNotification::FFieldId InFieldId, FDelegateHandle InHandle) override final;
	VERSEASSETS_API virtual int32 RemoveAllFieldValueChangedDelegates(FDelegateUserObjectConst InUserObject) override final;
	VERSEASSETS_API virtual int32 RemoveAllFieldValueChangedDelegates(UE::FieldNotification::FFieldId InFieldId, FDelegateUserObjectConst InUserObject) override final;
	VERSEASSETS_API virtual const UE::FieldNotification::IClassDescriptor& GetFieldNotificationDescriptor() const override;
	VERSEASSETS_API virtual void BroadcastFieldValueChanged(UE::FieldNotification::FFieldId InFieldId) override;
	//~ End INotifyFieldValueChanged Interface

private:
	UE::FieldNotification::FFieldMulticastDelegate Delegates;
};

/**
 * Property type to help generates the asset metadata tag
 */
UENUM()
enum class EPropertyInterface_VariableType : uint8
{
	Boolean = 0,
	Integer,
	Floating,
	String,
	Message,
	Asset,
	Structure,
	Object,
	Event,
	Unset
};

USTRUCT()
struct FPropertyInterface_EventParameter
{
	GENERATED_BODY()

	UPROPERTY()
	EPropertyInterface_VariableType Type = EPropertyInterface_VariableType::Unset;
};

/**
 * Struct to help generates the asset metadata tag
 */
USTRUCT()
struct FPropertyInterface_VariableTag
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;
	UPROPERTY()
	FName InternalName;
	UPROPERTY()
	FName FullyQualifiedName;
	UPROPERTY()
	FString Description;
	UPROPERTY()
	EPropertyInterface_VariableType Type = EPropertyInterface_VariableType::Unset;
	UPROPERTY()
	FString TypeUE5Class; // asset of UTexture2D, or struct of FVector2D
	UPROPERTY()
	FName VisibilityAccess{ TEXT("<public>") };
	UPROPERTY()
	FName WriteAccess;
	UPROPERTY()
	FString DefaultValue;
	UPROPERTY()
	FString Tooltip;
	UPROPERTY()
	bool bDefaultValueSet = false;
	UPROPERTY()
	bool bIsArray = false;
	UPROPERTY()
	bool bIsConst = false;
	UPROPERTY()
	bool bIsSubscribable = false;
	UPROPERTY()
	bool bIsOwnedByInterface = false;
	UPROPERTY()
	TArray<FPropertyInterface_EventParameter> EventParameters;
};

USTRUCT()
struct FPropertyInterface_VariableProperties
{
	GENERATED_BODY()

	UPROPERTY()
	bool BooleanProperty = false;
	UPROPERTY()
	int64 IntegerProperty = 0;
	UPROPERTY()
	double FloatingProperty = 0.0;
	UPROPERTY()
	FString StringProperty;
	UPROPERTY()
	FText MessageProperty;
	UPROPERTY()
	TSoftObjectPtr<UObject> AssetProperty;
	UPROPERTY()
	TObjectPtr<UObject> ObjectProperty;
};

/**
 * The generated class for a UE5 property_interface.
 */
UCLASS(MinimalAPI)
class UPropertyInterfaceGeneratedClass : public UBlueprintGeneratedClass
{
	GENERATED_BODY()

public:
	static UE_API FLazyName PropertyInterfaceVariableAssetRegistryTag;
	static UE_API const FName MD_HasDefaultValue;
	static UE_API const FName MD_IsSubscribable;
	UE_API FAssetRegistryTag GetPropertiesAssetRegistryTag() const;
	UE_API virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;
};

#undef UE_API
