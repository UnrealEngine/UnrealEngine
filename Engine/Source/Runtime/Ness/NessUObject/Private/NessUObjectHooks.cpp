// Copyright Epic Games, Inc. All Rights Reserved.

#include "NessUObjectHooks.h"

#if UE_WITH_NESS

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"
#include "NessLinker.h"
#include "NessUObjectLoadSave.h"
#include "NessUObjectBindingsInternal.h"
#include "Logging/StructuredLog.h"
#include "Serialization/Archive.h"
#include "UObject/LinkerLoad.h"
#include "UObject/LinkerSave.h"
#include "UObject/Package.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"

namespace UE::Ness
{

////////////////////////////////////////////////////////////////////////////////
bool	IsHookingEditor();

static int32 GetExportIndex(UObject* Object)
{
	FLinkerLoad* LinkerLoad = Object->GetLinker();

	int32 ExportIndex = Object->GetLinkerIndex();
	const FObjectExport& Export = LinkerLoad->ExportMap[ExportIndex];
	check(Export.Object == Object);

	return ExportIndex;
}

////////////////////////////////////////////////////////////////////////////////
FLoadingHooks::FLoadingHooks(FLinkerLoad& Linker, FState&& State, int64 PacketPos)
: FLoadingHooks(ReadUObjectPacket(Linker, PacketPos), MoveTemp(State))
{
}

FLoadingHooks::FLoadingHooks(FArchive& Loader, FState&& State)
: FLoadingHooks(ReadUObjectPacket(Loader), MoveTemp(State))
{
}

FLoadingHooks::FLoadingHooks(FUObjectPacket InPacket, FState&& State)
// MoveTemp is just a cast, so InPacket isn't moved until the delegated ctor's init list
: FLoadingHooks(MoveTemp(InPacket), FUObjectBatch(InPacket, State.NameRemap), MoveTemp(State))
{
}

FLoadingHooks::FLoadingHooks(FUObjectPacket&& InPacket, FUObjectBatch&& InBatch, FState&& State)
: Packet(MoveTemp(InPacket))
, Properties(State.LinkerLoad)
, Customs(Properties, GUE.Customs)
, BatchLoader(Customs.Overlay, MoveTemp(InBatch), Packet)
{
	// {,,UnrealEditor-NessUObject.dll}UE::Ness::FLoadingHooks::PackageCount
	PackageCount.fetch_add(1, std::memory_order_relaxed);
}

bool FLoadingHooks::OnSerializeProperties(FArchive& Archive, UObject* Object)
{
	// Placeholder objects have a dynamically synthesized class that has nothing to do with the schema the 
	// data was saved against. Skip them for now.
	// Todo: handle placeholders in a better way so that we don't look at unrelated schemas (we might need
	// to do some impersonation as well).
	if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Object))
	{
		SkippedCount.fetch_add(1, std::memory_order_relaxed);
		return false;
	}

	// {,,UnrealEditor-NessUObject.dll}UE::Ness::FLoadingHooks::ObjectCount
	ObjectCount.fetch_add(1, std::memory_order_relaxed);

	FUObjectSerializeContext& SerializeContext = *FUObjectThreadContext::Get().GetSerializeContext();
	check(Object == SerializeContext.SerializedObject);

	const int32 ExportIndex = GetExportIndex(Object);
	const EObjectState State = BatchLoader.GetObjectState(ExportIndex);
	if (State != EObjectState::Properties)
	{
		BatchLoader.MarkSkipped(ExportIndex);

		// {,,UnrealEditor-NessUObject.dll}UE::Ness::FLoadingHooks::SkippedCount
		SkippedCount.fetch_add(1, std::memory_order_relaxed);
		return false;
	}

	BatchLoader.LoadProperties(Object, ExportIndex);

