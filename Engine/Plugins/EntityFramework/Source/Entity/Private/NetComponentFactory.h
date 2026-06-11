// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Net/Iris/ReplicationSystem/NetSubObjectFactory.h"

#include "NetComponentFactory.generated.h"

namespace UE::Net
{

class FNetStaticComponentCreationHeader : public FNetStaticSubObjectCreationHeader
{
public:

	// No extra parameters needed for now.
	
	virtual FString ToString() const override;

private:

	typedef FNetStaticSubObjectCreationHeader Super;
};

class FNetDynamicComponentCreationHeader : public FNetDynamicSubObjectCreationHeader
{
public:

	// No extra parameters needed for now.

	virtual FString ToString() const override;

private:

	typedef FNetDynamicSubObjectCreationHeader Super;
};


} // end namespace UE::Net

UCLASS()
class UNetComponentFactory : public UNetSubObjectFactory
{
	GENERATED_BODY()

public:

	static FName GetFactoryName();

	virtual FInstantiateResult InstantiateReplicatedObjectFromHeader(const FInstantiateContext& Context, const UE::Net::FNetObjectCreationHeader* Header) override;

	virtual void DetachedFromReplication(const FDetachContext& Context, const TOptional<FSubObjectDetachContext>& SubObjectContext)  override;

protected:

	virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndFillHeader(UE::Net::FNetRefHandle Handle) override;
	virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndDeserializeHeader(const UE::Net::FCreationHeaderContext& Context) override;
};