// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Streaming/EntityInitializer.h"
#include "Entity.h"
#include "Misc/NotNull.h"

class FEntityInitializerIncremental : public IEntityInitializer
{
public:
	FEntityInitializerIncremental(const FParams& InParams, TArray<TNotNull<verse::entity*>>& InEntities);

	//~Begin IEntityInitializer interface
	virtual bool Update(const UE::FTimeout& InTimeout) override;
	//~End IEntityInitializer interface

private:
	TArray<TNotNull<verse::entity*>>& Entities;
	int32 EntityIndex;
};