// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraTypeRegistry.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "AutoRTFM.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainersFwd.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/LazySingleton.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringOutputDevice.h"
#include "NiagaraDataInterfaceBase.h"
#include "NiagaraDebugVis.h"
#include "NiagaraEvents.h"
#include "NiagaraSimCache.h"
#include "UObject/BaseStructure.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectBaseUtility.h"
#include "UObject/UObjectGlobals.h"
#include <atomic>

namespace NiagaraTypeRegistryLocal
{
	// Identity of a registered type: the names of the object and its outers, plus the flags and underlying type. Using names
	// rather than the object pointer lets a type recreated at the same path (a remounted plugin, a reinstanced struct) get its
	// old slot back.
	struct FTypeDefProjection
	{
	public:
		explicit FTypeDefProjection(const FNiagaraTypeDefinition& TypeDef)
			: TypeFlags(TypeDef.GetFlags())
			, UnderlyingType(TypeDef.UnderlyingType)
		{
			for (const UObject* ChainObject = TypeDef.ClassStructOrEnum; ChainObject; ChainObject = ChainObject->GetOuter())
			{
				NameChain.Add(ChainObject->GetFName());
			}
		}

	private:
		TArray<FName, TInlineAllocator<4>> NameChain;
		const uint32 TypeFlags;
		const uint32 UnderlyingType;

		friend uint32 GetTypeHash(const FTypeDefProjection& TypeProjection)
		{
			uint32 TypeHash = HashCombineFast(TypeProjection.TypeFlags, TypeProjection.UnderlyingType);

			for (const FName NameElement : TypeProjection.NameChain)
			{
				TypeHash = HashCombineFast(GetTypeHash(NameElement), TypeHash);
			}

			return TypeHash;
		}

		friend bool operator==(const FTypeDefProjection& Lhs, const FTypeDefProjection& Rhs)
		{
			return Lhs.TypeFlags == Rhs.TypeFlags
				&& Lhs.UnderlyingType == Rhs.UnderlyingType
				&& Lhs.NameChain == Rhs.NameChain;
		}
	};

	// The contents of one slot. Once published an entry is never freed while the registry exists, so readers can hold a
	// reference to it indefinitely; any change publishes a replacement. Readers only write the definition's lazily cached
	// values (its size, alignment and slot index), with relaxed atomics that always store the same value. The registry's
	// one write is clearing the object of a replaced entry when GC is about to destroy it (ClearDestroyedRetiredObjects),
	// so a reference held from before the replacement reads as an invalid type instead of pointing at freed memory.
	struct FEntry
	{
		// Must stay the first member: the natvis visualizer reads an entry pointer as a definition pointer
		FNiagaraTypeDefinition Definition;
		FNiagaraLwcStructConverter StructConverter;
		// Set once the type's plugin is unmounted: the registry no longer roots the object and the type lists skip it, but
		// handles still resolve to it until GC destroys the object or the type is registered again at its path.
		bool bUnmounted = false;
	};

	constexpr int32 SlotsPerChunkLog2 = 9;
	constexpr int32 SlotsPerChunk = 1 << SlotsPerChunkLog2;
	constexpr int32 NumFixedChunks = 16;
	constexpr int32 MinPointerCacheBucketsLog2 = 10;

	struct FChunk
	{
		std::atomic<const FEntry*> Slots[SlotsPerChunk] = {};
		// Only set on overflow chunks: the chunk after this one, published once
		std::atomic<FChunk*> NextOverflow = nullptr;
	};

	// Constant-initialized, so lookups are safe before any dynamic initializer has run. A chunk pointer is published once
	// and never changes until the registry is torn down.
	std::atomic<FChunk*> GChunks[NumFixedChunks] = {};
	// The chunks past the fixed table, linked in slot order. Only slots past the fixed table pay for walking the list.
	std::atomic<FChunk*> GOverflowChunks = nullptr;
	std::atomic<int32> GNumSlots = 0;

	// Lock-free map from (object, flags, underlying type) to slot index, for definitions that don't carry a cached index
	// (for example ones rebuilt by serialization). Buckets only ever go from empty to an index, and every hit is checked
	// against the slot's current definition, so a bucket left over from an invalidated or rebound slot just misses.
	struct FPointerCacheTable
	{
		// Probing wraps with Mask, so the bucket count must be a power of two; taking its log2 makes that the only option.
		explicit FPointerCacheTable(int32 NumBucketsLog2)
			: Mask((1u << NumBucketsLog2) - 1)
			, Buckets(MakeUnique<std::atomic<int32>[]>(Mask + 1))
		{
			for (uint32 BucketIndex = 0; BucketIndex <= Mask; ++BucketIndex)
			{
				Buckets[BucketIndex].store(INDEX_NONE, std::memory_order_relaxed);
			}
		}

		uint32 Mask;
		TUniquePtr<std::atomic<int32>[]> Buckets;
	};

	std::atomic<const FPointerCacheTable*> GPointerCache = nullptr;

	const FChunk* LoadChunk(int32 Index)
	{
		if (Index < 0)
		{
			return nullptr;
		}
		const int32 ChunkIndex = Index >> SlotsPerChunkLog2;
		if (ChunkIndex < NumFixedChunks)
		{
			return GChunks[ChunkIndex].load(std::memory_order_acquire);
		}
		// Ends at the last published chunk, so an index past the end costs one pass over the list rather than a bad read
		const FChunk* Chunk = GOverflowChunks.load(std::memory_order_acquire);
		for (int32 OverflowChunkIndex = NumFixedChunks; Chunk && OverflowChunkIndex < ChunkIndex; ++OverflowChunkIndex)
		{
			Chunk = Chunk->NextOverflow.load(std::memory_order_acquire);
		}
		return Chunk;
	}

	const FEntry* LoadEntry(int32 Index)
	{
		const FChunk* Chunk = LoadChunk(Index);
		return Chunk ? Chunk->Slots[Index & (SlotsPerChunk - 1)].load(std::memory_order_acquire) : nullptr;
	}

	uint32 HashPointerKey(const FNiagaraTypeDefinition& Type)
	{
		return HashCombineFast(GetTypeHash(Type.ClassStructOrEnum), HashCombineFast(uint32(Type.UnderlyingType), uint32(Type.GetFlags())));
	}

	int32 FindInPointerCache(const FPointerCacheTable& Table, const FNiagaraTypeDefinition& Type)
	{
		const uint32 Hash = HashPointerKey(Type);
		for (uint32 Probe = 0; Probe <= Table.Mask; ++Probe)
		{
			const int32 Index = Table.Buckets[(Hash + Probe) & Table.Mask].load(std::memory_order_acquire);
			if (Index == INDEX_NONE)
			{
				return INDEX_NONE;
			}
			// GetTypeHash covers the path name hash, which keeps a renamed object from matching the slot of its old path; a miss
			// falls back to the path key
			const FEntry* Entry = LoadEntry(Index);
			if (Entry && Entry->Definition == Type && GetTypeHash(Entry->Definition) == GetTypeHash(Type))
			{
				return Index;
			}
		}
		return INDEX_NONE;
	}

	int32 FindInPointerCache(const FNiagaraTypeDefinition& Type)
	{
		const FPointerCacheTable* Table = GPointerCache.load(std::memory_order_acquire);
		return Table ? FindInPointerCache(*Table, Type) : INDEX_NONE;
	}

