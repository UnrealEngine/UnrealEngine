// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

// Experimental - DO NOT USE

#include "AutoRTFM/Defines.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"

struct FVersePathVisitor;
class FSolarisIde;
class FVersePathRegistryTestsBase;
	
namespace UE::VersePathRegistry
{
class FRegistryBuilder;

enum class UE_INTERNAL EAccess : uint8
{
	EpicInternal = 0,
	Scoped,
	Private,
	Protected,
	Internal,
	Public,

	Count
};
ASSETREGISTRY_API const TCHAR* LexToString(EAccess Access);

enum class  UE_INTERNAL EPathKind : uint8
{
	Unknown = 0,
	Module,
	Interface,
	Class,
	Function,
	Data,
	Alias,

	Count
};
ASSETREGISTRY_API const TCHAR* LexToString(EPathKind Kind);

enum class  UE_INTERNAL EFlags : uint8
{
	None		= 0,
	Var			= 1 << 0,
	Abstract	= 1 << 1,

	Count = 3
};
ENUM_CLASS_FLAGS(EFlags);
ASSETREGISTRY_API const TCHAR* LexToString(EFlags Flags);

// To consider: We can likely remove this / convert it into an interned FVersePath type
struct UE_INTERNAL FPathHandle
{
	// Top bit indicates if a flag came from a builder vs the global registry
	static constexpr uint32 BuilderHandleFlag = uint32(1) << uint32(31);
	static constexpr uint32 GenerationMask = BuilderHandleFlag - 1;
	ASSETREGISTRY_API static const FPathHandle Null;

	uint32 Index = 0;
	uint32 Generation = 0;

	bool UEOpEquals(const FPathHandle& Rhs) const
	{
		return Index == Rhs.Index && Generation == Rhs.Generation;
	}
	bool UEOpLessThan(const FPathHandle& Rhs) const
	{ 
		return (Index != Rhs.Index) ? Index < Rhs.Index : Generation < Rhs.Generation;
	}

	bool IsNull() const;
	bool IsBuilderHandle() const;
};

// to consider: Partition this data into separate arrays based on Kind[Index] or embed the kind in the handle
// to consider: If we don't use multiple tables, we can union more of the data here but we will need to handle default constructability for cases like the TArrays
// to consider: Since handles <-> pathdata are immutable we can likely embed a decent bit of info into the handle and avoid PathDatas queries
struct UE_INTERNAL FPathData
{
	FString Path; // Move to interned handle
	TArray<FPathHandle> ReadScopeAccessPaths;
	TArray<FPathHandle> WriteScopeAccessPaths;
	TArray<FPathHandle> ConstructorScopeAccessPaths;
	TArray<FPathHandle> Interfaces;
	FPathHandle Parent = FPathHandle::Null;
	union
	{
		FPathHandle ClassSuper = FPathHandle::Null;
		FPathHandle TypeAliasTarget;
	};
	EPathKind Kind = EPathKind::Unknown;
	EAccess ReadAccess = EAccess::Private;
	EAccess WriteAccess = EAccess::Private;
	EAccess ConstructorAccess = EAccess::Private;
	EFlags Flags = EFlags::None;

	bool IsVar() const;
	bool IsAbstract() const;
};

// Todo: Discuss what TEDS needs. 
// - You cannot get a removed path's underlying string name once removed. Should we include them here?
struct UE_INTERNAL FRegistryEvents
{
	TArray<FPathHandle> RemovedPaths;
	TArray<FPathHandle> AddedPaths;
	TArray<TPair<FPathHandle, FPathHandle>> UpdatedPaths; 