#if WITH_EDITOR
	const FObjectExport& Export = Object->GetLinker()->ExportMap[ExportIndex];

	int64 Pos = Archive.Tell();
	check(Pos == SerializeContext.SerializedObjectScriptStartOffset);

	check(SerializeContext.SerializedObjectScriptStartOffset == Export.SerialOffset + Export.ScriptSerializationStartOffset);

	const int64 ScriptSerializationSize = Export.ScriptSerializationEndOffset - Export.ScriptSerializationStartOffset;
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
	// See the matching check in the previous call of IsPropertyBagPlaceholderObject.
	if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Object))
	{
		return false;
	}

	if (Object == nullptr)
	{
		return true;
	}

	const int32 ExportIndex = GetExportIndex(Object);
	if (BatchLoader.GetObjectState(ExportIndex) != EObjectState::FullObject)
	{
		return false;
	}

	// {,,UnrealEditor-NessUObject.dll}UE::Ness::FLoadingHooks::ObjectCount
	ObjectCount.fetch_add(1, std::memory_order_relaxed);

	FUObjectSerializeContext& SerializeContext = *FUObjectThreadContext::Get().GetSerializeContext();
	check(Object == SerializeContext.SerializedObject);

	BatchLoader.LoadObject(Object, ExportIndex);
	return true;
}



////////////////////////////////////////////////////////////////////////////////
static FCriticalSection					GHooksMapLock;
static TMap<UPTRINT, FLoadingHooks*>	GHooksMap;

static void EndHooks(UPTRINT Key)
{
	FLoadingHooks* Hooks = nullptr;
	{
		FScopeLock Lock(&GHooksMapLock);
		GHooksMap.RemoveAndCopyValue(Key, Hooks);
	}
	delete Hooks;
}

void HooksSystemInit()
{
#if WITH_EDITOR
	/* FDelegateHandle Handle = */ FCoreUObjectDelegates::OnEndLoadPackage.AddLambda(
		[] (const FEndLoadPackageContext& Context)
		{
			for (const UPackage* Package : Context.LoadedPackages)
			{
				const FLinkerLoad* Linker = Package->GetLinker();
				UPTRINT Key = UPTRINT(Linker);
				EndHooks(Key);
			}
		}
	);
#endif
	/* FDelegateHandle Handle = */ FCoreDelegates::OnGetOnScreenMessages.AddLambda(
		[] (FCoreDelegates::FSeverityMessageMap& Out)
		{
			FString Line = FString::Printf(
				TEXT("Ness: pkgs:%-7d objs:%-7d skip:%-7d"),
				FLoadingHooks::PackageCount.load(std::memory_order_relaxed),
				FLoadingHooks::ObjectCount.load(std::memory_order_relaxed),
				FLoadingHooks::SkippedCount.load(std::memory_order_relaxed)
			);

			auto Info = FCoreDelegates::EOnScreenMessageSeverity::Info;
			Out.Add(Info, FText::FromString(Line));
		}
	);
}

bool ShouldUseHooks(FArchive& Archive)
{
	if (!Archive.IsLoading() || !Archive.IsPersistent() || Archive.HasAnyPortFlags(PPF_Duplicate|PPF_DuplicateForPIE))
	{
		return false;
	}

	return true;
}

static bool MatchBatchSchemas(FUObjectBatch& Batch, const FUObjectPacket& Packet, FLinkerLoad& Linker)
{
	// Check against the same custom-binding overlay the loader will use, so linker-bound custom types
	// (FName, FText, FObjectHandle, FSoftObjectPtr, FSoftObjectPath, ...) resolve to declarations.
	FLinkerPropertyBatch CheckProperties(Linker);
	FLinkerPropertyBindings CheckCustoms(CheckProperties, GUE.Customs);

	// InstancedStructTypeHandle has a fixed, engine-defined schema but the loader binds it lazily in
	// FBatchLoader's ctor (after this match). Bind it into the same overlay here so packages containing
	// instanced structs / property bags resolve its declaration and get validated rather than skipped.
	FInstancedStructTypeHandleBinding InstancedStructScope(CheckCustoms.Overlay);

	if (!MatchBatchSchemas(Batch.GetTranslatedSchemas(), Batch.GetLoadStructIds(), CheckCustoms.Overlay))
	{
		UE_LOGFMT(LogNessUObject, Warning, "Ness schema mismatch in {Package}; skipping Ness serialization", Linker.LinkerRoot ? Linker.LinkerRoot->GetName() : FString(TEXT("<unknown>")));
		return false;
	}

	return true;
}