	// Getting the objects through StaticStruct/StaticClass/T*Structure::Get constructs them on demand, so this works from a
	// CDO constructor that runs before Niagara's StartupModule. Structs skip the Niagara-friendly check, which isn't part of a
	// type's identity and may need state that isn't initialized yet.
	TArray<FNiagaraTypeDefinition> MakeCoreTypes()
	{
		struct FCoreTypeSource
		{
			ENiagaraCoreType Type;
			UObject* Object;
		};

		const FCoreTypeSource Sources[] =
		{
			{ ENiagaraCoreType::ParameterMap,			FNiagaraParameterMap::StaticStruct() },
			{ ENiagaraCoreType::ID,						FNiagaraID::StaticStruct() },
			{ ENiagaraCoreType::RandInfo,				FNiagaraRandInfo::StaticStruct() },
			{ ENiagaraCoreType::Numeric,				FNiagaraNumeric::StaticStruct() },
			{ ENiagaraCoreType::Float,					FNiagaraFloat::StaticStruct() },
			{ ENiagaraCoreType::Bool,					FNiagaraBool::StaticStruct() },
			{ ENiagaraCoreType::Int,					FNiagaraInt32::StaticStruct() },
			{ ENiagaraCoreType::Vec2,					TVariantStructure<FVector2f>::Get() },
			{ ENiagaraCoreType::Vec3,					TVariantStructure<FVector3f>::Get() },
			{ ENiagaraCoreType::Vec4,					TVariantStructure<FVector4f>::Get() },
			{ ENiagaraCoreType::Color,					TBaseStructure<FLinearColor>::Get() },
			{ ENiagaraCoreType::Position,				FNiagaraPosition::StaticStruct() },
			{ ENiagaraCoreType::Quat,					TVariantStructure<FQuat4f>::Get() },
			{ ENiagaraCoreType::Matrix4,				FNiagaraMatrix::StaticStruct() },
			{ ENiagaraCoreType::Wildcard,				FNiagaraWildcard::StaticStruct() },
			{ ENiagaraCoreType::Half,					FNiagaraHalf::StaticStruct() },
			{ ENiagaraCoreType::HalfVec2,				FNiagaraHalfVector2::StaticStruct() },
			{ ENiagaraCoreType::HalfVec3,				FNiagaraHalfVector3::StaticStruct() },
			{ ENiagaraCoreType::HalfVec4,				FNiagaraHalfVector4::StaticStruct() },
			{ ENiagaraCoreType::UObject,				UObject::StaticClass() },
			{ ENiagaraCoreType::UMaterial,				UMaterialInterface::StaticClass() },
			{ ENiagaraCoreType::UTexture,				UTexture::StaticClass() },
			{ ENiagaraCoreType::UTextureRenderTarget,	UTextureRenderTarget::StaticClass() },
			{ ENiagaraCoreType::UStaticMesh,			UStaticMesh::StaticClass() },
			{ ENiagaraCoreType::USimCache,				UNiagaraSimCache::StaticClass() },
			{ ENiagaraCoreType::CollisionEvent,			FNiagaraCollisionEventPayload::StaticStruct() },
			{ ENiagaraCoreType::Double,					FNiagaraDouble::StaticStruct() },
			{ ENiagaraCoreType::Vector2D,				TBaseStructure<FVector2D>::Get() },
			{ ENiagaraCoreType::Vector,					TBaseStructure<FVector>::Get() },
			{ ENiagaraCoreType::Vector4,				TBaseStructure<FVector4>::Get() },
			{ ENiagaraCoreType::QuatD,					TBaseStructure<FQuat>::Get() },
		};
		static_assert(UE_ARRAY_COUNT(Sources) == int32(ENiagaraCoreType::Count), "Every core type needs exactly one source");

		TArray<FNiagaraTypeDefinition> CoreTypes;
		CoreTypes.Reserve(UE_ARRAY_COUNT(Sources));
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Sources); ++Index)
		{
			const FCoreTypeSource& Source = Sources[Index];
			checkf(Source.Type == ENiagaraCoreType(Index), TEXT("Core type sources must be listed in ENiagaraCoreType order (entry %d)."), Index);
			if (UClass* Class = Cast<UClass>(Source.Object))
			{
				CoreTypes.Add(FNiagaraTypeDefinition(Class));
			}
			else
			{
				CoreTypes.Add(FNiagaraTypeDefinition(CastChecked<UScriptStruct>(Source.Object), FNiagaraTypeDefinition::EAllowUnfriendlyStruct::Allow));
			}
		}
		return CoreTypes;
	}

	const FNiagaraTypeDefinition& GetInvalidTypeDefinition()
	{
		static const FNiagaraTypeDefinition InvalidTypeDefinition;
		return InvalidTypeDefinition;
	}

	void PluginUnmounted(IPlugin& Plugin)
	{
		FNiagaraTypeRegistry::InvalidateTypesByPath(Plugin.GetMountedAssetPath());
	}

	static FDelegateHandle PluginUnmountedHandle;
	static FDelegateHandle PluginMountedHandle;
	static IConsoleCommand* DumpCommand = nullptr;
}

// These globals let the natvis visualizer (Niagara.natvis) reach the registry from any module. GTypeRegistryChunks can be
// declared in each module that wants to debug handles; see UE_VISUALIZERS_HELPERS.
namespace NiagaraDebugVisHelper
{
	const FNiagaraTypeRegistry* GCoreTypeRegistrySingletonPtr = nullptr;
	UE_SELECT_ANY const FNiagaraTypeRegistry*& GTypeRegistrySingletonPtr = GCoreTypeRegistrySingletonPtr;

	// std::atomic<T*> has the layout of T*, so this reads as an array of chunk pointers
	const void* const* GCoreTypeRegistryChunks = reinterpret_cast<const void* const*>(&NiagaraTypeRegistryLocal::GChunks[0]);
	UE_SELECT_ANY const void* const*& GTypeRegistryChunks = GCoreTypeRegistryChunks;
}

// Writer-side state. Every member is guarded by Mutex. Code holding Mutex never creates UObjects, loads packages or waits
// on GC, which keeps AddReferencedObjects (which takes Mutex during GC) deadlock-free.
class FNiagaraTypeRegistry::FImpl
{
public:
	enum class ECategoryList : uint8
	{
		UserVariable,
		SystemVariable,
		EmitterVariable,
		ParticleVariable,
		Parameter,
		Payload,
		UserDefined,
		Numeric,
		Index,
		Num
	};

	// Reconciles each slot with its root after every reachability analysis, and clears replaced entries whose objects are
	// about to be destroyed.
	FImpl()
	{
		PostReachabilityHandle = FCoreUObjectDelegates::PostReachabilityAnalysis.AddRaw(this, &FImpl::ReconcileRootsAfterReachability);
		PostBeginDestroyHandle = FCoreUObjectDelegates::PostGarbageCollectConditionalBeginDestroy.AddRaw(this, &FImpl::ClearDestroyedRetiredObjects);
	}

	// Unpublishes the globals, so a lookup after teardown resolves to nothing instead of freed memory.
	~FImpl()
	{
		FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(PostReachabilityHandle);
		FCoreUObjectDelegates::PostGarbageCollectConditionalBeginDestroy.Remove(PostBeginDestroyHandle);

		NiagaraTypeRegistryLocal::GPointerCache.store(nullptr, std::memory_order_release);
		NiagaraTypeRegistryLocal::GNumSlots.store(0, std::memory_order_release);
		for (std::atomic<NiagaraTypeRegistryLocal::FChunk*>& Chunk : NiagaraTypeRegistryLocal::GChunks)
		{
			Chunk.store(nullptr, std::memory_order_release);
		}
		NiagaraTypeRegistryLocal::GOverflowChunks.store(nullptr, std::memory_order_release);
	}

