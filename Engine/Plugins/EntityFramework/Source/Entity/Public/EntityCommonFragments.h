// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/ArchetypeCompositionTypes.h"
#include "EntityCommonFragments.generated.h"

namespace verse {
	class entity;
}

USTRUCT()
struct FVerseEntityFragment : public FMassFragment
{
	GENERATED_BODY()

	FVerseEntityFragment() = default;
	FVerseEntityFragment(verse::entity* InEntity);

	UObject* GetEntity() const;
	void SetEntity(verse::entity* InEntity);

public:
	UPROPERTY(Transient)
	TWeakObjectPtr<UObject> Entity = nullptr;
};