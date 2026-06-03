// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsUObjectHooks.h"

#if PP_WITH_ENGINE_HOOKS

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"
#include "PlainPropsLinker.h"
#include "PlainPropsUObjectLoadSave.h"
#include "Serialization/Archive.h"
#include "UObject/LinkerLoad.h"
#include "UObject/UObjectThreadContext.h"

namespace PlainProps::UE
{

////////////////////////////////////////////////////////////////////////////////
void	BindStruct(FBindId, const UStruct*);
void	DropStruct(FBindId Id, const UStruct* Struct);
FType	IndexStruct(const UStruct*);
FType	IndexStructMeta(const UStruct*);
void	SchemaBindAllTypes();
bool	UseObjectOverride(UObject* Object, FArchive& Ar);

////////////////////////////////////////////////////////////////////////////////
class FSerializeHooks
{
public:
							FSerializeHooks();
	void					OnBegin(FArchive& LinkerLoad);
	bool					OnSerializeProperties(FArchive& Archive, uint8* Ptr);
	bool					OnSerializeObject(FArchive& Archive, UObject* Object);
	void					OnEnd();
	FUObjectPacket			Packet;

private:
	void					SerializeImpl(FArchive& Archive, UObject* Object);
	FLinkerPropertyBatch	Properties;
	FLinkerPropertyBindings	Customs;
	FBatchLoader			BatchLoader;