	// Lock-free lookup of an already registered type: the cached index first, then the pointer cache. Returns the slot index,
	// or INDEX_NONE if neither has it, in which case the caller registers it with RegisterSlow.
	static int32 FindRegisteredIndex(const FNiagaraTypeDefinition& Type)
	{
		using namespace NiagaraTypeRegistryLocal;

		const int32 CachedIndex = LoadCachedIndex(Type);
		if (const FEntry* Entry = LoadEntry(CachedIndex); Entry && Entry->Definition == Type)
		{
			return CachedIndex;
		}

		const int32 Index = FindInPointerCache(Type);
		if (Index != INDEX_NONE)
		{
			StoreCachedIndexOutsideTransaction(Type, Index);
		}
		return Index;
	}

	// Stores Index as Type's cached index, unless inside a transaction: the open must not write memory the closed code owns.
	// A missing cached index only costs the next lookup a pointer-cache probe, so skipping the store is always correct.
	static void StoreCachedIndexOutsideTransaction(const FNiagaraTypeDefinition& Type, int32 Index)
	{
		if (!AutoRTFM::IsTransactional())
		{
			StoreCachedIndex(Type, Index);
		}
	}

	// Publishes the core types at slots [0, ENiagaraCoreType::Count). Every slot allocation goes through RegisterSlow, which
	// calls this first, so no other type can take a core slot.
	void EnsureCoreSeeded()
	{
		using namespace NiagaraTypeRegistryLocal;

		if (bCoreSeeded.load(std::memory_order_acquire))
		{
			return;
		}

		// Outside the lock, because getting the core objects can construct UObjects. If that re-enters the registry, the
		// inner call seeds and this one finds the work done.
		TArray<FNiagaraTypeDefinition> CoreTypes = MakeCoreTypes();

		UE::TUniqueLock Lock(Mutex);
		if (bCoreSeeded.load(std::memory_order_relaxed))
		{
			return;
		}
		checkf(GNumSlots.load(std::memory_order_relaxed) == 0, TEXT("A Niagara type was registered before the core types were seeded."));
		for (const FNiagaraTypeDefinition& CoreType : CoreTypes)
		{
			InsertPointerCacheLocked(AllocateSlotLocked(FTypeDefProjection(CoreType), CoreType));
		}
		bCoreSeeded.store(true, std::memory_order_release);
	}

	// Registers Type under the lock: finds the slot for its identity, rebinding it if it was invalidated or its object was
	// recreated, or allocates a new one. Returns the slot index, never INDEX_NONE.
	AUTORTFM_OPEN int32 RegisterSlow(const FNiagaraTypeDefinition& Type)
	{
		using namespace NiagaraTypeRegistryLocal;

		EnsureCoreSeeded();
		FTypeDefProjection Key(Type);

		UE::TUniqueLock Lock(Mutex);

		int32 Index = INDEX_NONE;
		if (const int32* ExistingIndex = KeyToIndex.Find(Key))
		{
			Index = *ExistingIndex;
			if (!(LoadEntry(Index)->Definition == Type))
			{
				// The slot was invalidated, or its object was recreated under the same path (a remount or a reload). The same
				// object registered again doesn't end an unmount; only a plugin mount (RemountPaths) does.
				PublishLocked(Index, Type);
			}
		}
		else
		{
			Index = AllocateSlotLocked(MoveTemp(Key), Type);
		}

		InsertPointerCacheLocked(Index);
		StoreCachedIndexOutsideTransaction(Type, Index);
		return Index;
	}

	// Returns the struct converter recorded for Type's identity, or an invalid converter if it has none. Reads the slot
	// record rather than the published entry, so it also works while the slot is invalidated. Doesn't register the type.
	// The converter's steps are allocated in the open, so a transaction that aborts after calling this leaks them.
	AUTORTFM_OPEN FNiagaraLwcStructConverter FindStructConverterByKey(const FNiagaraTypeDefinition& Type)
	{
		const NiagaraTypeRegistryLocal::FTypeDefProjection Key(Type);

		UE::TUniqueLock Lock(Mutex);
		const int32* ExistingIndex = KeyToIndex.Find(Key);
		return ExistingIndex ? Records[*ExistingIndex].StructConverter : FNiagaraLwcStructConverter();
	}

	// Returns true if the module isn't initialized yet, in which case the categorized registration is queued for
	// ProcessRegistryQueue; false if the caller should add the categories now.
	AUTORTFM_OPEN bool QueueIfNotInitialized(const FNiagaraTypeDefinition& Type, ENiagaraTypeRegistryFlags Flags)
	{
		UE::TUniqueLock Lock(Mutex);
		if (bModuleInitialized)
		{
			return false;
		}
		PendingRegistrations.Add({ Type, Flags });
		return true;
	}

	// Marks the module initialized and returns the registrations queued before that, for the caller to process.
	TArray<TPair<FNiagaraTypeDefinition, ENiagaraTypeRegistryFlags>> MarkInitialized()
	{
		UE::TUniqueLock Lock(Mutex);
		bModuleInitialized = true;
		return MoveTemp(PendingRegistrations);
	}

	// Adds Index to every category list that Flags and Type select; a list that already has it is left as is.
	AUTORTFM_OPEN void AddToCategories(int32 Index, const FNiagaraTypeDefinition& Type, ENiagaraTypeRegistryFlags Flags)
	{
		UE::TUniqueLock Lock(Mutex);

		auto AddIf = [this, Index](bool bCondition, ECategoryList List)
		{
			if (bCondition)
			{
				CategoryLists[int32(List)].AddUnique(Index);
			}
		};

		AddIf(EnumHasAnyFlags(Flags, ENiagaraTypeRegistryFlags::AllowUserVariable), ECategoryList::UserVariable);
		AddIf(EnumHasAnyFlags(Flags, ENiagaraTypeRegistryFlags::AllowSystemVariable), ECategoryList::SystemVariable);
		AddIf(EnumHasAnyFlags(Flags, ENiagaraTypeRegistryFlags::AllowEmitterVariable), ECategoryList::EmitterVariable);
		AddIf(EnumHasAnyFlags(Flags, ENiagaraTypeRegistryFlags::AllowParticleVariable), ECategoryList::ParticleVariable);
		AddIf(EnumHasAnyFlags(Flags, ENiagaraTypeRegistryFlags::AllowParameter), ECategoryList::Parameter);
		AddIf(EnumHasAnyFlags(Flags, ENiagaraTypeRegistryFlags::AllowPayload), ECategoryList::Payload);
		AddIf(EnumHasAnyFlags(Flags, ENiagaraTypeRegistryFlags::IsUserDefined), ECategoryList::UserDefined);
		AddIf(FNiagaraTypeDefinition::IsValidNumericInput(Type), ECategoryList::Numeric);
		AddIf(Type.IsIndexType(), ECategoryList::Index);
	}

	// Returns the current definitions of the list's types in the order they were added, skipping invalidated and unmounted ones.
	// The array is allocated in the open, so a transaction that aborts after calling this leaks it.
	AUTORTFM_OPEN TArray<FNiagaraTypeDefinition> GetCategory(ECategoryList List)
	{
		UE::TUniqueLock Lock(Mutex);

		TArray<FNiagaraTypeDefinition> Types;
		Types.Reserve(CategoryLists[int32(List)].Num());
		for (const int32 Index : CategoryLists[int32(List)])
		{
			const NiagaraTypeRegistryLocal::FEntry* Entry = NiagaraTypeRegistryLocal::LoadEntry(Index);
			if (Entry && Entry->Definition.IsValid() && !Entry->bUnmounted)
			{
				Types.Add(Entry->Definition);
			}
		}
		return Types;
	}

