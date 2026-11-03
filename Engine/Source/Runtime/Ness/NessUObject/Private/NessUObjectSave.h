// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBind.h"
#include "NessBuild.h"
#include "NessLinker.h"
#include "NessSave.h"
#include "NessUObjectPacketInternal.h"
#include "NessWrite.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/UnrealTemplate.h"

class FLinkerSave;
class UEnum;
class UObject;
class UPropertyBag;
class UStruct;
struct FOverriddenPropertySet;

namespace Ness { class FWriter; }

namespace Ness::UE
{

struct FUnsupportedStructIds;
struct FUObjectPacketReport;

// FUObjectPacket sections store arrays as a uint32 count followed by the items, see GrabNumAndArray
template<typename ArrayType>
void WriteNumAndArray(TArray64<uint8>& Out, const ArrayType& Items)
{
	WriteInt(Out, IntCastChecked<uint32>(Items.Num()));
	WriteArray(Out, Items);
}

// Saves Object as a delta against Arch, which may be null or lack an effective class. Blueprint CDOs whose
// archetype is a super class CDO save their derived part with no baseline and the inherited part as a delta.
[[nodiscard]] FBuiltStruct* SaveObject(const UObject* Object, const UObject* Arch, FBindId Id, const FSaveContext& Ctx);

FUObjectPacket SaveUObjectPacket(const FLinkerSave& LinkerSave, FUObjectPacketReport* OutReport = nullptr);

////////////////////////////////////////////////////////////////////////////////

// Finds the unsupported structs each struct transitively reaches through its static declaration members, caching each queried struct
class FUnsupportedStructCache
{
public:
	FUnsupportedStructCache(const FUnsupportedStructIds& InUnsupportedStructs, const FBindings& InBindings)
	: UnsupportedStructs(InUnsupportedStructs), Bindings(InBindings)
	{}

	bool							IsUnsupported(FBindId Id)	{ return !GetUnsupportedStructs(Id).IsEmpty(); }
	const TSet<FBindId>&			GetUnsupportedStructs(FBindId Id);

private:
	void							Collect(FBindId Id, TSet<FBindId>& Out, TSet<FBindId>& Visited);

	const FUnsupportedStructIds&	UnsupportedStructs;
	FBindings						Bindings;
	TMap<FBindId, TSet<FBindId>>	Unsupported;
};

////////////////////////////////////////////////////////////////////////////////

class FLinkerBatchSaver
{
public:
	~FLinkerBatchSaver();
	FLinkerBatchSaver(const FLinkerSave& InLinkerSave, const FCustomBindings& InCustoms, const IDynamicIds& InDynamicIds);
	int32 Save(FBindId Id, const UObject* Object, const UObject* Arch, EObjectPayloadType PayloadType);
	void SaveStructMeta(FBindId Id, const UStruct* Struct);
	void SaveEnumMeta(FBindId Id, const UEnum* Enum);
	int32 SaveObjectWithOverrides(FBindId Id, const UObject* Object, const FOverriddenPropertySet& Overrides, const UObject* Arch);
	void Skip(FBindId Id, const UObject* Object);
	void MarkIncomplete(int32 ExportIndex);
	const FBindings& GetBindings() const { return Bindings; }
	void FinalizeSave();
	FUObjectPacket Write() const;

private:
	struct FSavedObject;
	struct FSavedDefault;

	int32 AddObject(uint32 Index, EObjectPayloadType PayloadType);
	void SavePropertyBags();
	void WriteStableNames(TArray64<uint8>& Out, TConstArrayView<FNameId> UsedNames) const;
	TArray64<uint8> Write(const FWriter&) const;
	void Write(const FWriter&, FUObjectPacketBuilder& Builder) const;

	mutable FScratchAllocator					Scratch;
	FLinkerPropertyBatchSaveState				SaveState;
	FLinkerPropertyBindings						Customs;	// Wraps InCustoms
	FBindings									Bindings;	// Wraps Customs.Overlay
	FSaveContext								DeltaCtx;	// Wraps Bindings
	TArray<FSavedObject>						SavedObjects;
	TArray<uint32>								ObjectMap;
	TArray<EObjectPayloadType>					ObjectPayloadTypes;
	TArray<FSavedDefault>						SavedDefaults;
	TArray<FSavedObject>						SavedPropertyBags;
};

} // namespace Ness::UE
