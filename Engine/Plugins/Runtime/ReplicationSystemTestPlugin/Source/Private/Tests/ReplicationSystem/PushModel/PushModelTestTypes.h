// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tests/ReplicationSystem/ReplicatedTestObject.h"
#include "Iris/ReplicationState/IrisFastArraySerializer.h"
#include "PushModelTestTypes.generated.h"

USTRUCT()
struct FTestPushModelStruct
{
	GENERATED_BODY()

	UPROPERTY()
	int32 IntValue = 0;

	UPROPERTY()
	TObjectPtr<UObject> ObjectRef = nullptr;
};

/**
 * Fully push based object. Members are public so that tests can modify them without marking them dirty.
 * Set* functions assign and mark dirty, Mark* functions only mark dirty.
 */
UCLASS()
class UTestPushModelObject : public UReplicatedTestObject
{
	GENERATED_BODY()

public:
	virtual void RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags) override;

	void SetIntA(int32 Value);
	void MarkIntADirty();

	void SetIntB(int32 Value);
	void MarkIntBDirty();

	void SetFloatA(float Value);
	void MarkFloatADirty();

	void SetColorA(const FLinearColor& Value);

	void SetStructA(const FTestPushModelStruct& Value);
	void MarkStructADirty();

	void SetIntArray(const TArray<int32>& Value);
	void MarkIntArrayDirty();

	void SetStaticArrayElement(int32 Index, int8 Value);
	void MarkStaticArrayElementDirty(int32 Index);
	void MarkStaticArrayDirty();

	void SetRawObjectRef(UObject* Value);
	void MarkRawObjectRefDirty();

	void SetWeakObjectRef(UObject* Value);
	void MarkWeakObjectRefDirty();

	UPROPERTY(Transient, Replicated)
	int32 IntA = 0;

	UPROPERTY(Transient, Replicated)
	int32 IntB = 0;

	UPROPERTY(Transient, Replicated)
	float FloatA = 0.0f;

	UPROPERTY(Transient, Replicated)
	FLinearColor ColorA = FLinearColor::Black;

	UPROPERTY(Transient, Replicated)
	FTestPushModelStruct StructA;

	UPROPERTY(Transient, Replicated)
	TArray<int32> IntArray;

	UPROPERTY(Transient, Replicated)
	int8 StaticArray[4];

	UPROPERTY(Transient, Replicated)
	TObjectPtr<UObject> RawObjectRef = nullptr;

	UPROPERTY(Transient, Replicated)
	TWeakObjectPtr<UObject> WeakObjectRef;

	TArray<UE::Net::FReplicationFragment*> ReplicationFragments;
};

/** Object with a single replication state mixing push based and non push based members. */
UCLASS()
class UTestPushModelMixedObject : public UReplicatedTestObject
{
	GENERATED_BODY()

public:
	virtual void RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags) override;

	void SetPushInt(int32 Value);
	void MarkPushIntDirty();

	void SetPushObjectRef(UObject* Value);
	void MarkPushObjectRefDirty();

	UPROPERTY(Transient, Replicated)
	int32 PushInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 NonPushInt = 0;

	UPROPERTY(Transient, Replicated)
	TObjectPtr<UObject> PushObjectRef = nullptr;

	UPROPERTY(Transient, Replicated)
	TObjectPtr<UObject> NonPushObjectRef = nullptr;

	TArray<UE::Net::FReplicationFragment*> ReplicationFragments;
};

/** Fully push based object with conditional members. */
UCLASS()
class UTestPushModelConditionalsObject : public UReplicatedTestObject
{
	GENERATED_BODY()

public:
	virtual void RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags) override;

	void SetNoneInt(int32 Value);
	void SetOwnerOnlyInt(int32 Value);
	void SetSkipOwnerInt(int32 Value);
	void SetCustomInt(int32 Value);
	void SetInitialOnlyInt(int32 Value);

	void SetCustomIntConditionActive(bool bActive);

	UPROPERTY(Transient, Replicated)
	int32 NoneInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 OwnerOnlyInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 SkipOwnerInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 CustomInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 InitialOnlyInt = 0;

	UPROPERTY(Transient, Replicated)
	int32 InitialOrOwnerInt = 0;

	TArray<UE::Net::FReplicationFragment*> ReplicationFragments;
};

USTRUCT()
struct FTestPushModelFastArrayItem : public FFastArraySerializerItem
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Value = 0;

	UPROPERTY()
	TObjectPtr<UObject> ObjectRef;
};

/** Native Iris fast array. */
USTRUCT()
struct FTestPushModelNativeFastArray : public FIrisFastArraySerializer
{
	GENERATED_BODY()

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParams)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FTestPushModelFastArrayItem, FTestPushModelNativeFastArray>(Items, DeltaParams, *this);
	}

	/** Adds an item and marks it dirty through FIrisFastArraySerializer. */
	void AddItem(int32 Value, UObject* ObjectRef = nullptr);

	/** Adds an item and marks it dirty through FFastArraySerializer, which only reaches the push model. */
	void AddItemThroughBaseSerializer(int32 Value);

	UPROPERTY()
	TArray<FTestPushModelFastArrayItem> Items;
};

template<>
struct TStructOpsTypeTraits<FTestPushModelNativeFastArray> : public TStructOpsTypeTraitsBase2<FTestPushModelNativeFastArray>
{
	enum
	{
		WithNetDeltaSerializer = true,
	};
};

/** Fast array with the same items as FTestPushModelNativeFastArray. */
USTRUCT()
struct FTestPushModelFastArray : public FFastArraySerializer
{
	GENERATED_BODY()

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParams)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FTestPushModelFastArrayItem, FTestPushModelFastArray>(Items, DeltaParams, *this);
	}

	void AddItem(int32 Value, UObject* ObjectRef = nullptr);

	UPROPERTY()
	TArray<FTestPushModelFastArrayItem> Items;
};

template<>
struct TStructOpsTypeTraits<FTestPushModelFastArray> : public TStructOpsTypeTraitsBase2<FTestPushModelFastArray>
{
	enum
	{
		WithNetDeltaSerializer = true,
	};
};

/** Object with push based native Iris fast arrays, one without and one with a lifetime condition. */
UCLASS()
class UTestPushModelNativeFastArrayObject : public UReplicatedTestObject
{
	GENERATED_BODY()

public:
	virtual void RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags) override;

	UPROPERTY(Transient, Replicated)
	FTestPushModelNativeFastArray FastArray;

	UPROPERTY(Transient, Replicated)
	FTestPushModelNativeFastArray ConditionalFastArray;
};

/** Object with a push based fast array. */
UCLASS()
class UTestPushModelFastArrayObject : public UReplicatedTestObject
{
	GENERATED_BODY()

public:
	virtual void RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags) override;

	UPROPERTY(Transient, Replicated)
	FTestPushModelFastArray FastArray;
};