	// Removes every user-defined type from all category lists. The slots stay registered.
	AUTORTFM_OPEN void ClearUserDefined()
	{
		UE::TUniqueLock Lock(Mutex);

		TArray<int32>& UserDefined = CategoryLists[int32(ECategoryList::UserDefined)];
		for (int32 ListIndex = 0; ListIndex < int32(ECategoryList::Num); ++ListIndex)
		{
			if (ListIndex != int32(ECategoryList::UserDefined))
			{
				CategoryLists[ListIndex].RemoveAll([&UserDefined](int32 Index) { return UserDefined.Contains(Index); });
			}
		}
		UserDefined.Empty();
	}

	// Sets the slot's LWC struct converter and republishes a live slot so lock-free readers see it. The converter is kept on
	// the slot record, so it survives an invalidation: GetStructConverter reads the record while the slot is invalidated,
	// and a rebind copies it into the new entry.
	AUTORTFM_OPEN void SetStructConverter(int32 Index, const FNiagaraLwcStructConverter& StructConverter)
	{
		UE::TUniqueLock Lock(Mutex);

		Records[Index].StructConverter = StructConverter;
		const NiagaraTypeRegistryLocal::FEntry* Current = NiagaraTypeRegistryLocal::LoadEntry(Index);
		if (Current->Definition.IsValid())
		{
			// Current stays alive (entries are never freed), so publishing a copy of its definition is safe
			PublishLocked(Index, Current->Definition, Current->bUnmounted);
		}
	}

	// Returns true if unmounts are suspended, in which case the paths are processed when the last suspension ends.
	AUTORTFM_OPEN bool QueueUnmountIfSuspended(TConstArrayView<FString> AssetPaths)
	{
		UE::TUniqueLock Lock(Mutex);
		if (UnmountSuspendCount == 0)
		{
			return false;
		}
		PendingUnmountPaths.Append(AssetPaths.GetData(), AssetPaths.Num());
		return true;
	}

	// Defers InvalidatePaths until the matching ResumeUnmount. Suspensions nest.
	AUTORTFM_OPEN void SuspendUnmount()
	{
		UE::TUniqueLock Lock(Mutex);
		++UnmountSuspendCount;
	}

	// Ends one suspension. Returns the paths queued while suspended when the last one ends, otherwise an empty array.
	TArray<FString> ResumeUnmount()
	{
		UE::TUniqueLock Lock(Mutex);
		check(UnmountSuspendCount > 0);
		return --UnmountSuspendCount == 0 ? MoveTemp(PendingUnmountPaths) : TArray<FString>();
	}

