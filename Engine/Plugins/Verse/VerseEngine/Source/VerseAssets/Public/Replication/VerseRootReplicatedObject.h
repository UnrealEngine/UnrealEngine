// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Net/Core/PushModel/PushModelMacros.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectAdapter.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectFactory.h"

#include "VerseRootReplicatedObject.generated.h"

class FLifetimeProperty;

#define UE_API VERSEASSETS_API

// UCLASS base for native Verse objects that replicate as isolated root objects, relevant only while a referencer links them.
UCLASS(MinimalAPI)
class UVerseRootReplicatedObject : public UObject, public INetRootObjectFactoryExtension
{
	GENERATED_BODY()
	REPLICATED_BASE_CLASS(UVerseRootReplicatedObject)

public:
	UE_API virtual void BeginDestroy() override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UE_API virtual void RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags) override;
	virtual bool IsSupportedForNetworking() const override { return true; }

	UE_API virtual void CreateReplicationLink(const UObject* RootObject);
	UE_API virtual void RemoveReplicationLink(const UObject* RootObject);

	// INetRootObjectFactoryExtension
	UE_API virtual void FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const override;

protected:
	virtual bool IsReplicatedAsRootObject() const { return true; }

private:
	void InitNetAdapter();

	UE::Net::FNetRootObjectAdapter NetAdapter;
};

#undef UE_API
