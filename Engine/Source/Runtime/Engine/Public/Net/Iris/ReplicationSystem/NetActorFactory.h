// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Iris/ReplicationSystem/NetObjectFactory.h"

#if UE_WITH_IRIS
#include "Iris/Core/NetObjectReference.h"
#endif

#include "NetActorFactory.generated.h"

namespace UE::Net::Private
{
	enum class EActorNetSpawnInfoFlags : uint32;
}


namespace UE::Net
{

#if UE_WITH_IRIS

/**
 * Header information to be able to tell if its a dynamic or static header
 */
class FBaseActorNetCreationHeader : public FNetObjectCreationHeader
{
public:
	virtual bool IsDynamic() const = 0;

	TArray<uint8> CustomCreationData;
	uint16 CustomCreationDataBitCount = 0;
};

/**
 * Header information representing static actors
 */
class FStaticActorNetCreationHeader : public FBaseActorNetCreationHeader
{
public:

	virtual bool IsDynamic() const
	{
		return false;
	}

	FNetObjectReference ObjectReference;
	
	bool Serialize(const FCreationHeaderContext& Context) const;
	bool Deserialize(const FCreationHeaderContext& Context);

	ENGINE_API virtual FString ToString() const override;
};


/**
 * Header information representing dynamic actors
 */
class FDynamicActorNetCreationHeader : public FBaseActorNetCreationHeader
{
public:

	virtual bool IsDynamic() const override
	{ 
		return true;
	}

	ENGINE_API virtual FString ToString() const override;

	struct FActorNetSpawnInfo
	{
		FActorNetSpawnInfo()
		: Location(EForceInit::ForceInitToZero)
		, Rotation(EForceInit::ForceInitToZero)
		, Scale(FVector::OneVector)
		, Velocity(EForceInit::ForceInitToZero)
		{}

		FVector Location;
		FRotator Rotation;
		FVector Scale;
		FVector Velocity;
	};

	FActorNetSpawnInfo SpawnInfo;

	FNetObjectReference ArchetypeReference;
	FNetObjectReference LevelReference; // Only when bUsePersistentLevel is false
	
	bool bUsePersistentLevel = false;
	bool bIsPreRegistered = false;

	bool Serialize(const FCreationHeaderContext& Context, UE::Net::Private::EActorNetSpawnInfoFlags SpawnFlags, const FActorNetSpawnInfo& DefaultSpawnInfo) const;
	bool Deserialize(const FCreationHeaderContext& Context, const FActorNetSpawnInfo& DefaultSpawnInfo);
};

#endif // UE_WITH_IRIS

} // end namespace UE::Net

/**
 * Responsible for creating headers allowing remote factories to spawn replicated actors
 */
UCLASS(MinimalAPI)
class UNetActorFactory : public UNetObjectFactory
{
	GENERATED_BODY()

#if UE_WITH_IRIS

public:

	ENGINE_API static FName GetFactoryName();

public:

	ENGINE_API virtual void OnInit() override;

	ENGINE_API virtual FInstantiateResult InstantiateReplicatedObjectFromHeader(const FInstantiateContext& Context, const UE::Net::FNetObjectCreationHeader* Header) override;

	ENGINE_API virtual void PostInstantiation(const FPostInstantiationContext& Context) override;

	ENGINE_API virtual void PostInit(const FPostInitContext& Context) override;

	ENGINE_API virtual void SubObjectCreatedFromReplication(UE::Net::FNetRefHandle RootObject, UE::Net::FNetRefHandle SubObjectCreated) override;

	ENGINE_API virtual void DestroyReplicatedObject(const FDestroyedContext& Context) override;

	ENGINE_API virtual TOptional<FWorldInfoData> GetWorldInfo(const FWorldInfoContext& Context) const override;

	ENGINE_API virtual float GetPollFrequency(UE::Net::FNetRefHandle RootObjectHandle, UObject* RootObjectInstance) override;

protected:

	ENGINE_API virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndFillHeader(UE::Net::FNetRefHandle Handle) override;
	ENGINE_API virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndDeserializeHeader(const UE::Net::FCreationHeaderContext& Context) override;

	ENGINE_API virtual bool SerializeHeader(const UE::Net::FCreationHeaderContext& Context, const UE::Net::FNetObjectCreationHeader* Header)  override;

private:

	/** Cache of the spawn info flags created from the net.QuantizeActor cvars */
	UE::Net::Private::EActorNetSpawnInfoFlags SpawnInfoFlags;

	const UE::Net::FDynamicActorNetCreationHeader::FActorNetSpawnInfo DefaultSpawnInfo;

#endif // UE_WITH_IRIS
};