	// Unmounts every live slot whose type's package is under one of the paths: the registry drops its root and hides the type
	// from the type lists, but the slot keeps resolving to the object until GC destroys it (ReconcileRootsAfterReachability),
	// so code that resolves the same handle twice sees the same type. Does nothing before the module is initialized.
	AUTORTFM_OPEN void InvalidatePaths(TConstArrayView<FString> AssetPaths)
	{
		using namespace NiagaraTypeRegistryLocal;

		// Reported after the lock is released: an ensure can take long enough to stall every thread resolving a type
		TArray<FString> CategorizedPackageNames;
		ON_SCOPE_EXIT
		{
			for (const FString& CategorizedPackageName : CategorizedPackageNames)
			{
				ensureMsgf(false, TEXT("Niagara type %s was unmounted while still registered for use in the editor."), *CategorizedPackageName);
			}
		};

		UE::TUniqueLock Lock(Mutex);
		if (!bModuleInitialized)
		{
			return;
		}

		TStringBuilder<256> PackageName;
		const int32 NumSlots = GNumSlots.load(std::memory_order_relaxed);
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const FEntry* Entry = LoadEntry(Index);
			if (!Entry->Definition.IsValid() || Entry->bUnmounted)
			{
				continue;
			}

			PackageName.Reset();
			Records[Index].PackageName.ToString(PackageName);
			for (const FString& AssetPath : AssetPaths)
			{
				if (PackageName.ToView().StartsWith(AssetPath))
				{
					// Only implicitly registered types are expected to come from unmountable content; categorized ones
					// would leave the editor's type lists pointing at an invalid type
					if (IsInAnyCategoryLocked(Index))
					{
						CategorizedPackageNames.Add(Records[Index].PackageName.ToString());
					}
					PublishLocked(Index, Entry->Definition, true);
					break;
				}
			}
		}
	}

	// Ends the unmount of every slot under one of the paths whose object outlived it (a native type, or one something else
	// kept alive), rooting and listing it again. A new object at the path doesn't need this: registering it rebinds the
	// slot. Also drops the paths from a suspended unmount, so the resume doesn't unmount a plugin that is mounted again.
	AUTORTFM_OPEN void RemountPaths(TConstArrayView<FString> AssetPaths)
	{
		using namespace NiagaraTypeRegistryLocal;

		UE::TUniqueLock Lock(Mutex);
		PendingUnmountPaths.RemoveAll([AssetPaths](const FString& PendingPath) { return AssetPaths.Contains(PendingPath); });

		TStringBuilder<256> PackageName;
		const int32 NumSlots = GNumSlots.load(std::memory_order_relaxed);
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const FEntry* Entry = LoadEntry(Index);
			if (!Entry->bUnmounted)
			{
				continue;
			}

			PackageName.Reset();
			Records[Index].PackageName.ToString(PackageName);
			for (const FString& AssetPath : AssetPaths)
			{
				if (PackageName.ToView().StartsWith(AssetPath))
				{
					// PublishLocked invalidates the slot instead if the object has since been marked as garbage
					PublishLocked(Index, Entry->Definition);
					break;
				}
			}
		}
	}

	// Logs every slot and the registry's counters (fx.Niagara.TypeRegistry.Dump).
	void Dump(FOutputDevice& Ar)
	{
		// Collected under the lock and written after it, so a slow output device doesn't hold up threads resolving types
		FStringOutputDevice Lines;
		Lines.SetAutoEmitLineTerminator(true);
		DumpLocked(Lines);
		Ar.Log(*Lines);
	}

	void DumpLocked(FOutputDevice& Ar)
	{
		using namespace NiagaraTypeRegistryLocal;

		UE::TUniqueLock Lock(Mutex);
		const int32 NumSlots = GNumSlots.load(std::memory_order_relaxed);
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const FEntry* Entry = LoadEntry(Index);
			TStringBuilder<64> Categories;
			for (int32 ListIndex = 0; ListIndex < int32(ECategoryList::Num); ++ListIndex)
			{
				Categories << (CategoryLists[ListIndex].Contains(Index) ? TEXT('1') : TEXT('0'));
			}
			Ar.Logf(TEXT("%5d %-7s Flags=%d Underlying=%d Converter=%d Categories=%s %s"), Index,
				!Entry->Definition.IsValid() ? TEXT("invalid") : Entry->bUnmounted ? TEXT("unmount") : TEXT("live"), int32(Entry->Definition.GetFlags()), int32(Entry->Definition.UnderlyingType),
				Entry->StructConverter.IsValid() ? 1 : 0, Categories.ToString(),
				Entry->Definition.IsValid() ? *Entry->Definition.ClassStructOrEnum->GetPathName() : *Records[Index].PackageName.ToString());
		}

		const FPointerCacheTable* Table = GPointerCache.load(std::memory_order_relaxed);
		Ar.Logf(TEXT("%d slots in %d chunks, %d retired entries (%d still naming an object), pointer cache %d of %d buckets used (%d tables built), %d pending registrations, unmount suspend count %d"),
			NumSlots, OwnedChunks.Num(), NumRetiredEntries, RetiredEntriesWithObjects.Num(), NumPointerCacheEntries, Table ? int32(Table->Mask + 1) : 0, OwnedPointerCacheTables.Num(),
			PendingRegistrations.Num(), UnmountSuspendCount);
	}

	// Keeps the objects of live slots from being collected.
	void AddReferencedObjects(FReferenceCollector& Collector)
	{
		UE::TUniqueLock Lock(Mutex);
		Collector.AddReferencedObjects(GCRoots);
	}

	// Only the object changes, so a reader that races this sees fields consistent with either the old object or null
	// (IsValid() reads the object, and GetClass() and GetEnum() accept null). The object is unreachable, so no reader that
	// roots it, as compile digests do, can be using it; one that doesn't was reading an object GC is about to free either way.
	// Readers read the object once (FNiagaraTypeDefinition::GetName), so seeing null never leads to a dereference.
	//
	// The race is deliberate: an aligned pointer-sized store doesn't tear, and readers stay plain loads so that copies and
	// name lookups don't pay for atomics. The handle is stored directly because TObjectPtr's assignment isn't inlined into a
	// TSAN_SAFE function, and its store would stay instrumented. Every object handle is one word, null being zero.
	static TSAN_SAFE void ClearObjectForReaders(FNiagaraTypeDefinition& Definition)
	{
		static_assert(sizeof(Definition.ClassStructOrEnum) == sizeof(UPTRINT));
		*reinterpret_cast<UPTRINT*>(&Definition.ClassStructOrEnum) = 0;
	}

	// Clears the object of every replaced entry whose object this GC is about to destroy. A replaced entry is no longer in
	// a slot, but a reader may still hold a reference from before (an unmount, a GC invalidation or a rebind), and once the
	// object is freed or its memory reused, that reference would name a dead or unrelated object.
	//
	// Runs from PostGarbageCollectConditionalBeginDestroy. UnhashUnreachableObjects only broadcasts it after the gather is
	// complete, so every object this GC destroys is already flagged unreachable, and objects are only freed after unhashing
	// finishes, so none is freed yet. With incremental unhashing it runs once per unhash pass, and each run rescans the
	// list, so entries retired between passes are caught too.
	//
	// First it invalidates any live slot whose object is unreachable. That only happens when a type was rooted after the
	// registry reported its references for this GC (registered from another thread during reachability analysis), which
	// ReconcileRootsAfterReachability can't see because the root is still set. The replaced entries then go through the list below.
	//
	// A reader still using a doomed type can race the clear, but it sees either the old object or an invalid type (see
	// ClearObjectForReaders). It was already using an object GC is about to free, so without the clear it would read freed
	// memory instead.
	void ClearDestroyedRetiredObjects()
	{
		using namespace NiagaraTypeRegistryLocal;

		UE::TUniqueLock Lock(Mutex);
		const int32 NumSlots = GNumSlots.load(std::memory_order_relaxed);
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const UObject* Object = LoadEntry(Index)->Definition.ClassStructOrEnum;
			if (Object && Object->IsUnreachable())
			{
				PublishInvalidLocked(Index);
			}
		}

		RetiredEntriesWithObjects.RemoveAllSwap([](FEntry* Entry)
		{
			if (Entry->Definition.ClassStructOrEnum->IsUnreachable())
			{
				ClearObjectForReaders(Entry->Definition);
				return true;
			}
			return false;
		});
	}

	// Whether ReconcileRootsAfterReachability will change a slot that a live compile could be reading: a replaced root, a
	// garbage object whose root GC will clear, or a garbage unmounted object. An unmounted slot whose object becomes
	// unreachable is also invalidated, but a compile roots the types it uses, so that can't happen under one.
	bool HasChangesPendingReconcile()
	{
		using namespace NiagaraTypeRegistryLocal;

		const bool bGarbageEliminationEnabled = UObjectBaseUtility::IsGarbageEliminationEnabled();
		UE::TUniqueLock Lock(Mutex);
		const int32 NumSlots = GNumSlots.load(std::memory_order_relaxed);
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const FEntry* Entry = LoadEntry(Index);
			const UObject* EntryObject = Entry->Definition.ClassStructOrEnum;
			const bool bGarbage = EntryObject && !IsValid(EntryObject);
			if (Entry->bUnmounted ? bGarbage : (GCRoots[Index] != EntryObject || (bGarbage && bGarbageEliminationEnabled)))
			{
				return true;
			}
		}
		return false;
	}

	// Brings every slot back in line with its root after reachability analysis, before anything is purged. A root can change
	// without the registry writing it: GC clears the root of a garbage type (with gc.GarbageEliminationEnabled), and the
	// editor's reference replacement (package reload, force delete, consolidation) rewrites roots through
	// AddReferencedObjects. Either way the entry still names an object the registry no longer roots, which the purge may
	// destroy. A root replaced by the same kind of object at the slot's path (a reloaded package) rebinds the slot to it;
	// any other change invalidates the slot and drops the root. An unmounted slot has no root by design; it's invalidated
	// once its object is unreachable or garbage.
	void ReconcileRootsAfterReachability()
	{
		using namespace NiagaraTypeRegistryLocal;

		UE::TUniqueLock Lock(Mutex);
		const int32 NumSlots = GNumSlots.load(std::memory_order_relaxed);
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const FEntry* Entry = LoadEntry(Index);
			const FNiagaraTypeDefinition& Current = Entry->Definition;
			UObject* Root = GCRoots[Index];
			UObject* EntryObject = Current.ClassStructOrEnum;
			if (Entry->bUnmounted)
			{
				if (!IsValid(EntryObject) || EntryObject->IsUnreachable())
				{
					PublishInvalidLocked(Index);
				}
				continue;
			}

			if (Root == EntryObject)
			{
				continue;
			}

			// Nothing is freed until the purge, so the entry's object can still be read here
			if (Root && EntryObject && Root->GetClass() == EntryObject->GetClass())
			{
				FNiagaraTypeDefinition Rebound = Current;
				Rebound.ClassStructOrEnum = Root;
				Rebound.GeneratePathNameHash();
				Rebound.Size = INDEX_NONE;
				Rebound.Alignment = INDEX_NONE;
				if (FTypeDefProjection(Rebound) == Records[Index].Key)
				{
					PublishLocked(Index, Rebound);
					InsertPointerCacheLocked(Index);
					continue;
				}
			}
			PublishInvalidLocked(Index);
		}
	}

