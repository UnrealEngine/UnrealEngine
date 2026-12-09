// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Net/Iris/ReplicationSystem/NetSubObjectFactory.h"
#include "NetEntityFactory.h"

#include "NetComponentFactory.generated.h"

namespace UE::Net
{

class FNetStaticComponentCreationHeader : public FNetStaticSubObjectCreationHeader
{
public:

	/** The owning field's access on the server; a stable component already exists on the client, so this is the only way a re-add reaches it. */
	FNetSubobjectAccessOverride AccessOverride;

	virtual bool Serialize(const FCreationHeaderContext& Context) const override;
	virtual bool Deserialize(const FCreationHeaderContext& Context) override;
	virtual FString ToString() const override;

private:

	typedef FNetStaticSubObjectCreationHeader Super;
};

class FNetDynamicComponentCreationHeader : public FNetDynamicSubObjectCreationHeader
{
public:

	/** The owning field's access on the server. */
	FNetSubobjectAccessOverride AccessOverride;

	virtual bool Serialize(const FCreationHeaderContext& Context) const override;
	virtual bool Deserialize(const FCreationHeaderContext& Context) override;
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