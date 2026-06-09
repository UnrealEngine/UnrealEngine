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
FLoadingHooks::FLoadingHooks()
: Customs(Properties, GUE.Customs)
, BatchLoader(Customs.Overlay)
{
}

void FLoadingHooks::OnBegin(FArchive& Archive, TPair<FSensitiveName, FSensitiveName> NameRemap, TArray<FText>&& Texts)
{
	// {,,UnrealEditor-PlainPropsUObject.dll}PlainProps::UE::FLoadingHooks::PackageCount
	PackageCount.fetch_add(1, std::memory_order_relaxed);

	auto& LinkerLoad = static_cast<FLinkerLoad&>(Archive);

	FArchive* Loader = LinkerLoad.GetLoader_Unsafe();
	Packet = FUObjectPacket(ReadUObjectPacket(*Loader));

	Properties = FLinkerPropertyBatch(LinkerLoad);
	Properties.GiveTexts(MoveTemp(Texts));

	BatchLoader.~FBatchLoader();
	new (&BatchLoader) FBatchLoader(Customs.Overlay, Packet, NameRemap);

	ExpectNum = uint32(LinkerLoad.ExportMap.Num());
	Num = 0;
}

void FLoadingHooks::SerializeImpl(FArchive& Archive, UObject* Object)
{
	// {,,UnrealEditor-PlainPropsUObject.dll}PlainProps::UE::FLoadingHooks::ObjectCount
	ObjectCount.fetch_add(1, std::memory_order_relaxed);

	++Num;

	FUObjectSerializeContext& SerializeContext = *FUObjectThreadContext::Get().GetSerializeContext();
	check(Object == SerializeContext.SerializedObject);

	FLinkerLoad* LinkerLoad = Object->GetLinker();

	int32 ExportIndex = Object->GetLinkerIndex();
	const FObjectExport& Export = LinkerLoad->ExportMap[ExportIndex];
	check(Export.Object == Object);

	BatchLoader.Load(Object, ExportIndex);
}

bool FLoadingHooks::OnSerializeProperties(FArchive& Archive, UObject* Object)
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

bool FLoadingHooks::OnSerializeObject(FArchive& Archive, UObject* Object)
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

void FLoadingHooks::OnEnd()
{
}



////////////////////////////////////////////////////////////////////////////////
static FCriticalSection					GHooksMapLock;
static TMap<UPTRINT, FLoadingHooks*>	GHooksMap;

void HooksSystemInit()
{
	SchemaBindAllTypes();

#if 1
	/* FDelegateHandle Handle = */ FCoreDelegates::OnGetOnScreenMessages.AddLambda(
		[] (FCoreDelegates::FSeverityMessageMap& Out)
		{
			FString Line = FString::Printf(
				TEXT("NSS: pkgs:%-7d objs:%-7d"),
				FLoadingHooks::PackageCount.load(std::memory_order_relaxed),
				FLoadingHooks::ObjectCount.load(std::memory_order_relaxed)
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

static FLoadingHooks* BeginHooks(UPTRINT Key, FArchive* Archive)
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

	FLoadingHooks* Hooks = new FLoadingHooks();
	FName EmptyName;
	TPair<FSensitiveName, FSensitiveName> NameRemap{FSensitiveName(EmptyName), FSensitiveName(EmptyName)};
	Hooks->OnBegin(Linker, NameRemap, {});

	Archive->Seek(RestorePos);

	GHooksMap.Add(Key, Hooks);	
	return Hooks;
}

static void EndHooks(UPTRINT Key, FLoadingHooks* Hooks)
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
	FLoadingHooks* Hooks;

	FScopeLock Lock(&GHooksMapLock);

	FLoadingHooks** Lookup = GHooksMap.Find(Key);	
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
	FLoadingHooks** Lookup = GHooksMap.Find(Key);
	FLoadingHooks* Hooks = (Lookup == nullptr) ? BeginHooks(Key, Archive) : *Lookup;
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