private:
	// Functions ending in Locked must be called with Mutex held.
	struct FSlotRecord
	{
		NiagaraTypeRegistryLocal::FTypeDefProjection Key;
		FName PackageName;
		// Kept here so it survives an unmount and is restored when the slot is rebound
		FNiagaraLwcStructConverter StructConverter;
	};

	// Appends a slot for Key, publishes Type in it and returns its index.
	int32 AllocateSlotLocked(NiagaraTypeRegistryLocal::FTypeDefProjection&& Key, const FNiagaraTypeDefinition& Type)
	{
		using namespace NiagaraTypeRegistryLocal;

		const int32 Index = GNumSlots.load(std::memory_order_relaxed);
		const int32 ChunkIndex = Index >> SlotsPerChunkLog2;
		if (ChunkIndex == OwnedChunks.Num())
		{
			FChunk* NewChunk = OwnedChunks.Add_GetRef(MakeUnique<FChunk>()).Get();
			std::atomic<FChunk*>& Link = ChunkIndex < NumFixedChunks ? GChunks[ChunkIndex]
				: ChunkIndex == NumFixedChunks ? GOverflowChunks
				: OwnedChunks[ChunkIndex - 1]->NextOverflow;
			Link.store(NewChunk, std::memory_order_release);
		}

		KeyToIndex.Add(Key, Index);
		Records.Add({ MoveTemp(Key), NAME_None, FNiagaraLwcStructConverter() });
		GCRoots.Add(nullptr);
		PublishLocked(Index, Type);

		// Scans read the count, so it's raised only after the slot is published
		GNumSlots.store(Index + 1, std::memory_order_release);
		return Index;
	}

	// Publishes a new entry for Type at Index, roots its object and records its package. The replaced entry is retired, not freed.
	// An object that is garbage or unreachable gets the slot invalidated instead. With gc.GarbageEliminationEnabled on, GC
	// clears a garbage object's root during reachability analysis (with it off, the root keeps the object alive), but
	// PostReachabilityAnalysis (ReconcileRootsAfterReachability) only runs after the GC lock is released, and the purge comes later
	// still. Rooting the object again in that window would keep the slot live, so ReconcileRootsAfterReachability would skip it and
	// the purge would leave the entry pointing at freed memory. An unmounted entry leaves the object unrooted.
	void PublishLocked(int32 Index, const FNiagaraTypeDefinition& Type, bool bUnmounted = false)
	{
		using namespace NiagaraTypeRegistryLocal;

		UObject* Object = Type.ClassStructOrEnum;
		if (Object && !IsValid(Object))
		{
			PublishInvalidLocked(Index);
			return;
		}

		TUniquePtr<FEntry> NewEntry = MakeUnique<FEntry>();
		NewEntry->Definition = Type;
		StoreCachedIndex(NewEntry->Definition, Index);
		NewEntry->StructConverter = Records[Index].StructConverter;
		NewEntry->bUnmounted = bUnmounted;

		GCRoots[Index] = bUnmounted ? nullptr : Object;
		Records[Index].PackageName = Object ? Object->GetPackage()->GetFName() : NAME_None;

		StoreSlotLocked(Index, NewEntry.Get());
		OwnedEntries.Add(MoveTemp(NewEntry));
	}

	// Points the slot at InvalidEntry and drops its root. Its identity stays in KeyToIndex, so registering it again rebinds this slot.
	void PublishInvalidLocked(int32 Index)
	{
		GCRoots[Index] = nullptr;
		StoreSlotLocked(Index, &InvalidEntry);
	}

	// Publishes Entry in the slot with release ordering, counting the entry it replaces as retired.
	void StoreSlotLocked(int32 Index, const NiagaraTypeRegistryLocal::FEntry* Entry)
	{
		using namespace NiagaraTypeRegistryLocal;

		std::atomic<const FEntry*>& Slot = OwnedChunks[Index >> SlotsPerChunkLog2]->Slots[Index & (SlotsPerChunk - 1)];
		const FEntry* Previous = Slot.load(std::memory_order_relaxed);
		if (Previous && Previous != &InvalidEntry)
		{
			++NumRetiredEntries;
			if (Previous->Definition.ClassStructOrEnum)
			{
				// Every entry except InvalidEntry is owned, non-const, by OwnedEntries
				RetiredEntriesWithObjects.Add(const_cast<FEntry*>(Previous));
			}
		}
		Slot.store(Entry, std::memory_order_release);
	}

	// Adds a live slot to the pointer cache, first rebuilding the table if this would make it more than half full.
	void InsertPointerCacheLocked(int32 Index)
	{
		using namespace NiagaraTypeRegistryLocal;

		const FEntry* Entry = LoadEntry(Index);
		if (!Entry->Definition.IsValid())
		{
			return;
		}

		const FPointerCacheTable* Table = GPointerCache.load(std::memory_order_relaxed);
		if (Table == nullptr || (NumPointerCacheEntries + 1) * 2 > int32(Table->Mask + 1))
		{
			Table = RebuildPointerCacheLocked();
		}
		if (TryInsertPointerCacheLocked(*Table, Index, Entry->Definition))
		{
			++NumPointerCacheEntries;
		}
	}

	// Puts Index in the first empty bucket of Type's probe sequence. Returns false if the table already has it.
	static bool TryInsertPointerCacheLocked(const NiagaraTypeRegistryLocal::FPointerCacheTable& Table, int32 Index, const FNiagaraTypeDefinition& Type)
	{
		using namespace NiagaraTypeRegistryLocal;

		const uint32 Hash = HashPointerKey(Type);
		for (uint32 Probe = 0; Probe <= Table.Mask; ++Probe)
		{
			std::atomic<int32>& Bucket = Table.Buckets[(Hash + Probe) & Table.Mask];
			const int32 BucketIndex = Bucket.load(std::memory_order_relaxed);
			if (BucketIndex == INDEX_NONE)
			{
				Bucket.store(Index, std::memory_order_release);
				return true;
			}
			if (BucketIndex == Index)
			{
				return false;
			}
		}
		checkNoEntry();
		return false;
	}

	// Builds a table at most a quarter full from the live slots, dropping buckets left over from invalidated or rebound
	// slots, publishes it and returns it. The old table is kept, because readers may still be probing it.
	const NiagaraTypeRegistryLocal::FPointerCacheTable* RebuildPointerCacheLocked()
	{
		using namespace NiagaraTypeRegistryLocal;

		const int32 NumSlots = GNumSlots.load(std::memory_order_relaxed);
		const int32 NumBucketsLog2 = FMath::Max(MinPointerCacheBucketsLog2, int32(FMath::CeilLogTwo(uint32(NumSlots) * 4)));
		FPointerCacheTable* NewTable = OwnedPointerCacheTables.Add_GetRef(MakeUnique<FPointerCacheTable>(NumBucketsLog2)).Get();

		NumPointerCacheEntries = 0;
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const FEntry* Entry = LoadEntry(Index);
			if (Entry->Definition.IsValid() && TryInsertPointerCacheLocked(*NewTable, Index, Entry->Definition))
			{
				++NumPointerCacheEntries;
			}
		}

		GPointerCache.store(NewTable, std::memory_order_release);
		return NewTable;
	}

	// Returns true if Index is in any category list.
	bool IsInAnyCategoryLocked(int32 Index) const
	{
		for (const TArray<int32>& List : CategoryLists)
		{
			if (List.Contains(Index))
			{
				return true;
			}
		}
		return false;
	}

	// Held by every writer. It guards the members below unless they say otherwise, and it serializes writes to the lock-free
	// globals in NiagaraTypeRegistryLocal (chunks, slots, GNumSlots, GPointerCache), which readers load without it.
	UE::FMutex Mutex;

	// Written under Mutex; also read without it, on EnsureCoreSeeded's fast path.
	std::atomic<bool> bCoreSeeded = false;

	// Records and GCRoots are indexed by slot.
	TArray<FSlotRecord> Records;
	TArray<TObjectPtr<UObject>> GCRoots;
	TMap<NiagaraTypeRegistryLocal::FTypeDefProjection, int32> KeyToIndex;
	TArray<int32> CategoryLists[int32(ECategoryList::Num)];

	// Every entry, chunk and pointer-cache table ever published, so references handed to readers stay valid until teardown
	TArray<TUniquePtr<NiagaraTypeRegistryLocal::FEntry>> OwnedEntries;
	TArray<TUniquePtr<NiagaraTypeRegistryLocal::FChunk>> OwnedChunks;
	TArray<TUniquePtr<NiagaraTypeRegistryLocal::FPointerCacheTable>> OwnedPointerCacheTables;
	int32 NumPointerCacheEntries = 0;
	int32 NumRetiredEntries = 0;
	// Replaced entries that still name an object, for ClearDestroyedRetiredObjects. Entries leave it once their object is destroyed.
	TArray<NiagaraTypeRegistryLocal::FEntry*> RetiredEntriesWithObjects;

	// What invalidated slots point at. Not guarded: it never changes.
	NiagaraTypeRegistryLocal::FEntry InvalidEntry;

	// In a packaged game CDOs can be created before the Niagara module is initialized. The SWC struct builder needs other
	// Niagara types, so categorized registrations wait for ProcessRegistryQueue.
	TArray<TPair<FNiagaraTypeDefinition, ENiagaraTypeRegistryFlags>> PendingRegistrations;
	bool bModuleInitialized = false;

	int32 UnmountSuspendCount = 0;
	TArray<FString> PendingUnmountPaths;

	// Not guarded: only the constructor and destructor touch it.
	FDelegateHandle PostReachabilityHandle;
	FDelegateHandle PostBeginDestroyHandle;

	friend class FNiagaraTypeRegistry;
};

