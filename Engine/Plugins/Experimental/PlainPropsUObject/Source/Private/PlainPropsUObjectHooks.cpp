// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlainPropsUObjectHooks.h"

#if PP_WITH_ENGINE_HOOKS

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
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
	static inline std::atomic<uint32> PackageCount = 0;
	static inline std::atomic<uint32> ObjectCount = 0;

							FSerializeHooks();
	bool					IsDone() const { return Num == ExpectNum; }	
	void					OnBegin(FArchive& LinkerLoad);
	bool					OnSerializeProperties(FArchive& Archive, UObject* Object);
	bool					OnSerializeObject(FArchive& Archive, UObject* Object);
	void					OnEnd();

private:
	void					SerializeImpl(FArchive& Archive, UObject* Object);
	FUObjectPacket			Packet;
	FLinkerPropertyBatch	Properties;
	FLinkerPropertyBindings	Customs;
	FBatchLoader			BatchLoader;
	uint32					ExpectNum = 0;
	uint32					Num = 0;
};

FSerializeHooks::FSerializeHooks()
: Customs(Properties, GUE.Customs)
, BatchLoader(Customs.Overlay)
{
}

void FSerializeHooks::OnBegin(FArchive& Archive)
{
	// {,,UnrealEditor-PlainPropsUObject.dll}PlainProps::UE::FSerializeHooks::PackageCount
	PackageCount.fetch_add(1, std::memory_order_relaxed);

	auto& LinkerLoad = static_cast<FLinkerLoad&>(Archive);

	FArchive* Loader = LinkerLoad.GetLoader_Unsafe();
	Packet = FUObjectPacket(ReadUObjectPacket(*Loader));

	Properties = FLinkerPropertyBatch(LinkerLoad);

	FName Names[2] = {};
	FSensitiveName SensitiveNames[] = { FSensitiveName(Names[0]), FSensitiveName(Names[1]) };
	TPair<FSensitiveName, FSensitiveName> NameRemap(SensitiveNames[0], SensitiveNames[1]);

	BatchLoader.~FBatchLoader();
	new (&BatchLoader) FBatchLoader(Customs.Overlay, Packet, NameRemap);

	ExpectNum = uint32(LinkerLoad.ExportMap.Num());
	Num = 0;
}

