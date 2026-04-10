// Copyright Epic Games, Inc. All Rights Reserved.

#include "Iris/Serialization/PolymorphicNetSerializer.h"
#include "Iris/Serialization/PolymorphicNetSerializerImpl.h"
#include "Iris/Core/IrisProfiler.h"
#include "Iris/Serialization/InternalNetSerializationContext.h"
#include "Iris/ReplicationState/ReplicationStateDescriptorBuilder.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/ReplicationOperationsInternal.h"
#include "UObject/UObjectIterator.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PolymorphicNetSerializer)

namespace UE::Net
{

static bool bDumpPolymorphicTypeRegistry = false;
static FAutoConsoleVariableRef CVarDumpPolymorphicTypeRegistry(
	TEXT("net.Iris.DumpPolymorphicTypeRegistry"),
	bDumpPolymorphicTypeRegistry,
	TEXT("When enabled, logs the full type-to-index mapping for polymorphic net serializer caches whenever they are updated. Useful for diagnosing client/server type index mismatches."),
	ECVF_Default);

const FName NetError_PolymorphicStructNetSerializer_InvalidStructType("Invalid struct type");

void FPolymorphicNetSerializerScriptStructCache::InitForType(const UScriptStruct* InScriptStruct)
{
	IRIS_PROFILER_SCOPE(FPolymorphicNetSerializerScriptStructCache_InitForType);

	TArray<FTypeInfo> UpdatedRegisteredTypes;
	UpdatedRegisteredTypes.Reserve(RegisteredTypes.Num());

	CommonTraits = EReplicationStateTraits::None;

	bool bFoundNewScriptStructs = false;

	// Find all script structs of this type and add them to the list and build descriptor
	// (not sure of a better way to do this but it should only happen at startup)
	TArray<UObject*> Structs;
	Structs.Reserve(EstimatedScriptStructCount);

	constexpr bool bIncludeDerivedClasses = true;
	GetObjectsOfClass(UScriptStruct::StaticClass(), Structs, bIncludeDerivedClasses, RF_ClassDefaultObject, GetObjectIteratorDefaultInternalExclusionFlags(EInternalObjectFlags::None));
	EstimatedScriptStructCount = Structs.Max();
	for (const UObject* Object : Structs)
	{
		const UScriptStruct* Struct = static_cast<const UScriptStruct*>(Object);
		if (Struct->IsChildOf(InScriptStruct))
		{
			FTypeInfo Entry;
			Entry.ScriptStruct = Struct;

			// See if we already had a descriptor for the struct
			const uint32 ExistingTypeIndex = GetTypeIndex(Entry.ScriptStruct);
			if (ExistingTypeIndex != InvalidTypeIndex)
			{
				Entry.Descriptor = GetTypeInfo(ExistingTypeIndex)->Descriptor;
			}
			else
			{
				// Get or create descriptor
				FReplicationStateDescriptorBuilder::FParameters Params;
				Entry.Descriptor = FReplicationStateDescriptorBuilder::CreateDescriptorForStruct(Struct, Params);
				bFoundNewScriptStructs = true;
			}
			
			if (Entry.Descriptor.IsValid())
			{
				UpdatedRegisteredTypes.Add(Entry);

				CommonTraits |= (Entry.Descriptor->Traits & EReplicationStateTraits::HasObjectReference);
			}
			else
			{
				UE_LOGF(LogIris, Error, "FPolymorphicNetSerializerScriptStructCache::InitForType Failed to create descriptor for type %ls when building cache for base %ls", ToCStr(Struct->GetName()), ToCStr(InScriptStruct->GetName()));
			}
		}
	}

	UpdatedRegisteredTypes.Sort([](const FTypeInfo& A, const FTypeInfo& B) { return A.ScriptStruct->GetName().ToLower() > B.ScriptStruct->GetName().ToLower(); });

	if ((uint32)UpdatedRegisteredTypes.Num() > MaxRegisteredTypeCount)
	{
		UE_LOGF(LogIris, Error, "FPolymorphicNetSerializerScriptStructCache::InitForType Too many types (%u of %u) of base %ls", UpdatedRegisteredTypes.Num(), MaxRegisteredTypeCount,  ToCStr(InScriptStruct->GetName()));
		check((uint32)RegisteredTypes.Num() <= MaxRegisteredTypeCount);
	}

	// Log if we updated the types
	const bool bWasUpdated = (UpdatedRegisteredTypes.Num() != RegisteredTypes.Num()) || bFoundNewScriptStructs;
	UE_CLOGF(bWasUpdated, LogIris, Log,"FPolymorphicNetSerializerScriptStructCache::InitForType Updated CachedTypedIds for base %ls, NumCachedTypeIDs: %d", ToCStr(InScriptStruct->GetName()), UpdatedRegisteredTypes.Num());

	RegisteredTypes = MoveTemp(UpdatedRegisteredTypes);

	if (bWasUpdated && bDumpPolymorphicTypeRegistry)
	{
		UE_LOGF(LogIris, Log, "PolymorphicTypeCache for base %ls: %d types registered", ToCStr(InScriptStruct->GetName()), RegisteredTypes.Num());
		for (int32 Idx = 0; Idx < RegisteredTypes.Num(); ++Idx)
		{
			const FTypeInfo& Info = RegisteredTypes[Idx];
			UE_LOGF(LogIris, Log, "  [%ls] TypeIndex %u -> %ls (HasObjRef=%ls)",
				ToCStr(InScriptStruct->GetName()),
				static_cast<uint32>(Idx + 1),
				ToCStr(Info.ScriptStruct->GetName()),
				EnumHasAnyFlags(Info.Descriptor->Traits, EReplicationStateTraits::HasObjectReference) ? TEXT("Yes") : TEXT("No"));
		}
	}
}

}

namespace UE::Net::Private
{

void* FPolymorphicStructNetSerializerInternal::Alloc(FNetSerializationContext& Context, SIZE_T Size, SIZE_T Alignment)
{
	return Context.GetInternalContext()->Alloc(Size, Alignment);
}

void FPolymorphicStructNetSerializerInternal::Free(FNetSerializationContext& Context, void* Ptr)
{
	return Context.GetInternalContext()->Free(Ptr);
}

void FPolymorphicStructNetSerializerInternal::CollectReferences(FNetSerializationContext& Context, FNetReferenceCollector& Collector, const FNetSerializerChangeMaskParam& OuterChangeMaskInfo, const uint8* RESTRICT SrcInternalBuffer,  const FReplicationStateDescriptor* Descriptor)
{
	return FReplicationStateOperationsInternal::CollectReferences(Context, Collector, OuterChangeMaskInfo, SrcInternalBuffer, Descriptor);
}

void FPolymorphicStructNetSerializerInternal::CloneQuantizedState(FNetSerializationContext& Context, uint8* RESTRICT DstInternalBuffer, const uint8* RESTRICT SrcInternalBuffer, const FReplicationStateDescriptor* Descriptor)
{
	return FReplicationStateOperationsInternal::CloneQuantizedState(Context, DstInternalBuffer, SrcInternalBuffer, Descriptor);
}

}
