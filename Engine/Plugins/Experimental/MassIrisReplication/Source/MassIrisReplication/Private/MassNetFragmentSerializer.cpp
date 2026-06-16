// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassNetFragmentSerializer.h"
#include "MassNetTypes.h"
#include "UObject/Class.h"

FMassNetFragmentSerializerRegistry& FMassNetFragmentSerializerRegistry::Get()
{
	static FMassNetFragmentSerializerRegistry Instance;
	return Instance;
}

void FMassNetFragmentSerializerRegistry::Register(const UScriptStruct* FragmentType, const IMassNetFragmentSerializer* Serializer)
{
	if (FragmentType == nullptr || Serializer == nullptr)
	{
		UE_LOG(LogMassIrisReplication, Warning
			, TEXT("[Registry] Register: null FragmentType or Serializer - ignored."));
		return;
	}

	if (const IMassNetFragmentSerializer* const* Existing = Serializers.Find(FragmentType))
	{
		if (*Existing != Serializer)
		{
			UE_LOG(LogMassIrisReplication, Warning
				, TEXT("[Registry] Re-registering serializer for fragment '%s' (was %p, now %p). Last writer wins.")
				, *FragmentType->GetName(), *Existing, Serializer);
		}
	}

	Serializers.Add(FragmentType, Serializer);

	UE_LOG(LogMassIrisReplication, Log
		, TEXT("[Registry] Registered custom serializer for fragment '%s' (slot=%u bytes, version=%s).")
		, *FragmentType->GetName(), Serializer->GetSlotSize(), *Serializer->GetVersionTag().ToString());
}

void FMassNetFragmentSerializerRegistry::Unregister(const UScriptStruct* FragmentType)
{
	if (FragmentType && Serializers.Remove(FragmentType) > 0)
	{
		UE_LOG(LogMassIrisReplication, Log
			, TEXT("[Registry] Unregistered custom serializer for fragment '%s'.")
			, *FragmentType->GetName());
	}
}

const IMassNetFragmentSerializer* FMassNetFragmentSerializerRegistry::Find(const UScriptStruct* FragmentType) const
{
	if (FragmentType == nullptr)
	{
		return nullptr;
	}
	if (const IMassNetFragmentSerializer* const* Found = Serializers.Find(FragmentType))
	{
		return *Found;
	}
	return nullptr;
}
