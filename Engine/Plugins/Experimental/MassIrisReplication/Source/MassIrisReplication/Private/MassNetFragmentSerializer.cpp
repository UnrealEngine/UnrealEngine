// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetFragmentSerializer.h"
#include "MassNetTypes.h"
#include "HAL/IConsoleManager.h"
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
		UE_LOGF(LogMassIrisReplication, Warning
			, "[Registry] Register: null FragmentType or Serializer - ignored.");
		return;
	}

	if (const IMassNetFragmentSerializer* const* Existing = Serializers.Find(FragmentType))
	{
		if (*Existing != Serializer)
		{
			UE_LOGF(LogMassIrisReplication, Warning
				, "[Registry] Re-registering serializer for fragment '%ls' (was %p, now %p). Last writer wins."
				, *FragmentType->GetName(), *Existing, Serializer);
		}
	}

	Serializers.Add(FragmentType, Serializer);

	UE_LOGF(LogMassIrisReplication, Log
		, "[Registry] Registered custom serializer for fragment '%ls' (slot=%u bytes, version=%ls)."
		, *FragmentType->GetName(), Serializer->GetSlotSize(), *Serializer->GetVersionTag().ToString());
}

void FMassNetFragmentSerializerRegistry::Unregister(const UScriptStruct* FragmentType)
{
	if (FragmentType && Serializers.Remove(FragmentType) > 0)
	{
		if (UObjectInitialized() && !IsEngineExitRequested())
		{
			UE_LOGF(LogMassIrisReplication, Log
				, "[Registry] Unregistered custom serializer for fragment '%ls'."
				, *FragmentType->GetName());
		}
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

void FMassNetFragmentSerializerRegistry::ForEach(TFunctionRef<void(const UScriptStruct& FragmentType, const IMassNetFragmentSerializer& Serializer)> Visitor) const
{
	for (const TPair<const UScriptStruct*, const IMassNetFragmentSerializer*>& Pair : Serializers)
	{
		Visitor(*Pair.Key, *Pair.Value);
	}
}

namespace UE::MassNetFragmentSerializer::Private
{
	static void LogRegisteredSerializers()
	{
		struct FRow
		{
			FString FragmentPath;
			uint32 SlotSize = 0;
			FName VersionTag;
		};

		TArray<FRow> Rows;
		FMassNetFragmentSerializerRegistry::Get().ForEach(
			[&Rows](const UScriptStruct& FragmentType, const IMassNetFragmentSerializer& Serializer)
			{
				Rows.Add({ FragmentType.GetPathName(), Serializer.GetSlotSize(), Serializer.GetVersionTag() });
			});
		Rows.Sort([](const FRow& A, const FRow& B)
		{
			return A.FragmentPath < B.FragmentPath;
		});

		UE_LOGF(LogMassIrisReplication, Display
			, "[Registry] %d custom fragment serializer(s) registered; every other fragment uses the POD fast path."
			, Rows.Num());
		for (const FRow& Row : Rows)
		{
			UE_LOGF(LogMassIrisReplication, Display, "  %ls: slot=%u bytes, version=%ls"
				, *Row.FragmentPath, Row.SlotSize, *Row.VersionTag.ToString());
		}
	}
}

static FAutoConsoleCommand GMassIrisPrintFragmentSerializersCommand(
	TEXT("Mass.Iris.PrintFragmentSerializers"),
	TEXT("Logs every custom Mass Iris fragment serializer in FMassNetFragmentSerializerRegistry: fragment type path, ")
	TEXT("slot size in bytes and version tag (both feed the SchemaId). Fragments not listed replicate via the POD fast path."),
	FConsoleCommandDelegate::CreateStatic(&UE::MassNetFragmentSerializer::Private::LogRegisteredSerializers));