int32 FNiagaraTypeRegistry::LoadCachedIndex(const FNiagaraTypeDefinition& Type)
{
	return FPlatformAtomics::AtomicRead_Relaxed(&Type.RegisteredTypeDefIndex);
}

void FNiagaraTypeRegistry::StoreCachedIndex(const FNiagaraTypeDefinition& Type, int32 Index)
{
	FPlatformAtomics::AtomicStore_Relaxed(&Type.RegisteredTypeDefIndex, Index);
}

UNiagaraDataInterfaceBase* FNiagaraTypeRegistry::GetDefaultDataInterfaceByName(const FString& DIClassName)
{
	UClass* DIClass = nullptr;
	ForEachRegisteredTypeInternal([&DIClass, &DIClassName](const FNiagaraTypeDefinition& Type) -> bool
	{
		if (Type.IsDataInterface())
		{
			UClass* FoundDIClass = Type.GetClass();
			if (FoundDIClass && (FoundDIClass->GetName() == DIClassName || FoundDIClass->GetFullName() == DIClassName))
			{
				DIClass = FoundDIClass;
				return false;
			}
		}
		return true;
	});

	// Consider the possibility of a redirector pointing to a new location..
	if (DIClass == nullptr)
	{
		FCoreRedirectObjectName OldObjName;
		OldObjName.ObjectName = *DIClassName;
		FCoreRedirectObjectName NewObjName = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Class, OldObjName);
		if (NewObjName.IsValid() && OldObjName != NewObjName)
		{
			return GetDefaultDataInterfaceByName(NewObjName.ObjectName.ToString());
		}
	}

	if (DIClass)
	{
		return CastChecked<UNiagaraDataInterfaceBase>(DIClass->GetDefaultObject(false)); // We wouldn't be registered if the CDO had not already been created...
	}

	return nullptr;
}

// Holds references to the classes, enums and structs of registered types. If one is forcibly deleted, its slot is
// invalidated after reachability analysis, and resolving it returns an invalid type.
void FNiagaraTypeRegistry::AddReferencedObjects(FReferenceCollector& Collector)
{
	Impl->AddReferencedObjects(Collector);
}

FString FNiagaraTypeRegistry::GetReferencerName() const
{
	return TEXT("FNiagaraTypeRegistry");
}

FNiagaraTypeRegistry::FNiagaraTypeRegistry()
	: Impl(MakePimpl<FImpl>())
{
	NiagaraDebugVisHelper::GCoreTypeRegistrySingletonPtr = this;
}

FNiagaraTypeRegistry::~FNiagaraTypeRegistry()
{
	NiagaraDebugVisHelper::GCoreTypeRegistrySingletonPtr = nullptr;
}

FNiagaraTypeRegistry& FNiagaraTypeRegistry::Get()
{
	return TLazySingleton<FNiagaraTypeRegistry>::Get();
}

void FNiagaraTypeRegistry::Init()
{
	IPluginManager& PluginManager = IPluginManager::Get();
	NiagaraTypeRegistryLocal::PluginUnmountedHandle = PluginManager.OnPluginUnmounted().AddStatic(NiagaraTypeRegistryLocal::PluginUnmounted);
	NiagaraTypeRegistryLocal::PluginMountedHandle = PluginManager.OnNewPluginContentMounted().AddLambda([](IPlugin& Plugin)
	{
		Get().Impl->RemountPaths({ Plugin.GetMountedAssetPath() });
	});

	NiagaraTypeRegistryLocal::DumpCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("fx.Niagara.TypeRegistry.Dump"),
		TEXT("Lists every slot in the Niagara type registry (index, state, flags, converter, category lists) and the registry's memory counters."),
		FConsoleCommandWithOutputDeviceDelegate::CreateLambda([](FOutputDevice& Ar)
		{
			Get().Impl->Dump(Ar);
		}));
}

void FNiagaraTypeRegistry::TearDown()
{
	IPluginManager& PluginManager = IPluginManager::Get();
	PluginManager.OnPluginUnmounted().Remove(NiagaraTypeRegistryLocal::PluginUnmountedHandle);
	PluginManager.OnNewPluginContentMounted().Remove(NiagaraTypeRegistryLocal::PluginMountedHandle);
	IConsoleManager::Get().UnregisterConsoleObject(NiagaraTypeRegistryLocal::DumpCommand);
	NiagaraTypeRegistryLocal::DumpCommand = nullptr;

	TLazySingleton<FNiagaraTypeRegistry>::TearDown();
}

AUTORTFM_OPEN void FNiagaraTypeRegistry::SuspendPluginUnmount()
{
	Get().Impl->SuspendUnmount();
}

AUTORTFM_OPEN void FNiagaraTypeRegistry::ResumePluginUnmount()
{
	FImpl& Registry = *Get().Impl;
	const TArray<FString> PendingPaths = Registry.ResumeUnmount();
	if (!PendingPaths.IsEmpty())
	{
		Registry.InvalidatePaths(PendingPaths);
	}
}

void FNiagaraTypeRegistry::InvalidateTypesByPath(const FString& AssetPath)
{
	InvalidateTypesByPaths({ AssetPath });
}

AUTORTFM_OPEN void FNiagaraTypeRegistry::InvalidateTypesByPaths(TConstArrayView<FString> AssetPaths)
{
	if (AssetPaths.IsEmpty())
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(NiagaraTypeRegistry_InvalidateTypesByPaths);

	FImpl& Registry = *Get().Impl;
	if (!Registry.QueueUnmountIfSuspended(AssetPaths))
	{
		Registry.InvalidatePaths(AssetPaths);
	}
}

AUTORTFM_OPEN int32 FNiagaraTypeRegistry::RegisterTypeInternal(const FNiagaraTypeDefinition& NewType)
{
	if (!NewType.IsValid())
	{
		return INDEX_NONE;
	}

	const int32 Index = FImpl::FindRegisteredIndex(NewType);
	return Index != INDEX_NONE ? Index : Get().Impl->RegisterSlow(NewType);
}

AUTORTFM_OPEN const FNiagaraTypeDefinition& FNiagaraTypeRegistry::GetRegisteredType(int32 TypeIndex)
{
	const NiagaraTypeRegistryLocal::FEntry* Entry = NiagaraTypeRegistryLocal::LoadEntry(TypeIndex);
	if (Entry == nullptr && uint32(TypeIndex) < uint32(ENiagaraCoreType::Count))
	{
		// A core handle needs no registration, so it can be resolved before, or while another thread is, seeding the core slots
		Get().Impl->EnsureCoreSeeded();
		Entry = NiagaraTypeRegistryLocal::LoadEntry(TypeIndex);
	}
	return (Entry && Entry->Definition.IsValid()) ? Entry->Definition : NiagaraTypeRegistryLocal::GetInvalidTypeDefinition();
}

namespace NiagaraTypeRegistryLocal
{
	// Returns true once Predicate accepts the object of a slot, unmounted slots included
	static bool AnySlotObject(TFunctionRef<bool(const UObject&)> Predicate)
	{
		const int32 NumSlots = GNumSlots.load(std::memory_order_acquire);
		for (int32 Index = 0; Index < NumSlots; ++Index)
		{
			const FEntry* Entry = LoadEntry(Index);
			const UObject* Object = Entry ? Entry->Definition.ClassStructOrEnum.Get() : nullptr;
			if (Object && Predicate(*Object))
			{
				return true;
			}
		}
		return false;
	}
}