	static inline std::atomic<uint32> PackageCount = 0;
	static inline std::atomic<uint32> ObjectCount = 0;
};

FSerializeHooks::FSerializeHooks()
: Customs(Properties, GUE.Customs)
, BatchLoader(Customs.Overlay)
{
	static struct FOneTimeInit
	{
		FOneTimeInit() { SchemaBindAllTypes(); }
	} OneTimeInit;
}

void FSerializeHooks::OnBegin(FArchive& Archive)
{
	// {,,UnrealEditor-PlainPropsUObject.dll}PlainProps::UE::FSerializeHooks::PackageCount
	PackageCount.fetch_add(1, std::memory_order_relaxed);

	Packet = FUObjectPacket(ReadUObjectPacket(Archive));

	auto& LinkerLoad = static_cast<FLinkerLoad&>(Archive);
	Properties = FLinkerPropertyBatch(LinkerLoad);

	FName Names[2] = {};
	FSensitiveName SensitiveNames[] = { FSensitiveName(Names[0]), FSensitiveName(Names[1]) };
	TPair<FSensitiveName, FSensitiveName> NameRemap(SensitiveNames[0], SensitiveNames[1]);

	BatchLoader.~FBatchLoader();
	new (&BatchLoader) FBatchLoader(Customs.Overlay, Packet, NameRemap);
}

void FSerializeHooks::SerializeImpl(FArchive& Archive, UObject* Object)
{
	// {,,UnrealEditor-PlainPropsUObject.dll}PlainProps::UE::FSerializeHooks::ObjectCount
	ObjectCount.fetch_add(1, std::memory_order_relaxed);

	FUObjectSerializeContext& SerializeContext = *FUObjectThreadContext::Get().GetSerializeContext();
	check(Object == SerializeContext.SerializedObject);

	FLinkerLoad* LinkerLoad = Object->GetLinker();

	int32 ExportIndex = Object->GetLinkerIndex();
	const FObjectExport& Export = LinkerLoad->ExportMap[ExportIndex];
	check(Export.Object == Object);

	/*
	 * ----------------------------------------------------------------------------
	 */
		if (UStruct* Struct = Cast<UStruct>(Object))
		{
			FBindId MetaId = GUE.Names.IndexBindId(PlainProps::UE::IndexStructMeta(Struct));
			check(GUE.Customs.FindStruct(MetaId));
		}

		// Bind dynamic classes at the time we load their CDO.
		// This is first time the struct binding is needed,
		// and we also know for sure that the UClass has already been linked.
		if (Object->HasAllFlags(RF_ClassDefaultObject))
		{
			UClass* Class = Object->GetClass();
			if (!Class->HasAllClassFlags(CLASS_Native))
			{
				FBindId Id = GUE.Names.IndexBindId(PlainProps::UE::IndexStruct(Class));
				bool bRebind = !!GUE.Schemas.FindStruct(Id);
				if (bRebind)
				{
					UE::DropStruct(Id, Class);
				}
				UE::BindStruct(Id, Class);
			}
		}
	/*
	 * ----------------------------------------------------------------------------
	 */

	BatchLoader.LoadObject(Object, ExportIndex);
}

bool FSerializeHooks::OnSerializeProperties(FArchive& Archive, uint8* Ptr)
{
	UObject* Object = (UObject*)Ptr;
	
	SerializeImpl(Archive, Object);

#if WITH_EDITOR
	FLinkerLoad* LinkerLoad = Object->GetLinker();
	int32 ExportIndex = Object->GetLinkerIndex();
	const FObjectExport& Export = LinkerLoad->ExportMap[ExportIndex];
	FUObjectSerializeContext& SerializeContext = *FUObjectThreadContext::Get().GetSerializeContext();

	int32 Pos = Archive.Tell();
	check(Pos == SerializeContext.SerializedObjectScriptStartOffset);

	check(SerializeContext.SerializedObjectScriptStartOffset == Export.SerialOffset + Export.ScriptSerializationStartOffset);

	const int32 ScriptSerializationSize = Export.ScriptSerializationEndOffset - Export.ScriptSerializationStartOffset;
	check(ScriptSerializationSize >= 0);

	Pos += ScriptSerializationSize;
	check(Pos - Export.SerialOffset == Export.ScriptSerializationEndOffset);

	Archive.Seek(Pos);
#else
	// todo: SerializedObjectScriptStartOffset does not exist in client builds
	unimplemented();
#endif

	return true;
}

bool FSerializeHooks::OnSerializeObject(FArchive& Archive, UObject* Object)
{
	if (!UseObjectOverride(Object, Archive))
	{
		return false;
	}

	SerializeImpl(Archive, Object);
	return true;
}

void FSerializeHooks::OnEnd()
{
}



////////////////////////////////////////////////////////////////////////////////
static FCriticalSection					GHooksMapLock;
static TMap<UPTRINT, FSerializeHooks*>	GHooksMap;

bool ShouldUseHooks(FArchive& Archive)
{
	if (!Archive.IsLoading() || !Archive.IsPersistent() || Archive.HasAnyPortFlags(PPF_Duplicate|PPF_DuplicateForPIE))
	{
		return false;
	}

	return true;
}

static bool SerializePropertiesOverride(UPTRINT Key, FArchive* Archive, uint8* Ptr)
{
	FScopeLock Lock(&GHooksMapLock);

	// object serialize
	if (Ptr != nullptr)
	{
		FSerializeHooks** Lookup = GHooksMap.Find(Key);	
		if (Lookup == nullptr)
		{
			return false;
		}

		FSerializeHooks* Hooks = *Lookup;
		Lock.Unlock();

		check(Archive != nullptr);
		return Hooks->OnSerializeProperties(*Archive, Ptr);
	}

	// begin
	if (Archive != nullptr)
	{
		if (!ShouldUseHooks(Archive ? *Archive : *(FLinkerLoad*)Key))
		{
			return false;
		}

		FSerializeHooks*& Lookup = GHooksMap.FindOrAdd(Key, nullptr);	
		check(Lookup == nullptr);

		FSerializeHooks* Hooks = new FSerializeHooks();
		Lookup = Hooks;
		Lock.Unlock();

		Hooks->OnBegin(*Archive);
		return true;
	}

	// end
	FSerializeHooks** Hooks = GHooksMap.Find(Key);	
	if (Hooks == nullptr)
	{
		return false;
	}

	(*Hooks)->OnEnd();
	delete *Hooks;
	GHooksMap.Remove(Key);
	return true;
}

static bool SerializeObjectOverride(UPTRINT Key, UObject* Object, FArchive& Archive)
{
	FScopeLock Lock(&GHooksMapLock);

	FSerializeHooks** Lookup = GHooksMap.Find(Key);
	if (Lookup == nullptr)
	{
		return false;
	}

	FSerializeHooks* Hooks = *Lookup;
	Lock.Unlock();
	
	return Hooks->OnSerializeObject(Archive, Object);
}

void SetSerializationHooks()
{
#if WITH_EDITOR
	const TCHAR* Params = FCommandLine::Get();
	if (!FParse::Param(Params, TEXT("pphooks")))
	{
		return;
	}

	if (FString Value; !FParse::Value(Params, TEXT("-sandbox="), Value))
	{
		return;
	}

	GSerializePropertiesOverride = SerializePropertiesOverride;
	GSerializeObjectOverride = SerializeObjectOverride;
#endif // WITH_EDITOR
}

} // namespace PlainProps::UE

#endif // PP_WITH_ENGINE_HOOKS
