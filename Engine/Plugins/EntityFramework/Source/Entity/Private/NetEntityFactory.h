// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Iris/ReplicationSystem/NetObjectFactory.h"

#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "Iris/Core/NetObjectReference.h"
#include "Misc/NotNull.h"

#include "NetEntityFactory.generated.h"

class UBaseVerseSubobject;

namespace verse
{
	class entity;
}

namespace UE::Net
{

class FNetBitStreamReader;
class FNetBitStreamWriter;

/** Owning-field access carried by a creation header so the client mirrors the server, including on a re-add of a stable subobject. */
struct FNetSubobjectAccessOverride
{
	/** Only Public and EpicInternal fit in one bit, so any other level sends no override and the client keeps its authored access (SOL-10638). */
	bool bHasOverride = false;
	bool bIsEpicInternal = false;

	void FillFrom(TNotNull<const UBaseVerseSubobject*> Subobject);
	void Serialize(FNetBitStreamWriter* Writer) const;
	void Deserialize(FNetBitStreamReader* Reader);
	void ApplyTo(TNotNull<UBaseVerseSubobject*> Subobject) const;
	FString ToString() const;
};

class FNetEntityCreationHeader : public FNetObjectCreationHeader
{
public:

	// Option A: For stable entities

	bool bIsStableEntity = false;

	/** Send it's full pathname so it can be found by name on the client */
	FNetObjectReference StableEntityReference;

	/** Does this stable entity have a different parent then it's Outer */
	bool bHasDifferentParentFromOuter = false;

	// Option B: For dynamic entities

	/** Send the reference to it's parent so we can correctly attach it */
	FNetObjectReference ParentEntity;

	/** Send the entity class if it doesn't use the basic one */
	bool bUseDefaultEntityClass = true;
	FNetObjectReference EntityClassReference;

	/** Send the list of component classes that should not exists on the entity */
	TArray<FNetObjectReference> ComponentClassesRemoved;

	/** Unique name to apply on the client. When None the client will use the auto-generated name. */
	FName EntityName;

	// Common to both

	/** The owning field's access on the server, sent for stable and dynamic entities alike. */
	FNetSubobjectAccessOverride AccessOverride;

	virtual FString ToString() const override;
};

} // end namespace UE::Net

UCLASS()
class UNetEntityFactory : public UNetObjectFactory
{
	GENERATED_BODY()

public:

	static FName GetFactoryName();

public:

	virtual FInstantiateResult InstantiateReplicatedObjectFromHeader(const FInstantiateContext& Context, const UE::Net::FNetObjectCreationHeader* Header) override;

	virtual void PostInstantiation(const FPostInstantiationContext& Context) override;

	virtual void PostInit(const FPostInitContext& Context) override;
	virtual void PostInitSubObjects(const FPostInitSubObjectsContext& Context) override;

	virtual void SubObjectCreatedFromReplication(UE::Net::FNetRefHandle RootObject, UE::Net::FNetRefHandle SubObjectCreated) override;

	virtual void DetachedFromReplication(const FDetachContext& Context, const TOptional<FSubObjectDetachContext>& SubObjectContext)  override;

	virtual TOptional<FWorldInfoData> GetWorldInfo(const FWorldInfoContext& Context) const override;

protected:
	virtual void FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) override;

	virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndFillHeader(UE::Net::FNetRefHandle Handle) override;
	virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndDeserializeHeader(const UE::Net::FCreationHeaderContext& Context) override;

	virtual bool SerializeHeader(const UE::Net::FCreationHeaderContext& Context, const UE::Net::FNetObjectCreationHeader* Header)  override;

	virtual void OnPostReceiveUpdate() override;

private:

	verse::entity* FindParentEntity(const FInstantiateContext& Context, const UE::Net::FNetObjectReference& ParentReference, FInstantiateResult& OutErrorResult) const;

private:

	struct FDetachRequest
	{
		TWeakObjectPtr<verse::entity> Entity;
		UE::Net::EDetachReason Reason = UE::Net::EDetachReason::Stopped;
		bool bFullyDestroy = false;
	};
	TArray<FDetachRequest> EntitiesScheduleForRemoval;
};