void FSerializeHooks::SerializeImpl(FArchive& Archive, UObject* Object)
{
	// {,,UnrealEditor-PlainPropsUObject.dll}PlainProps::UE::FSerializeHooks::ObjectCount
	ObjectCount.fetch_add(1, std::memory_order_relaxed);

	++Num;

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

bool FSerializeHooks::OnSerializeProperties(FArchive& Archive, UObject* Object)
{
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
	if (Object == nullptr)
	{
		return true;
	}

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

void HooksSystemInit()
{
	SchemaBindAllTypes();

#if 1
	/* FDelegateHandle Handle = */ FCoreDelegates::OnGetOnScreenMessages.AddLambda(
		[] (FCoreDelegates::FSeverityMessageMap& Out)
		{
			FString Line = FString::Printf(
				TEXT("NSS: pkgs:%-7d objs:%-7d"),
				FSerializeHooks::PackageCount.load(std::memory_order_relaxed),
				FSerializeHooks::ObjectCount.load(std::memory_order_relaxed)
			);

			auto Info = FCoreDelegates::EOnScreenMessageSeverity::Info;
			Out.Add(Info, FText::FromString(Line));
		}
	);
#endif
}

bool ShouldUseHooks(FArchive& Archive)
{
	if (!Archive.IsLoading() || !Archive.IsPersistent() || Archive.HasAnyPortFlags(PPF_Duplicate|PPF_DuplicateForPIE))
	{
		return false;
	}

	return true;
}

static int64 FindUObjectPacket(const FLinkerLoad& Linker)
{
	const FPackageOffsetTable& OffsetTable = Linker.OffsetTable;
	FPackageOffsetTable::FSpan AuxSpan = OffsetTable.Find("ness");
	if (!AuxSpan)
	{
		return -1;
	}

	return AuxSpan.Offset;
}

static FSerializeHooks* BeginHooks(UPTRINT Key, FArchive* Archive)
{
	FLinkerLoad& Linker = *(FLinkerLoad*)Key;
	int64 PacketOffset = FindUObjectPacket(Linker);
	if (PacketOffset < 0)
	{
		GHooksMap.Add(Key, nullptr);	
		return nullptr;
	}

	Archive = Linker.GetLoader_Unsafe();

	int64 RestorePos = Archive->Tell();
	Archive->Seek(PacketOffset);

	FSerializeHooks* Hooks = new FSerializeHooks();
	Hooks->OnBegin(Linker);

	Archive->Seek(RestorePos);

	GHooksMap.Add(Key, Hooks);	
	return Hooks;
}

static void EndHooks(UPTRINT Key, FSerializeHooks* Hooks)
{
	Hooks->OnEnd();
	delete Hooks;
	{
		FScopeLock Lock(&GHooksMapLock);
		GHooksMap.Remove(Key);
	}
}

static bool SerializeProperties(const FSerializeOverrideContext& Context)
{
	UObject* Object = const_cast<UObject*>(Context.Object);
	FArchive* Archive = Context.Archive;

	if (!ShouldUseHooks(*Archive))
	{
		return false;
	}

	const FLinkerLoad* Linker = Object->GetLinker();
	if (Linker == nullptr)
	{
		return false;
	}

	Archive = Linker->GetLoader_Unsafe();
	UPTRINT Key = UPTRINT(Linker);
	FSerializeHooks* Hooks;

	FScopeLock Lock(&GHooksMapLock);

	FSerializeHooks** Lookup = GHooksMap.Find(Key);	
	Hooks = (Lookup == nullptr) ? BeginHooks(Key, Archive) : *Lookup;
	Lock.Unlock();

	if (Hooks == nullptr)
	{
		return false;
	}

	static struct FOneTimeInit
	{
		FOneTimeInit() { HooksSystemInit(); }
	} OneTimeInit;

	check(Archive != nullptr);
	bool bRet = Hooks->OnSerializeProperties(*Archive, Object);

	if (Hooks->IsDone())
	{
		EndHooks(Key, Hooks);
	}

	return bRet;
}

static bool SerializeObject(const FSerializeOverrideContext& Context)
{
	UObject* Object = const_cast<UObject*>(Context.Object);

	if (Object == nullptr)
	{
		return true;
	}

	const FLinkerLoad* Linker = Object->GetLinker();
	check(Linker != nullptr);
	FArchive* Archive = Linker->GetLoader_Unsafe();

	FScopeLock Lock(&GHooksMapLock);

	UPTRINT Key = UPTRINT(Linker);
	FSerializeHooks** Lookup = GHooksMap.Find(Key);
	FSerializeHooks* Hooks = (Lookup == nullptr) ? BeginHooks(Key, Archive) : *Lookup;
	Lock.Unlock();

	// hooks not in use?
	if (Hooks == nullptr)
	{
		return false;
	}
	
	bool bRet = Hooks->OnSerializeObject(*Archive, Object);
	if (Hooks->IsDone())
	{
		EndHooks(Key, Hooks);
	}
	return bRet;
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

	GSerializeOverride = [] (const FSerializeOverrideContext& Context)
	{
		switch (Context.Type)
		{
		case FSerializeOverrideContext::EType::OBJECT:		return SerializeObject(Context);
		case FSerializeOverrideContext::EType::PROPERTIES:	return SerializeProperties(Context);
		default:											return false;
		}
	};
#endif // WITH_EDITOR
}

} // namespace PlainProps::UE

#endif // PP_WITH_ENGINE_HOOKS