	ASSETREGISTRY_API void Reset();
};

// Todo: determine an appropriate name for this registry / where it lives
/**
* Global registry holding type information for all compiled verse paths.
* The registry can be used to determine if a path can be read/written/constructed (if appropriate)
* when given a context path in which such an operation would be performed. 
* 
* e.g. CanRead("/Verse.org/ModuleA", "/Verse.org/ModuleB/InternalClass") can return false indicating that 
* it would be invalid to access an internal class from another module (as long as ModuleB and InternalClass
* haven't provided scoped access to ModuleA -- something this registry would also track and account for).
* 
* The Registry is almost entirely read-only as it is not expected to change often. A FRegistryBuilder can be used 
* under special circumstances (i.e. verse compilation) to modify the global registry. Upon load of compiled verse
* packages, or the compilation of source verse packages, the registry will be populated with the path information 
* for those packages.
*/
class UE_INTERNAL FVersePathRegistry
{
	ASSETREGISTRY_API FVersePathRegistry();

public:
	FVersePathRegistry(const FVersePathRegistry&) = delete;
	FVersePathRegistry(FVersePathRegistry&&) = delete;
	FVersePathRegistry& operator=(const FVersePathRegistry&) = delete;
	FVersePathRegistry& operator=(FVersePathRegistry&&) = delete;

	/** Returns singleton instance to the global registry. */
	ASSETREGISTRY_API static FVersePathRegistry& Get();
	ASSETREGISTRY_API ~FVersePathRegistry();

	/**
	* Determines if the type at the target path is constructable from within the context path.
	* If either the context or target are not registered, false is returned.
	*/
	ASSETREGISTRY_API bool CanConstruct(const FStringView ContextVersePath, const FStringView TargetVersePath) const;

