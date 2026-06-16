// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetSimulationTagRegistry.h"
#include "MassNetTypes.h"
#include "Mass/EntityElementTypes.h"
#include "UObject/Class.h"

FMassNetSimulationTagRegistry& FMassNetSimulationTagRegistry::Get()
{
	static FMassNetSimulationTagRegistry Instance;
	return Instance;
}

void FMassNetSimulationTagRegistry::Register(const UScriptStruct* TagType)
{
	if (TagType == nullptr)
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[SimTagRegistry] Register: null TagType - ignored."));
		return;
	}

	if (!TagType->IsChildOf(FMassTag::StaticStruct()))
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[SimTagRegistry] Register: '%s' is not a FMassTag descendant - ignored. "
				 "Only FMassTag-derived types are valid: removing a non-tag entity element via "
				 "RemoveCompositionFromEntity has different semantics and is almost never what "
				 "callers want.")
			, *TagType->GetName());
		return;
	}

	if (Tags.Contains(TagType))
	{
		return;
	}

	Tags.Add(TagType);
	++Generation;

	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[SimTagRegistry] Registered simulation tag '%s' (total: %d).")
		, *TagType->GetName(), Tags.Num());
}

void FMassNetSimulationTagRegistry::Unregister(const UScriptStruct* TagType)
{
	if (TagType && Tags.Remove(TagType) > 0)
	{
		++Generation;

		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[SimTagRegistry] Unregistered simulation tag '%s' (total: %d).")
			, *TagType->GetName(), Tags.Num());
	}
}

bool FMassNetSimulationTagRegistry::IsRegistered(const UScriptStruct* TagType) const
{
	return TagType != nullptr && Tags.Contains(TagType);
}