bool FNiagaraTypeRegistry::AnyRegisteredTypeObject(TFunctionRef<bool(const UObject&)> Predicate)
{
	return NiagaraTypeRegistryLocal::AnySlotObject(Predicate);
}

bool FNiagaraTypeRegistry::IsRegisteredTypeObject(const UObject* Object)
{
	return Object && NiagaraTypeRegistryLocal::AnySlotObject([Object](const UObject& TypeObject)
	{
		return &TypeObject == Object;
	});
}

bool FNiagaraTypeRegistry::HasTypeChangesPendingGC()
{
	return Get().Impl->HasChangesPendingReconcile();
}

void FNiagaraTypeRegistry::ForEachRegisteredTypeInternal(TFunctionRef<bool(const FNiagaraTypeDefinition&)> Func)
{
	const int32 NumSlots = NiagaraTypeRegistryLocal::GNumSlots.load(std::memory_order_acquire);
	for (int32 Index = 0; Index < NumSlots; ++Index)
	{
		const NiagaraTypeRegistryLocal::FEntry* Entry = NiagaraTypeRegistryLocal::LoadEntry(Index);
		if (Entry && Entry->Definition.IsValid() && !Entry->bUnmounted && !Func(Entry->Definition))
		{
			break;
		}
	}
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetRegisteredTypes()
{
	TArray<FNiagaraTypeDefinition> Types;
	ForEachRegisteredTypeInternal([&Types](const FNiagaraTypeDefinition& Type) -> bool
	{
		Types.Add(Type);
		return true;
	});
	return Types;
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetRegisteredUserVariableTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::UserVariable);
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetRegisteredSystemVariableTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::SystemVariable);
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetRegisteredEmitterVariableTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::EmitterVariable);
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetRegisteredParticleVariableTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::ParticleVariable);
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetRegisteredParameterTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::Parameter);
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetRegisteredPayloadTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::Payload);
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetUserDefinedTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::UserDefined);
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetNumericTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::Numeric);
}

TArray<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetIndexTypes()
{
	return Get().Impl->GetCategory(FImpl::ECategoryList::Index);
}

TOptional<FNiagaraTypeDefinition> FNiagaraTypeRegistry::GetRegisteredTypeByName(FName TypeName)
{
	TOptional<FNiagaraTypeDefinition> Result;
	ForEachRegisteredTypeInternal([&Result, TypeName](const FNiagaraTypeDefinition& Type) -> bool
	{
		if (Type.GetFName() == TypeName)
		{
			Result = Type;
			return false;
		}
		return true;
	});
	return Result;
}

AUTORTFM_OPEN void FNiagaraTypeRegistry::ClearUserDefinedRegistry()
{
	// The types stay registered: handles that already store their indices must stay valid, and a type registered again
	// gets the same index.
	Get().Impl->ClearUserDefined();
}

void FNiagaraTypeRegistry::Register(const FNiagaraTypeDefinition& NewType, bool bCanBeParameter, bool bCanBePayload, bool bIsUserDefined)
{
	ENiagaraTypeRegistryFlags Flags =
		ENiagaraTypeRegistryFlags::AllowUserVariable |
		ENiagaraTypeRegistryFlags::AllowSystemVariable |
		ENiagaraTypeRegistryFlags::AllowEmitterVariable;
	if (bCanBeParameter)
	{
		Flags |= ENiagaraTypeRegistryFlags::AllowParameter;
	}
	if (bCanBePayload)
	{
		Flags |= ENiagaraTypeRegistryFlags::AllowPayload;
	}
	if (bIsUserDefined)
	{
		Flags |= ENiagaraTypeRegistryFlags::IsUserDefined;
	}

	Register(NewType, Flags);
}

void FNiagaraTypeRegistry::ProcessRegistryQueue()
{
	for (const TPair<FNiagaraTypeDefinition, ENiagaraTypeRegistryFlags>& Pending : Get().Impl->MarkInitialized())
	{
		Register(Pending.Key, Pending.Value);
	}
}

void FNiagaraTypeRegistry::Register(const FNiagaraTypeDefinition& NewType, ENiagaraTypeRegistryFlags Flags)
{
	if (!NewType.IsValid())
	{
		return;
	}

	// Registered right away, even before module init, so the caller's definition (often a static) gets its cached index
	const int32 TypeIndex = RegisterTypeInternal(NewType);

	FImpl& Registry = *Get().Impl;
	if (Registry.QueueIfNotInitialized(NewType, Flags))
	{
		return;
	}

	if (FNiagaraTypeHelper::IsLWCType(NewType))
	{
		// register the swc type as well if necessary
		FNiagaraTypeDefinition(FNiagaraTypeHelper::GetSWCStruct(NewType.GetScriptStruct()), FNiagaraTypeDefinition::EAllowUnfriendlyStruct::Deny);
	}

	Registry.AddToCategories(TypeIndex, NewType, Flags);
}

bool FNiagaraTypeRegistry::IsStaticPossible(const FNiagaraTypeDefinition& InSrc)
{
	if (InSrc.IsStatic())
	{
		return true;
	}

	bool bStaticTypeFound = false;
	ForEachRegisteredTypeInternal([&InSrc, &bStaticTypeFound](const FNiagaraTypeDefinition& Type) -> bool
	{
		bStaticTypeFound = InSrc.IsSameBaseDefinition(Type) && Type.IsStatic();
		return !bStaticTypeFound;
	});
	return bStaticTypeFound;
}

void FNiagaraTypeRegistry::RegisterStructConverter(const FNiagaraTypeDefinition& SourceType, const FNiagaraLwcStructConverter& StructConverter)
{
	const int32 TypeIndex = RegisterTypeInternal(SourceType);
	if (TypeIndex != INDEX_NONE)
	{
		Get().Impl->SetStructConverter(TypeIndex, StructConverter);
	}
}

FNiagaraLwcStructConverter FNiagaraTypeRegistry::GetStructConverter(const FNiagaraTypeDefinition& SourceType)
{
	if (!SourceType.IsValid())
	{
		return FNiagaraLwcStructConverter();
	}

	// A live entry carries the slot's converter, so the common case needs no lock. An invalidated slot (an unmounted plugin
	// whose type hasn't been registered again) points at InvalidEntry, whose converter is empty, so that case reads the slot
	// record instead.
	const NiagaraTypeRegistryLocal::FEntry* Entry = NiagaraTypeRegistryLocal::LoadEntry(FImpl::FindRegisteredIndex(SourceType));
	if (Entry && Entry->Definition.IsValid())
	{
		return Entry->StructConverter;
	}
	return Get().Impl->FindStructConverterByKey(SourceType);
}

AUTORTFM_OPEN const FNiagaraTypeDefinition& FNiagaraTypeRegistry::GetCoreType(ENiagaraCoreType CoreType)
{
	check(CoreType < ENiagaraCoreType::Count);
	Get().Impl->EnsureCoreSeeded();
	return GetRegisteredType(int32(CoreType));
}

FNiagaraTypeDefinition FNiagaraTypeRegistry::GetTypeForStruct(UScriptStruct* InStruct)
{
	FNiagaraTypeDefinition FoundType;
	ForEachRegisteredTypeInternal([InStruct, &FoundType](const FNiagaraTypeDefinition& Type) -> bool
	{
		if (Type.GetStruct() && Type.GetStruct() == InStruct)
		{
			FoundType = Type;
			return false;
		}
		return true;
	});

	return FoundType.IsValid() ? FoundType : FNiagaraTypeDefinition(InStruct);
}