static FLoadingHooks* BeginHooks(UPTRINT Key)
{
	FLinkerLoad& Linker = *(FLinkerLoad*)Key;
	int64 PacketOffset = FindUObjectPacket(Linker);
	if (PacketOffset < 0)
	{
		return nullptr;
	}

	static struct FOneTimeInit
	{
		FOneTimeInit() { HooksSystemInit(); }
	} OneTimeInit;

	FName EmptyName;
	TPair<FSensitiveName, FSensitiveName> NameRemap{FSensitiveName(EmptyName), FSensitiveName(EmptyName)};

	FUObjectPacket Packet = ReadUObjectPacket(Linker, PacketOffset);
	// Decode the packet once and reuse it for both the compatibility check and (if it passes) loading.
	FUObjectBatch Batch(Packet, NameRemap);

	if (!MatchBatchSchemas(Batch, Packet, Linker))
	{
		return nullptr;
	}

	FLoadingHooks::FState State = {
		.LinkerLoad = Linker,
		.NameRemap = NameRemap,
	};
	FLoadingHooks* Hooks = new FLoadingHooks(MoveTemp(Packet), MoveTemp(Batch), MoveTemp(State));

	GHooksMap.Add(Key, Hooks);	
	return Hooks;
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

	UPTRINT Key = UPTRINT(Linker);
	FLoadingHooks* Hooks;

	FScopeLock Lock(&GHooksMapLock);

	FLoadingHooks** Lookup = GHooksMap.Find(Key);	
	Hooks = (Lookup == nullptr) ? BeginHooks(Key) : *Lookup;
	Lock.Unlock();

	if (Hooks == nullptr)
	{
		return false;
	}

	check(Archive != nullptr);
	return Hooks->OnSerializeProperties(*Archive, Object);
}

static bool SerializeObject(const FSerializeOverrideContext& Context)
{
	UObject* Object = const_cast<UObject*>(Context.Object);

	if (Object == nullptr)
	{
		return true;
	}

	FLinkerLoad* Linker = Object->GetLinker();
	check(Linker != nullptr);

	FScopeLock Lock(&GHooksMapLock);

	UPTRINT Key = UPTRINT(Linker);
	FLoadingHooks** Lookup = GHooksMap.Find(Key);
	FLoadingHooks* Hooks = (Lookup == nullptr) ? BeginHooks(Key) : *Lookup;
	Lock.Unlock();

	// hooks not in use?
	if (Hooks == nullptr)
	{
		return false;
	}
	
	return Hooks->OnSerializeObject(*Linker, Object);
}

static void SerializeSave(const FSerializeOverrideContext& Context)
{
	FLinkerSave* Linker = Context.LinkerSave;
	check(Linker != nullptr);

	FUObjectPacket Packet = CreateUObjectPacket(*Linker);
	if (!Packet.IsValid())
	{
		return;
	}

	WriteUObjectPacket(*Linker, Packet);
}

void NotifyTypeRegistered(const UField* Field);
void NotifyTypeUnregistered(const UField* Field);
bool IsNessCommandlineEnabled();

void SetEngineHooks(bool bLoad, bool bSave)
{
#if WITH_EDITOR
	static auto LoadThunk = [] (const FSerializeOverrideContext& Context)
	{
		switch (Context.Type)
		{
		case FSerializeOverrideContext::EType::OBJECT:		return SerializeObject(Context);
		case FSerializeOverrideContext::EType::PROPERTIES:	return SerializeProperties(Context);
		}
		return false;
	};

	static auto SaveThunk = [] (const FSerializeOverrideContext& Context)
	{
		if (Context.Type != FSerializeOverrideContext::EType::WRITE)
		{
			return false;
		}

		SerializeSave(Context);
		return true;
	};

	static auto LoadSaveThunk = [] (const FSerializeOverrideContext& Context)
	{
		return SaveThunk(Context) ? true : LoadThunk(Context);
	};

	decltype(GSerializeOverride) Thunk = nullptr;

	if (bLoad)
	{
		Thunk = LoadThunk;
	}

	if (bSave)
	{
		Thunk = (Thunk != nullptr) ? LoadSaveThunk : SaveThunk;
	}

	GSerializeOverride = Thunk;

	if (bLoad || bSave || IsNessCommandlineEnabled())
	{
		GTypeHook = [](const FTypeHookContext& Context)
		{
			switch (Context.Type)
			{
			case FTypeHookContext::EType::Registered:	NotifyTypeRegistered(Context.Field); break;
			case FTypeHookContext::EType::Unregistered:	NotifyTypeUnregistered(Context.Field); break;
			}
		};
	}
#endif // WITH_EDITOR
}

} // namespace UE::Ness

#endif // UE_WITH_NESS
