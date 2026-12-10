// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
class UClass;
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

// How the exports of a class load, decided by the nearest class in the super chain that is custom bound or overrides Serialize
enum class ESerializeMethod : uint8
{
	Schema,			// no Serialize override in the chain, the schema covers the whole export
	Binding,		// the nearest class with a Serialize override is custom bound
	Serialize,		// a Serialize override nothing covers, the legacy serializer must run
};

const TCHAR* LexToString(ESerializeMethod Method);

struct FSerializeMethod
{
	ESerializeMethod	Method = ESerializeMethod::Schema;
	const UClass*		Class = nullptr;	// decided the method, null for Schema
};

struct FExportClass
{
	UObject*		Object;
	const UClass*	Class;
	FBindId			Id;
};

////////////////////////////////////////////////////////////////////////////////

// Caches per struct the unsupported structs its declaration reaches and per class how its exports save
class FExportClassifier
{
public:
	FExportClassifier(const FUnsupportedStructIds& InUnsupportedStructs, const FBindings& InBindings, const FCustomBindings& InCustoms)
	: UnsupportedStructs(InUnsupportedStructs), Bindings(InBindings), Customs(InCustoms)
	{}

	bool							IsUnsupported(FBindId Id)	{ return !GetUnsupportedStructs(Id).IsEmpty(); }
	const TSet<FBindId>&			GetUnsupportedStructs(FBindId Id);
	const FSerializeMethod&			GetSerializeMethod(const UClass* Class);

private:
	void							Collect(FBindId Id, TSet<FBindId>& Out, TSet<FBindId>& Visited);

	const FUnsupportedStructIds&	UnsupportedStructs;
	FBindings						Bindings;
	const FCustomBindings&			Customs;
	TMap<FBindId, TSet<FBindId>>	Unsupported;
	TMap<FBindId, FSerializeMethod>	SerializeMethods;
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
	const FCustomBindings& GetCustoms() const { return Customs.GetOverlay(); }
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
	FPackageBatchSaveState						SaveState;
	FPackagePropertyBindings					Customs;	// Wraps InCustoms
	FBindings									Bindings;	// Wraps Customs.GetOverlay()
	FSaveContext								DeltaCtx;	// Wraps Bindings
	TArray<FSavedObject>						SavedObjects;
	TArray<uint32>								ObjectMap;
	TArray<EObjectPayloadType>					ObjectPayloadTypes;
	TArray<FSavedDefault>						SavedDefaults;
	TArray<FSavedObject>						SavedPropertyBags;
};

} // namespace Ness::UE