	/**
	* Determines if the type at the target path is constructable from within the context path.
	* If either the context or target handles are invalid, false is returned.
	*/
	ASSETREGISTRY_API bool CanConstruct(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const;

	/**
	* Determines if the target path is readable from the context path.
	* If either the context or target are not registered, false is returned.
	*/
	ASSETREGISTRY_API bool CanRead(const FStringView ContextVersePath, const FStringView TargetVersePath) const;

	/**
	* Determines if the target path is readable from the context path.
	* If either the context or target handles are invalid, false is returned.
	*/
	ASSETREGISTRY_API bool CanRead(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const;

	/** 
	* Determines if the target path is writable from the context path. 
	* If either the context or target are not registered, false is returned.
	*/
	ASSETREGISTRY_API bool CanWrite(const FStringView ContextVersePath, const FStringView TargetVersePath) const;

	/**
	* Determines if the target path is writable from the context path.
	* If either the context or target handles are invalid, false is returned.
	*/
	ASSETREGISTRY_API bool CanWrite(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const;

	/** Returns a copy of the registered FPathData for the provided path. If the path is not registered, false is returned. */
	ASSETREGISTRY_API bool TryGetPathData(const FStringView VersePath, FPathData& OutPathData) const;

	/** Returns a copy of the registered FPathData for the provided handle. If the handle is not valid, false is returned. */
	ASSETREGISTRY_API bool TryGetPathData(const FPathHandle Handle, FPathData& OutPathData) const;

	/** Returns handle for the provided verse path. Otherwise FPathHandle::Null is returned. */
	ASSETREGISTRY_API FPathHandle FindPath(const FStringView VersePath) const;

	/** Returns whether the provided handle is valid for use in the registry. */
	bool IsValidHandle(FPathHandle Handle) const;

	/** Returns the number of paths registered with the registry. */
	int32 Num() const;

	/** 
	* Logs the string representation of the provided path in the registry. If no path is provided,
	* all paths are dumped. Provided paths can optionally specify if child paths should also be dumped (default, true).
	*/
	ASSETREGISTRY_API void Dump(const FStringView DumpPath = {}, bool bPrintChildren = true, TUniquePtr<FArchive> Ar = nullptr) const;
private:
	friend class ::FSolarisIde;
	friend struct ::FVersePathVisitor;
	friend class FRegistryBuilder;
	friend class ::FVersePathRegistryTestsBase;

	
	// The registry is meant to be a reflection of what is compiled and should only be populated from certain sources.
	// Start registry writing methods
	/////////////////////////////////

	// Appends the paths from the provided builder into the registry. Paths in the builder that are in the
	// registry already are overwritten, causing all paths under the overwritten path to be removed. The builder can 
	// append to existing nodes in the registry by referring to those paths via FPathHandle directly. Overwritten paths are 
	// marked as UpdatedPaths in the FRegistryEvents if provided. Similarly, any removed paths or newly added paths are recorded 
	// in the FRegistryEvents as well.
	ASSETREGISTRY_API void Append(const FRegistryBuilder& Builder, FRegistryEvents* OutEvents = nullptr);

	/** Finds or adds a handle for the provided verse path. */
	ASSETREGISTRY_API FPathHandle FindOrAddPath(const FStringView Path, bool* bAlreadyExisted = nullptr);

	// End registry writing methods
	/////////////////////////////////
	
	/** Normalizes provided paths to ensure they meet the expectations of the registry's path to path handle mapping. */
	template<typename CharType>
	void NormalizeVersePath(TStringBuilderBase<CharType>& Builder, const FStringView VersePath) const;

	// Methods below are expected to have thread safety handled by the caller
	//////////////////////////////////////////////////////////////////////////

	/** Converts verse paths to their FPathHandle index if the paths are valid. If either path are invalid, returns false, otherwise true. */
	const bool TryGetContextAndTargetIndicesNoLock(const FStringView ContextVersePath, const FStringView TargetVersePath,
		uint32& OutContextIndex, uint32& OutTargetIndex) const;

	// Start accessibility methods
	//////////////////////////////

	enum class EAccessType
	{
		Read,		// Read Access. By default, all fields are immutable in Verse unless marked as IsVar
		Write,		// Write access. Only applicable to Targets that are IsVar()
		Construct	// Type construction access. Only applicable to Targets that are EPathKind::Class
	};
	bool CanAccessNoLock(const uint32 ContextIndex, const uint32 TargetIndex, EAccessType AccessType) const;

	/** Is the target module the same or a child of the context module (e.g. is target /A/B/C a child of context /A/B). */
	bool IsModuleSameOrChildOfNoLock(const uint32 ContextIndex, const uint32 TargetIndex) const;

	/** Walk up the parent chain looking for the nearest module. */
	uint32 GetModuleNoLock(const uint32 Index) const;

	/** Walk up the parent chain looking for the nearest class or interface */
	uint32 GetScopeClassOrInterfaceNoLock(const uint32 Index) const;

	/** 
	* Return the index for the path that represents the logical scope for Index.
	* If Index points to a path that is already a logical scope, Index is returned, otherwise the parent scope is returned.
	*/
	uint32 GetLogicalScopeNoLock(const uint32 Index) const;

	/** Is Context the same class or a child class of Target. */
	bool IsClassNoLock(uint32 ContextIndex, uint32 TargetIndex) const;

	/** Is Context the same interface or a child interface of Target. */
	bool IsInterfaceNoLock(uint32 ContextIndex, uint32 TargetIndex) const;

	/** Does path at ContextIndex implement the interface at TargetIndex. */
	bool IsInterfaceImplementorNoLock(uint32 ContextIndex, uint32 TargetIndex) const;

	// End accessibility methods
	////////////////////////////

	/** Returns whether the provided handle is valid for use in the registry. */
	bool IsValidHandleNoLock(FPathHandle Handle) const;

	/** Shrinks the registry's internal storage to the smallest storage required for the elements being stored. */
	void ShrinkNoLock();

	/** Allocates a FPathHandle. Thread-safety must be handled by the caller. */
	FPathHandle AllocateHandleNoLock();

	/** Frees an allocated FPathHandle for recycling. Thread-safety must be handled by the caller. */
	void FreeHandleNoLock(const uint32 Index);

	/** Returns the handle for the provided verse path. Thread-safety must be handled by the caller. */
	FPathHandle FindPathNoLock(const FStringView VersePath) const;

	/** When adding paths from a builder, any internal builder references in the FPathData are replaced with the equivalent reference from the global registry. */
	void FixupInternalReferencesNoLock(const FRegistryBuilder& Builder, FPathHandle FixupHandle);

	// Adds the path in the builder at the BuilderRootIndex and all paths in the builder that have a parent chain that leads back to BuilderRootIndex
	// to the registry. If provided all new paths are added to the OutEvents.AddedPaths list, and paths that were removed knowing they will later be 
	// added are added as the pair key in the PathToUpdateHandles map.
	void AddSubtreeNoLock(const FRegistryBuilder& Builder, const uint32 BuilderRootIndex, 
		const uint32 DestRootIndex, TMap<FString, TPair<FPathHandle, FPathHandle>>& PathToUpdatedHandles, TArray<FPathHandle>& AddedHandles);

	/**
	* Removes the path at index Root and all paths that have a parent chain that leads back to Root from the registry. 
	* If provided, removed nodes will be appended to the OutEvents.RemovedPaths list, and the old handle for nodes that 
	* we know will be removed and later replaced will be added as the pair key in the PathToUpdateHandles map.
	*/
	void RemoveSubtreeNoLock(const uint32 Root, TMap<FString, TPair<FPathHandle, FPathHandle>>& PathToUpdatedHandles, FRegistryEvents* OutEvents = nullptr);

	// Consider: we can partition subtrees to avoid contention if necessary
	// Consider: the builder holds a registry but doesn't need thread safety. Can make this templated
	mutable FTransactionallySafeRWLock Lock;

	// Todo: Replace with FString with proper interned FVersePath type
	TMap<FString, uint32> PathToPathDataIndex;
	TArray<FPathData> PathDatas;
	TArray<uint32> Generations;
	TArray<uint32> FreeList;

	TSet<uint32> Roots;
	TMap<uint32, TSet<uint32>> ParentToChildren;
};

/**
* Builder allowing for a FVersePathRegistry to be constructed for later appending to the global registry.
* FPathHandles created by the builder will all be marked as FPathHandle::IsBuilderHandle() == true to differentiate handles
* that are internal to the builder vs external to the builder (i.e. come from the global FVersePathRegistry::Get())
* 
* Users of the FRegistryBuilder are expected to construct the hierarchy for paths as paths are added to the builder by using the AddRoot()
* and AddChild() methods. Roots represent sub-trees to be appended to the asset registry and will replace any subtree with a matching root
* path. As such, if you wish to add children to an existing path in the global registry, add your new path as a root with a Parent that matches
* a FPathHandle that comes from the global registry (i.e. FPathHandle::IsBuilderHandle() == false).
*/
class UE_INTERNAL FRegistryBuilder
{
public:
	FRegistryBuilder() = default;

	/** Returns handle for the provided verse path. Otherwise FPathHandle::Null is returned. */
	ASSETREGISTRY_API FPathHandle FindPath(const FStringView VersePath);

	/** Finds or adds a handle for the provided verse path. */
	ASSETREGISTRY_API FPathHandle FindOrAddPath(const FStringView VersePath, bool* bAlreadyExisted = nullptr);

	/** Finds or adds a handle for the provided verse path and adds it as a root for a new subtree of paths in the builder. */
	ASSETREGISTRY_API FPathHandle FindOrAddRootPath(const FStringView VersePath, bool* bAlreadyExisted = nullptr);

	/** Adds the handle as a root for a new subtree of paths in the builder. */
	ASSETREGISTRY_API bool AddRoot(const FPathHandle PathHandle);

	/** Adds the handle as the child of an existing path in the builder. */
	ASSETREGISTRY_API bool AddChild(const FPathHandle ParentHandle, const FPathHandle ChildHandle);

	/** Returns a read-only reference to the FPathData for the provided handle. User is expected to provide valid handles. */
	const FPathData& GetPathData(const FPathHandle Handle) const;

	/** Returns a writable reference to the FPathData for the provided handle. User is expected to provide valid handles. */
	FPathData& GetPathDataForWrite(const FPathHandle Handle);

	/** Returns the number of paths registered with the registry (does not account for references to the global registry). */
	int32 Num() const;

	/** Logs the string representation of all paths in the registry. */
	void Dump() const;

private:
	friend class FSolarisIde;
	friend struct FVersePathVisitor;
	friend class FVersePathRegistry;
	friend class ::FVersePathRegistryTestsBase;
	
	FVersePathRegistry Registry;
};

///////////////////////////////////////////////////////
// Inline implementations
///////////////////////////////////////////////////////

inline bool FPathHandle::IsNull() const
{
	return Index == Null.Index && (Generation & GenerationMask) == Null.Generation;
}

inline bool FPathHandle::IsBuilderHandle() const
{
	return !!(Generation & BuilderHandleFlag);
}

inline bool FPathData::IsVar() const
{
	return EnumHasAnyFlags(Flags, EFlags::Var);
}

inline bool FPathData::IsAbstract() const
{
	return EnumHasAnyFlags(Flags, EFlags::Abstract);
}

inline int32 FVersePathRegistry::Num() const
{
	UE::TReadScopeLock _(Lock);
	return PathToPathDataIndex.Num();
}

inline FPathHandle FVersePathRegistry::FindPathNoLock(const FStringView VersePath) const
{
	const uint32 Hash = GetTypeHash(VersePath);
	const uint32* Index = PathToPathDataIndex.FindByHash(Hash, VersePath);
	if (Index)
	{
		return { *Index, Generations[*Index] };
	}
	return FPathHandle::Null;
}

inline void FVersePathRegistry::ShrinkNoLock()
{
	PathToPathDataIndex.Shrink();
	PathDatas.Shrink();
	Roots.Shrink();
	Generations.Shrink();
	FreeList.Shrink();
}

inline FPathHandle FVersePathRegistry::AllocateHandleNoLock() 
{
	uint32 Index;
	if (!FreeList.IsEmpty())
	{
		Index = FreeList.Last();
		FreeList.Pop();
	}
	else
	{
		check(PathDatas.Num() == Generations.Num());
		Index = PathDatas.Num();
		PathDatas.AddDefaulted();
		Generations.AddDefaulted();
	}
	return { Index, Generations[Index] };
}

inline void FVersePathRegistry::FreeHandleNoLock(const uint32 Index)
{
	check(Index < (uint32) Generations.Num());
	check(PathDatas.Num() == Generations.Num());
	check((Generations[Index] & FPathHandle::GenerationMask ) + 1 < FPathHandle::GenerationMask);
	FreeList.Push(Index);
	Generations[Index]++;
}

inline bool FVersePathRegistry::IsValidHandleNoLock(FPathHandle Handle) const
{
	const uint32 Index = Handle.Index;
	if (Index == FPathHandle::Null.Index || Index >= (uint32)PathDatas.Num())
	{
		return false;
	}

	const uint32 Generation = Handle.Generation & FPathHandle::GenerationMask;
	const uint32 ActualGeneration = Generations[Index];
	if (Generation != ActualGeneration)
	{
		return false;
	}
	return true;
}

inline bool FVersePathRegistry::IsValidHandle(FPathHandle Handle) const
{
	UE::TReadScopeLock _(Lock);
	return IsValidHandleNoLock(Handle);
}

inline int32 FRegistryBuilder::Num() const
{
	return Registry.Num();
}

inline FPathData& FRegistryBuilder::GetPathDataForWrite(const FPathHandle Handle)
{
	check(Registry.IsValidHandleNoLock(Handle));
	return Registry.PathDatas[Handle.Index];
}

inline const FPathData& FRegistryBuilder::GetPathData(const FPathHandle Handle) const
{
	check(Registry.IsValidHandleNoLock(Handle));
	return Registry.PathDatas[Handle.Index];
}

inline void FRegistryBuilder::Dump() const
{
	Registry.Dump();
}

} // namespace VersePathRegistry