// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verse/VersePathRegistry.h" 

#include "Async/ParallelFor.h"
#include "Async/UniqueLock.h"
#include "Containers/StringFwd.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/VersePathBlob.h"
#include "Modules/VisualizerDebuggingState.h"
#include "Serialization/Archive.h"
#include "Serialization/CustomVersion.h"
#include "Templates/Casts.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

#if WITH_EDITOR
#include "Interfaces/ITargetPlatform.h"
#endif

DEFINE_LOG_CATEGORY(LogVersePathRegistry);
LLM_DEFINE_STATIC_TAG(VersePathRegistry);

struct FVersePathRegistrySerializationVersion
{
	enum Type
	{
		Empty = 0,
		Initial,
		StrippableData, // Allows data to be stripped during serialization (e.g. editor vs client/server)

		// -----<new versions can be added above this line>-------------------------------------------------
		VersionPlusOne,
		LatestVersion = VersionPlusOne - 1
	};

	static const FGuid GUID;

	FVersePathRegistrySerializationVersion() = delete;
};
const FGuid FVersePathRegistrySerializationVersion::GUID(0x7B3E1A42, 0x9C5D4F18, 0xA6E20B7C, 0x4D8F3E90);
static FCustomVersionRegistration GRegisterVersePathRegistryVersion(
	FVersePathRegistrySerializationVersion::GUID,
	FVersePathRegistrySerializationVersion::LatestVersion,
	TEXT("VersePathRegistrySerializationVersion"));

FAutoConsoleCommand StaticVersePathRegistryDump(
	TEXT("VersePathRegistry.Dump"), 
	TEXT("Dumps paths in the Verse Path Registry.\n")
	TEXT("Args: [<Path>] [-children] [-file]\n")
	TEXT("\tPath: Verse path to dump. If not provided, all registry paths are dumped\n")
	TEXT("\t-children: Prints all child paths for the provided path\n")
	TEXT("\t-file: Output is printed to a file instead of console\n"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		UE::VersePathRegistry::FVersePathRegistry& Registry = UE::VersePathRegistry::FVersePathRegistry::Get();
		const bool bPrintChildren = Args.ContainsByPredicate([](const FString& Elem) 
			{
				return Elem.StartsWith(TEXT("-children"), ESearchCase::IgnoreCase);
			});
		const bool bPrintToFile = Args.ContainsByPredicate([](const FString& Elem)
			{
				return Elem.StartsWith(TEXT("-file"), ESearchCase::IgnoreCase);
			});

		const int32 OptionCount = bPrintChildren + bPrintToFile;
		if (Args.Num() > (OptionCount + 1 /*Path Argument*/))
		{
			UE_LOGF(LogVersePathRegistry, Error, "Too many arguments passed. Expected: '[<Path>] [-children] [-file]'");
			return;
		}

		FString Path;
		if (Args.Num() != OptionCount)
		{
			// Dump via path
			Path = Args[0];
		}
		
		if (!Path.IsEmpty() && Path[0] != TEXT('/'))
		{
			UE_LOGF(LogVersePathRegistry, Error, "The first argument must be the verse path to dump, which should always start with a '/'.");
			return;
		}

		TUniquePtr<FArchive> Ar = nullptr;
		if (bPrintToFile)
		{
			FString OutputPath = FPaths::ProjectLogDir() / FString::Printf(TEXT("VersePathRegistry_%s.txt"), *FDateTime::Now().ToString());
			Ar.Reset(IFileManager::Get().CreateFileWriter(*OutputPath));
			if (!Ar)
			{
				UE_LOGF(LogVersePathRegistry, Error, "Failed to create file %ls", *OutputPath);
				return;
			}
			UE_LOGF(LogVersePathRegistry, Display, "Writing output to %ls", *OutputPath);
		}
		Registry.Dump(Path, bPrintChildren, MoveTemp(Ar));
	}));

FAutoConsoleCommand StaticVersePathRegistryCanAccess(
	TEXT("VersePathRegistry.CanAccess"),
	TEXT("Check access permissions for two paths in the Verse Path Registry.\n")
	TEXT("Can be thought of: Can <ContextPath> (read|write|construct) <TargetPath>?\n")
	TEXT("Args: <ContextPath> <TargetPath>\n"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			using namespace UE::VersePathRegistry;
			using namespace UE::Core;

			if (Args.Num() < 2)
			{
				UE_LOGF(LogVersePathRegistry, Error, "Two path arguments are expected to VersePathRegistry.CanAccess: <ContextPath> <TargetPath>");
				return;
			}
			const FStrongVersePath ContextPath(Args[0]);
			const FStrongVersePath TargetPath(Args[1]);
			FVersePathRegistry& Registry = FVersePathRegistry::Get();

			if (Registry.FindPath(ContextPath).IsNull())
			{
				UE_LOGFMT(LogVersePathRegistry, Error, "ContextPath path {ContextPath} isn't registered.", *ContextPath.ToString());
				return;
			}
			FPathData TargetData;
			if (!Registry.TryGetPathData(TargetPath, TargetData))
			{
				UE_LOGFMT(LogVersePathRegistry, Error, "TargetPath path {TargetPath} isn't registered.", *TargetPath.ToString());
				return;
			}

			TStringBuilder<256> Builder;
			Builder.Appendf(TEXT("CanRead: %s"), (Registry.CanRead(ContextPath, TargetPath) ? TEXT("true") : TEXT("false")));

			if (TargetData.Kind == EPathKind::Data)
			{
				Builder.Appendf(TEXT(", CanWrite: %s"), (Registry.CanWrite(ContextPath, TargetPath) ? TEXT("true") : TEXT("false")));
			}
			else if (TargetData.Kind == EPathKind::Class)
			{
				Builder.Appendf(TEXT(", CanConstruct: %s"), (Registry.CanConstruct(ContextPath, TargetPath) ? TEXT("true") : TEXT("false")));
			}

			UE_LOGFMT(LogVersePathRegistry, Display, "{Builder}", Builder.ToString());
		}));

#if !UE_BUILD_SHIPPING
FAutoConsoleCommand StaticVersePathRegistryClear(
	TEXT("VersePathRegistry.Clear"),
	TEXT("Drops all registry information. Development only. Use with extreme caution.\n"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			using namespace UE::VersePathRegistry;
			using namespace UE::Core;

			FVersePathRegistry& Registry = FVersePathRegistry::Get();
			Registry.Empty();
		}));
#endif

namespace UE::VersePathRegistry
{
const FPathHandle FPathHandle::Null = { 0, 0 };

const TCHAR* LexToString(EPathKind Kind)
{
	static_assert((int32)EPathKind::Count == 7, "Missing handling of an EPathKind value");
	switch (Kind)
	{
		case EPathKind::Unknown: return TEXT("Unknown");
		case EPathKind::Module: return TEXT("Module");
		case EPathKind::Interface: return TEXT("Interface");
		case EPathKind::Class: return TEXT("Class");
		case EPathKind::Function: return TEXT("Function");
		case EPathKind::Data: return TEXT("Data");
		case EPathKind::Alias: return TEXT("Alias");
	}
	return TEXT("<Invalid>");
}

const TCHAR* LexToString(EFlags Flags)
{
	static_assert((int32)EFlags::Count == 7, "Missing handling of an EFlags value");
	switch (Flags)
	{
		case EFlags::None: return TEXT("None");
		case EFlags::Var: return TEXT("Var");
		case EFlags::Abstract: return TEXT("Abstract");
		case EFlags::Final: return TEXT("Final");
		case EFlags::EpicInternalScope: return TEXT("EpicInternalScope");
		case EFlags::IgnoreAccessSpecifiers: return TEXT("IgnoreAccessSpecifiers");
		case EFlags::IgnoreConstructorAccessSpecifier: return TEXT("IgnoreConstructorAccessSpecifier");
	}
	return TEXT("<Invalid>");
}

FVersePathRegistry& FVersePathRegistry::Get()
{ 
	UE_CALL_ONCE(UE::Core::FStrongVersePath, UE::Core::InvalidVersePathHandle);
	static FVersePathRegistry Singleton;

	// Publish the singleton pointer so the UE::VersePathRegistry::FPathHandle natvis visualizer can resolve handles from any module. 
	// The GUID below must match the one in the FPathHandle visualizer (Engine/Extras/VisualStudioDebugging/Unreal.natvis).
	[[maybe_unused]] static const bool bRegisteredForNatvis = []
	{
		(void)UE::Core::FVisualizerDebuggingState::Assign(FGuid(0x2C7F91A4, 0x5E3D4B82, 0x9A61C0F7, 0x4D28E6B3), &Singleton);
		return true;
	}();

	return Singleton;
}

FVersePathRegistry::FVersePathRegistry()
{
	LLM_SCOPE_BYTAG(VersePathRegistry);
	// Reserve 0 as invalid
	AllocateHandleNoLock();

	// Keep the baked arrays co-sized with PathDatas from construction (mirrors Empty()), so the
	// "BakedModuleIndex is valid for every PathDatas index" invariant holds before the first mutation.
	BakeDerivedDataNoLock();
}

const bool FVersePathRegistry::TryGetContextAndTargetIndicesNoLock(const UE::Core::FWeakVersePath ContextVersePath, const UE::Core::FWeakVersePath TargetVersePath,
	uint32& OutContextIndex, uint32& OutTargetIndex) const
{
	const uint32* ContextIndex = PathToPathDataIndex.FindByHash(GetTypeHashHelper(ContextVersePath), ContextVersePath);
	const uint32* TargetIndex = PathToPathDataIndex.FindByHash(GetTypeHashHelper(TargetVersePath), TargetVersePath);
	if (!ContextIndex)
	{
		UE_LOGFMT(LogVersePathRegistry, Warning, "Context path {VersePath} does not exist in the Verse Path Registry.", ContextVersePath.ToString());
		return false;
	}
	if (!TargetIndex)
	{
		// To consider: We don't do any path walking at the moment. i.e. the registry doesn't care about the actual
		// path strings beyond using them as a key. If we end up with a mechanism to efficiently walk up a path's outer chain
		// we could avoid storing some paths (e.g. private paths) in the registry and resolve access checks by walking path
		// chains inside of CanAccess. This would mean we don't want to warn here since it's expected to be passed paths to things
		// that might exist but the registry doesn't know about (but can deduce the access is simply Private by its non-existence)
		UE_LOGFMT(LogVersePathRegistry, Warning, "Target path {VersePath} does not exist in the Verse Path Registry.", TargetVersePath.ToString());
		return false;
	}

	OutContextIndex = *ContextIndex;
	OutTargetIndex = *TargetIndex;
	return true;
}

bool FVersePathRegistry::CanAccessLazy(const UE::Core::FWeakVersePath ContextVersePath, const UE::Core::FWeakVersePath TargetVersePath, EAccessType AccessType) const
{
	// Hot path
	{
		TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
		if (bIntervalLabelsValid)
		{
			uint32 ContextIndex;
			uint32 TargetIndex;
			if (!TryGetContextAndTargetIndicesNoLock(ContextVersePath, TargetVersePath, ContextIndex, TargetIndex))
			{
				return false;
			}
			return CanAccessNoLock(ContextIndex, TargetIndex, AccessType);
		}
	}
	// Cold Path (paid once after registration of paths)
	{
		TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);
		if (!bIntervalLabelsValid)
		{
			RebuildIntervalLabelsNoLock();
		}
	}
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	uint32 ContextIndex;
	uint32 TargetIndex;
	if (!TryGetContextAndTargetIndicesNoLock(ContextVersePath, TargetVersePath, ContextIndex, TargetIndex))
	{
		return false;
	}
	return CanAccessNoLock(ContextIndex, TargetIndex, AccessType);
}

bool FVersePathRegistry::CanAccessLazy(const FPathHandle ContextHandle, const FPathHandle TargetHandle, EAccessType AccessType) const
{
	// Hot path
	{
		TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
		if (bIntervalLabelsValid)
		{
			if (!IsValidHandleNoLock(ContextHandle) || !IsValidHandleNoLock(TargetHandle))
			{
				return false;
			}
			return CanAccessNoLock(ContextHandle.Index, TargetHandle.Index, AccessType);
		}
	}
	// Cold Path (paid once after registration of paths)
	{
		TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);
		if (!bIntervalLabelsValid)
		{
			RebuildIntervalLabelsNoLock();
		}
	}
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	if (!IsValidHandleNoLock(ContextHandle) || !IsValidHandleNoLock(TargetHandle))
	{
		return false;
	}
	return CanAccessNoLock(ContextHandle.Index, TargetHandle.Index, AccessType);
}

bool FVersePathRegistry::CanConstruct(const UE::Core::FWeakVersePath ContextVersePath, const UE::Core::FWeakVersePath TargetVersePath) const
{
	return CanAccessLazy(ContextVersePath, TargetVersePath, EAccessType::Construct);
}

bool FVersePathRegistry::CanConstruct(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const
{
	return CanAccessLazy(ContextHandle, TargetHandle, EAccessType::Construct);
}

bool FVersePathRegistry::CanWrite(const UE::Core::FWeakVersePath ContextVersePath, const UE::Core::FWeakVersePath TargetVersePath) const
{
	return CanAccessLazy(ContextVersePath, TargetVersePath, EAccessType::Write);
}

bool FVersePathRegistry::CanWrite(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const
{
	return CanAccessLazy(ContextHandle, TargetHandle, EAccessType::Write);
}

bool FVersePathRegistry::CanRead(const UE::Core::FWeakVersePath ContextVersePath, const UE::Core::FWeakVersePath TargetVersePath) const
{
	return CanAccessLazy(ContextVersePath, TargetVersePath, EAccessType::Read);
}

bool FVersePathRegistry::CanRead(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const
{
	return CanAccessLazy(ContextHandle, TargetHandle, EAccessType::Read);
}

bool FVersePathRegistry::CanAccessNoLock(const uint32 ContextIndex, const uint32 TargetIndex, EAccessType AccessType) const
{
	check(ContextIndex < (uint32)PathDatas.Num());
	check(TargetIndex < (uint32)PathDatas.Num());
	const FPathData& TargetData = PathDatas[TargetIndex];

	if (AccessType == EAccessType::Construct)
	{
		// Construction is only a question for class paths
		if (TargetData.Kind != EPathKind::Class)
		{
			return false;
		}
		// We cannot construct abstract types
		if (TargetData.IsAbstract())
		{
			return false;
		}
		// A factory-instantiated class waives its constructor access specifier, so construction reads as public.
		if (TargetData.IsIgnoreConstructorAccessSpecifier())
		{
			return true;
		}
	}
	else if (AccessType == EAccessType::Write && !TargetData.IsVar())
	{
		// We can only write to var types
		return false;
	}

	const auto GetAccessLevel = [this](EAccessType AccessType, const FPathData& PathData, const TArray<FPathHandle>*& OutScopeAccessPaths)
		{
			EVerseAccessLevel AccessLevel;
			if (AccessType == EAccessType::Construct && PathData.Kind == EPathKind::Class)
			{
				AccessLevel = PathData.ConstructorAccess;
				OutScopeAccessPaths = &PathData.ConstructorScopeAccessPaths;
			}
			else if (PathData.IsVar() && AccessType == EAccessType::Write)
			{
				check(PathData.Kind == EPathKind::Data);
				AccessLevel = PathData.WriteAccess;
				OutScopeAccessPaths = &PathData.WriteScopeAccessPaths;
			}
			else
			{
				AccessLevel = PathData.ReadAccess;
				OutScopeAccessPaths = &PathData.ReadScopeAccessPaths;
			}
			return AccessLevel;
		};

	const TArray<FPathHandle>* ScopeAccessPaths = nullptr;
	const EVerseAccessLevel AccessLevel = GetAccessLevel(AccessType, TargetData, ScopeAccessPaths);

	// Do access resolution logic. See CScope::CanAccess
	switch (AccessLevel)
	{
		case EVerseAccessLevel::Public:
		{
			// Access is permitted anywhere
			// This case is present to be complete for switch
			return true;
		}
		case EVerseAccessLevel::Scoped:
		case EVerseAccessLevel::Internal:
		{
			// for both internal and scoped, we may need to do some work to see if any parent scopes are scoped
			const uint32 ReferenceSiteModuleIndex = GetModuleNoLock(ContextIndex);

			// Note, Solaris has the concept of constrained definitions which allows us to conditionally perform these checks.
			// We can likely capture that flag in our PathData to do the same optimization here

			const uint32 TargetModuleIndex = GetModuleNoLock(TargetIndex);
			const FPathData& TargetModule = PathDatas[TargetModuleIndex];
			if (IsModuleSameOrChildOfNoLock(ReferenceSiteModuleIndex, TargetModuleIndex))
			{
				return true;
			}

			auto HasScopedAccess = [this, ReferenceSiteModuleIndex](const EVerseAccessLevel AccessLevel, const TArray<FPathHandle>* ScopeAccessPaths)
				{
					if (AccessLevel != EVerseAccessLevel::Scoped)
					{
						return false;
					}
					check(ScopeAccessPaths);
					FPathData Scope;
					for (const FPathHandle& ScopePath : *ScopeAccessPaths)
					{
						// The registry should know about any internal paths it contains
						checkfSlow(IsValidHandleNoLock(ScopePath), TEXT("The verse path registry should know about all internal paths"));
						if (IsModuleSameOrChildOfNoLock(ReferenceSiteModuleIndex, ScopePath.Index))
						{
							return true;
						}
					}
					return false;
				};

			// If the definition is scoped, then we need to check each of those to see if they can see the reference scope
			if (HasScopedAccess(AccessLevel, ScopeAccessPaths))
			{
				return true;
			}

			// If the definition site is internal, but the reference site is scoped to the definition, then that's also ok
			// Walk up the parent scopes for the Definition and look for any scope access levels. We want to know if any of those
			// parents of the definition gave access to the reference site.
			// Gate: only an ancestor that declares a Scoped access level could ever grant here. BakedHasScopedAncestor
			// is that precomputed predicate (coarse over all three access types). When it is false no ancestor is scoped in
			// any type -- so in particular none is scoped in this AccessType -- hence HasScopedAccess would return false for
			// every iteration and the loop could only fall through to `return false`. Skipping it is therefore behaviour
			// identical and removes a O(depth) walk from common no-grant / far-internal paths.
			if (BakedHasScopedAncestor[TargetIndex])
			{
				FPathHandle ParentHandle = TargetData.Parent;
				while (IsValidHandleNoLock(ParentHandle))
				{
					const FPathData& ParentData = PathDatas[ParentHandle.Index];
					const TArray<FPathHandle>* ParentScopeAccessPaths = nullptr;
					const EVerseAccessLevel ParentAccessLevel = GetAccessLevel(AccessType, ParentData, ParentScopeAccessPaths);
					if (HasScopedAccess(ParentAccessLevel, ParentScopeAccessPaths))
					{
						return true;
					}
					ParentHandle = ParentData.Parent;
				}
			}
			return false;
		}
		case EVerseAccessLevel::Protected:
		{
			const uint32 ContextClassOrInterfaceIndex = GetScopeClassOrInterfaceNoLock(ContextIndex);
			if (!ContextClassOrInterfaceIndex)
			{
				return false;
			}
			const uint32 TargetLogicalScopeIndex = GetLogicalScopeNoLock(TargetIndex);
			const uint32 TargetClassOrInterfaceIndex = GetScopeClassOrInterfaceNoLock(TargetLogicalScopeIndex);
			if (!TargetClassOrInterfaceIndex)
			{
				return false;
			}

			const FPathData& ContextClassOrInterfaceData = PathDatas[ContextClassOrInterfaceIndex];
			if (ContextClassOrInterfaceData.Kind == EPathKind::Class)
			{
				const FPathData& TargetClassOrInterfaceData = PathDatas[TargetClassOrInterfaceIndex];
				if (TargetClassOrInterfaceData.Kind == EPathKind::Class)
				{
					return IsClassNoLock(ContextClassOrInterfaceIndex, TargetClassOrInterfaceIndex);
				}
				if (TargetClassOrInterfaceData.Kind == EPathKind::Interface)
				{
					return IsInterfaceImplementorNoLock(ContextClassOrInterfaceIndex, TargetClassOrInterfaceIndex);
				}
			}
			else if (ContextClassOrInterfaceData.Kind == EPathKind::Interface)
			{
				const FPathData& TargetClassOrInterfaceData = PathDatas[TargetClassOrInterfaceIndex];
				if (TargetClassOrInterfaceData.Kind == EPathKind::Interface)
				{
					return IsInterfaceNoLock(ContextClassOrInterfaceIndex, TargetClassOrInterfaceIndex);
				}
			}
			return false;
		}
		case EVerseAccessLevel::Private:
		{
			const uint32 ContextClassOrInterfaceIndex = GetScopeClassOrInterfaceNoLock(ContextIndex);
			if (!ContextClassOrInterfaceIndex)
			{
				return false;
			}
			const uint32 TargetLogicalScopeIndex = GetLogicalScopeNoLock(TargetIndex);
			const uint32 TargetClassOrInterfaceIndex = GetScopeClassOrInterfaceNoLock(TargetLogicalScopeIndex);
			if (!TargetClassOrInterfaceIndex)
			{
				return false;
			}
			// Must be in same class or interface
			return ContextClassOrInterfaceIndex == TargetClassOrInterfaceIndex;
		}
		case EVerseAccessLevel::EpicInternal:
		{
			return EnumHasAnyFlags(PathDatas[ContextIndex].Flags, EFlags::EpicInternalScope);
		}
	}

	return false;
}

uint32 FVersePathRegistry::GetModuleRawNoLock(const uint32 Index) const
{
	const FPathData* PathData = &PathDatas[Index];
	uint32 ModuleIndex = Index;
	while (PathData->Kind != EPathKind::Module)
	{
		ModuleIndex = PathData->Parent.Index;
		if (ModuleIndex == FPathHandle::Null.Index)
		{
			break;
		}
		PathData = &PathDatas[ModuleIndex];
	}
	check(PathData->Kind == EPathKind::Module);
	return ModuleIndex;
}

uint32 FVersePathRegistry::GetModuleNoLock(const uint32 Index) const
{
	checkSlow(BakedModuleIndex.IsValidIndex(Index));
	return BakedModuleIndex[Index];
}

uint32 FVersePathRegistry::GetScopeClassOrInterfaceRawNoLock(const uint32 Index) const
{
	const FPathData* PathData = &PathDatas[Index];
	uint32 ModuleIndex = Index;
	while (PathData->Kind != EPathKind::Class && PathData->Kind != EPathKind::Interface)
	{
		ModuleIndex = PathData->Parent.Index;
		if (ModuleIndex == FPathHandle::Null.Index)
		{
			break;
		}
		PathData = &PathDatas[ModuleIndex];
	}
	check(ModuleIndex == FPathHandle::Null.Index || PathData->Kind == EPathKind::Class || PathData->Kind == EPathKind::Interface);
	return ModuleIndex;
}

uint32 FVersePathRegistry::GetScopeClassOrInterfaceNoLock(const uint32 Index) const
{
	checkSlow(BakedScopeClassOrInterface.IsValidIndex(Index));
	return BakedScopeClassOrInterface[Index];
}

bool FVersePathRegistry::HasScopedAncestorRawNoLock(const uint32 Index) const
{
	// Walk ancestors only (start at the parent). A node's own scope level never grants via this path -- the
	// own-scope check in CanAccessNoLock handles that -- so the flag is purely about ancestors. The walk is bounded by
	// IsValidHandleNoLock exactly like the ancestor loop in CanAccessNoLock, so a freed ancestor (orphaned survivor)
	// terminates it identically.
	FPathHandle ParentHandle = PathDatas[Index].Parent;
	while (IsValidHandleNoLock(ParentHandle))
	{
		const FPathData& ParentData = PathDatas[ParentHandle.Index];
		if (ParentData.ReadAccess == EVerseAccessLevel::Scoped
			|| ParentData.WriteAccess == EVerseAccessLevel::Scoped
			|| ParentData.ConstructorAccess == EVerseAccessLevel::Scoped)
		{
			return true;
		}
		ParentHandle = ParentData.Parent;
	}
	return false;
}

void FVersePathRegistry::BakeDerivedDataNoLock()
{
	const int32 Num = PathDatas.Num();

	// Default free/invalid slots to the invalid index so stray reads are detectable, not UB.
	BakedModuleIndex.Init(FPathHandle::Null.Index, Num);
	BakedScopeClassOrInterface.Init(FPathHandle::Null.Index, Num);

	// Free/invalid slots default to false (no scoped ancestor) to ensure unset slot terminate walks in raw calls.
	BakedHasScopedAncestor.Init(false, Num);

	// Only live indices (values of PathToPathDataIndex) have valid Kind/Parent to walk.
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		const uint32 Index = Pair.Value;
		BakedModuleIndex[Index] = GetModuleRawNoLock(Index);
		BakedScopeClassOrInterface[Index] = GetScopeClassOrInterfaceRawNoLock(Index);
		BakedHasScopedAncestor[Index] = HasScopedAncestorRawNoLock(Index);
	}

	// The full bake is O(live). Rebuild the interval labels here so unregister/cull/large-batch/Empty/construction 
	// all leave the labels valid. The incremental path (BakeDerivedDataForAffectedNoLock) instead just invalidates 
	// them to be lazily rebuilt on the next read.
	RebuildIntervalLabelsNoLock();
}

void FVersePathRegistry::RebuildIntervalLabelsNoLock() const
{
	const int32 Num = PathDatas.Num();

	// -----------------------------------------------------------------------------------------------------------------
	// Module interval labels. Built from Parent.Index -- the exact data IsModuleSameOrChildOfRawNoLock walks -- rather
	// than the registry's Roots/ParentToChildren, so the O(1) interval test is consistent with the raw walk for every
	// live node. (Roots/ParentToChildren can diverge from Parent.Index e.g. A stale or cyclic ParentToChildren, or an orphan
	// survivor whose freed parent chain still reaches a live ancestor.) Two non-clean-forest cases are handled differently:
	//   - A Parent.Index cycle is input corruption (Verse types cannot have a parent cycle) and asserts.
	//   - A live node whose non-null parent is not live (an orphan survivor whose parent was culled) is a legitimate
	//     post-cull state the interval root cannot reproduce, so it clears bModuleIntervalReliable and
	//     IsModuleSameOrChildOfNoLock falls back to the raw walk for that registry state. This case is pedantic --
	//     we shouldn't orphan paths in practice since all modules to the path /domain/ should be provided by a package
	//     however we have seen missing packages in the wild and until we stabilize path registration, we keep this handling.
	BakedEnter.Init(0, Num);
	BakedExit.Init(0, Num);
	bModuleIntervalReliable = true;

	// Invert Parent.Index over live nodes. A live node whose parent is not itself a live node roots its own tree; a
	// non-null-but-non-live parent (orphan survivor whose parent was culled) additionally makes the labels unreliable.
	TMap<uint32, TArray<uint32>> ParentToLiveChildren;
	TArray<uint32, TInlineAllocator<64>> ModuleRoots;
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		const uint32 Index = Pair.Value;
		const FPathHandle ParentHandle = PathDatas[Index].Parent;
		if (IsValidHandleNoLock(ParentHandle))
		{
			ParentToLiveChildren.FindOrAdd(ParentHandle.Index).Add(Index);
		}
		else
		{
			if (!ParentHandle.IsNull())
			{
				bModuleIntervalReliable = false;
				UE_LOGF(LogVersePathRegistry, Verbose, "Path %s has an orphaned Parent! Path ancestor checks will be slower.", *PathDatas[Index].Path.ToString());
			}
			ModuleRoots.Add(Index);
		}
	}

	uint32 Counter = 1;

	// Iterative (trees can be deep) enter/exit DFS. Each node is pushed first as an "enter" entry. When popped it is
	// stamped with Enter, re-pushed as an "exit" entry, then its children are pushed. Because the children are popped
	// (and fully processed) before the re-pushed exit entry, Exit is stamped only after the whole subtree -- so a
	// node's [Enter,Exit] strictly contains every descendant's interval.
	TArray<TPair<uint32, bool>, TInlineAllocator<64>> Stack;
	auto RunDFS = [this, &Stack, &Counter, &ParentToLiveChildren](const uint32 StartIndex)
	{
		Stack.Push({ StartIndex, false });
		while (!Stack.IsEmpty())
		{
			const TPair<uint32, bool> Entry = Stack.Pop();
			if (Entry.Value)
			{
				BakedExit[Entry.Key] = Counter++;
				continue;
			}
			if (BakedEnter[Entry.Key] != 0)
			{
				// Revisiting a node is only possible via a Parent.Index cycle. Verse types cannot have a parent cycle,
				// so this is input corruption -- assert. (The continue defuses the loop in a checks-off build.)
				checkf(false, TEXT("VersePathRegistry: parent cycle detected building module interval labels -- input corruption"));
				continue;
			}
			BakedEnter[Entry.Key] = Counter++;
			Stack.Push({ Entry.Key, true });
			if (const TArray<uint32>* Children = ParentToLiveChildren.Find(Entry.Key))
			{
				for (const uint32 Child : *Children)
				{
					Stack.Push({ Child, false });
				}
			}
		}
	};

	for (const uint32 Root : ModuleRoots)
	{
		RunDFS(Root);
	}

	// With roots = live nodes whose parent is not live, following Parent.Index up from any live node terminates at a
	// root, so every live node is reachable. A still-unvisited live node can only be part of a Parent.Index cycle, which
	// is input corruption (Verse types cannot have a parent cycle) -- assert. (RunDFS still labels it in a checks-off
	// build so every node has an interval.)
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		if (BakedEnter[Pair.Value] == 0)
		{
			checkf(false, TEXT("VersePathRegistry: parent cycle detected building module interval labels -- input corruption"));
			RunDFS(Pair.Value);
		}
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Class (ClassSuper) interval labels. Built from ClassSuper -- the data IsClassRawNoLock walks. ClassSuper is
	// single-parent so the super graph is a forest unless malformed. A ClassSuper cycle is input corruption (Verse
	// classes cannot have a cyclic hierarchy) and asserts; a freed/stale super (the class analogue of the module orphan)
	// clears bClassIntervalReliable and IsClassNoLock falls back to the raw walk. These labels are compared only against
	// each other (never against the module labels), so they use a fresh counter.
	BakedClassEnter.Init(0, Num);
	BakedClassExit.Init(0, Num);
	bClassIntervalReliable = true;

	// Transient super -> subclasses adjacency, bucketing each live class under its ClassSuper. A class whose ClassSuper is
	// Null or does not resolve to a live class (e.g. a culled super that was nulled, or a stale handle) is a class-forest
	// root. Only live classes are considered, so only live indices ever get labeled.
	TMap<uint32, TArray<uint32>> SuperToSubclasses;
	TArray<uint32, TInlineAllocator<64>> ClassRoots;
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		const uint32 Index = Pair.Value;
		const FPathData& Data = PathDatas[Index];
		if (Data.Kind != EPathKind::Class)
		{
			continue;
		}
		const FPathHandle SuperHandle = Data.ClassSuper;
		const bool bSuperIsLiveClass = IsValidHandleNoLock(SuperHandle) && PathDatas[SuperHandle.Index].Kind == EPathKind::Class;
		if (bSuperIsLiveClass)
		{
			SuperToSubclasses.FindOrAdd(SuperHandle.Index).Add(Index);
		}
		else
		{
			// A null super is a legitimate class-forest root. A non-null super that is not a live class is a freed/stale
			// super (the class-level analogue of the module orphan). The interval root cannot reproduce the raw walk's
			// stale chain, so mark the class labels unreliable and let IsClassNoLock fall back to the raw walk.
			if (!SuperHandle.IsNull())
			{
				bClassIntervalReliable = false;
				UE_LOGF(LogVersePathRegistry, Verbose, "Path '%s' has an orphaned SuperClass! Class ancestor checks will be slower.", *Data.Path.ToString());
			}
			ClassRoots.Add(Index);
		}
	}

	uint32 ClassCounter = 1;
	// Iterative enter/exit DFS over the class forest, identical in shape to RunDFS above but walking the super->subclasses
	// adjacency. The "already stamped" guard catches a malformed super-cycle (every node in the cycle is left out of
	// ClassRoots) and asserts -- defusing the loop in a checks-off build.
	auto RunClassDFS = [this, &Stack, &ClassCounter, &SuperToSubclasses](const uint32 StartIndex)
	{
		Stack.Push({ StartIndex, false });
		while (!Stack.IsEmpty())
		{
			const TPair<uint32, bool> Entry = Stack.Pop();
			if (Entry.Value)
			{
				BakedClassExit[Entry.Key] = ClassCounter++;
				continue;
			}
			if (BakedClassEnter[Entry.Key] != 0)
			{
				// Revisiting a class is only possible via a ClassSuper cycle. Verse classes cannot have a cyclic class
				// hierarchy, so this is input corruption -- assert. (The continue defuses the loop in a checks-off build.)
				checkf(false, TEXT("VersePathRegistry: ClassSuper cycle detected building class interval labels -- input corruption"));
				continue;
			}
			BakedClassEnter[Entry.Key] = ClassCounter++;
			Stack.Push({ Entry.Key, true });
			if (const TArray<uint32>* Subclasses = SuperToSubclasses.Find(Entry.Key))
			{
				for (const uint32 Subclass : *Subclasses)
				{
					Stack.Push({ Subclass, false });
				}
			}
		}
	};

	for (const uint32 ClassRoot : ClassRoots)
	{
		RunClassDFS(ClassRoot);
	}

	// Any still-unvisited live class can only be part of a ClassSuper cycle (classes with a null/freed super are roots and
	// were already visited). A cyclic class hierarchy is input corruption -- assert. (RunClassDFS still labels it in a
	// checks-off build so every class has an interval.)
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		const uint32 Index = Pair.Value;
		if (PathDatas[Index].Kind == EPathKind::Class && BakedClassEnter[Index] == 0)
		{
			checkf(false, TEXT("VersePathRegistry: ClassSuper cycle detected building class interval labels -- input corruption"));
			RunClassDFS(Index);
		}
	}

	bIntervalLabelsValid = true;
}

uint32 FVersePathRegistry::GetLogicalScopeNoLock(const uint32 Index) const
{
	const FPathData& PathData = PathDatas[Index];
	// Data and type aliases are not logical scopes, but they are contained within logical scopes
	if (PathData.Kind == EPathKind::Data || PathData.Kind == EPathKind::Alias)
	{
		return PathData.Parent.Index;
	}
	return Index;
}

bool FVersePathRegistry::IsClassRawNoLock(uint32 ContextIndex, uint32 TargetIndex) const
{
	TArray<uint32, TInlineAllocator<16>> SeenClassIndices;
	uint32 RelatedClass = ContextIndex;

	do
	{
		if (SeenClassIndices.Contains(RelatedClass))
		{
			return false;
		}
		SeenClassIndices.Push(RelatedClass);

		if (RelatedClass == TargetIndex)
		{
			return true;
		}

		const FPathData& RelatedClassData = PathDatas[RelatedClass];
		check(RelatedClassData.Kind == EPathKind::Class);
		RelatedClass = RelatedClassData.ClassSuper.Index;
	} while (RelatedClass);

	return false;
}

bool FVersePathRegistry::IsClassNoLock(uint32 ContextIndex, uint32 TargetIndex) const
{
	// O(1) Euler-tour interval test over the single-inheritance ClassSuper forest: TargetIndex is a super-ancestor-or-equal
	// of ContextIndex iff Target's class [Enter,Exit] interval contains Context's. Equivalent to the raw upward ClassSuper
	// walk (IsClassRawNoLock), which returns true exactly when Target is encountered walking up ContextIndex's super chain
	// -- mirroring IsModuleSameOrChildOfNoLock over the parent tree. Falls back to the raw walk whenever the labels are
	// dirty (invalidated by an incremental registration and not yet lazily rebuilt), so a writer invalidating between a
	// rebuild and a reader's shared lock can never produce a wrong answer. Only ever called with two class indices.
	// bClassIntervalReliable is cleared by the rebuild on a freed/stale super (a class orphan the labels cannot reproduce),
	// in which case we fall back to the raw walk. (A ClassSuper cycle is input corruption and asserts during the rebuild.)
	if (bIntervalLabelsValid && bClassIntervalReliable)
	{
		return  BakedClassEnter[TargetIndex] <= BakedClassEnter[ContextIndex]
			&& BakedClassExit[ContextIndex] <= BakedClassExit[TargetIndex];
	}
	return IsClassRawNoLock(ContextIndex, TargetIndex);
}

bool FVersePathRegistry::IsInterfaceNoLock(uint32 ContextIndex, uint32 TargetIndex) const
{
	if (ContextIndex == TargetIndex)
	{
		return true;
	}
	const FPathData& ContextData = PathDatas[ContextIndex];
	for (const FPathHandle SuperInterface : ContextData.Interfaces)
	{
		if (IsInterfaceNoLock(SuperInterface.Index, TargetIndex))
		{
			return true;
		}
	}
	return false;
}

bool FVersePathRegistry::IsInterfaceImplementorNoLock(uint32 ContextIndex, uint32 TargetIndex) const
{
	const FPathData& ContextData = PathDatas[ContextIndex];
	for (const FPathHandle SuperInterface : ContextData.Interfaces)
	{
		if (IsInterfaceNoLock(SuperInterface.Index, TargetIndex))
		{
			return true;
		}
	}
	if (!ContextData.ClassSuper.IsNull())
	{
		return IsInterfaceImplementorNoLock(ContextData.ClassSuper.Index, TargetIndex);
	}
	return false;
}

bool FVersePathRegistry::IsModuleSameOrChildOfRawNoLock(const uint32 ContextIndex, const uint32 TargetIndex) const
{
	uint32 ContextParentIndex = ContextIndex;
	do
	{
		if (TargetIndex == ContextParentIndex)
		{
			return true;
		}
		check(ContextParentIndex < (uint32)PathDatas.Num());
		const FPathData& ContextParentData = PathDatas[ContextParentIndex];
		ContextParentIndex = ContextParentData.Parent.Index;
	} while (ContextParentIndex);
	return false;
}

bool FVersePathRegistry::IsModuleSameOrChildOfNoLock(const uint32 ContextIndex, const uint32 TargetIndex) const
{
	// O(1) Euler-tour interval test: TargetIndex is ancestor-or-equal of ContextIndex iff Target's [Enter,Exit]
	// interval contains Context's. Equivalent to the raw upward walk (see IsModuleSameOrChildOfRawNoLock) because
	// the raw walk returns true exactly when Target is encountered walking up from Context. Falls back to the walk
	// whenever the labels are dirty (invalidated by an incremental registration and not yet lazily rebuilt), so a
	// writer invalidating between a rebuild and a reader's shared lock can never produce a wrong answer. bModuleIntervalReliable
	// is cleared by the rebuild when a live node has a freed/stale parent (an orphan survivor the labels cannot reproduce), in
	// which case we fall back to the raw walk. (A parent cycle is input corruption and asserts during the rebuild.)
	if (bIntervalLabelsValid && bModuleIntervalReliable)
	{
		return  BakedEnter[TargetIndex] <= BakedEnter[ContextIndex]
			&& BakedExit[ContextIndex] <= BakedExit[TargetIndex];
	}
	return IsModuleSameOrChildOfRawNoLock(ContextIndex, TargetIndex);
}

bool FVersePathRegistry::TryGetPathData(const UE::Core::FWeakVersePath VersePath, FPathData& OutPathData) const
{
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	const uint32* Index = PathToPathDataIndex.FindByHash(GetTypeHashHelper(VersePath), VersePath);
	if (!Index)
	{
		return false;
	}
	OutPathData = PathDatas[*Index];
	return true;
}

bool FVersePathRegistry::TryGetPathData(const FPathHandle Handle, FPathData& OutPathData) const
{
	if (!IsValidHandleNoLock(Handle))
	{
		return false;
	}

	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	OutPathData = PathDatas[Handle.Index];
	return true;
}

FPathHandle FVersePathRegistry::FindPath(const UE::Core::FWeakVersePath VersePath) const
{
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	return FindPathNoLock(VersePath);
}

UE::Core::FWeakVersePath FVersePathRegistry::GetPath(const FPathHandle Handle) const
{
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	if (IsValidHandleNoLock(Handle))
	{
		return PathDatas[Handle.Index].Path;
	}
	return UE::Core::InvalidVersePathHandle;
}

UE::Core::FWeakVersePath FVersePathStorage::GetWeakVersePath(const UObject* PayloadObject) const
{
	if (PathBlobIndex == INDEX_NONE)
	{
		return UE::Core::InvalidVersePathHandle;
	}

	// Resolve the stored blob index to this object's Verse path via the payload it references.
	if (const UVersePathRegistryPayload* Payload = Cast<UVersePathRegistryPayload>(PayloadObject))
	{
		return Payload->GetCommittedPath(PathBlobIndex);
	}

	return UE::Core::InvalidVersePathHandle;
}

FPathHandle FVersePathStorage::GetVersePathHandle(const UObject* PayloadObject) const
{
	// Look up the live registry handle for this object's Verse path
	const UE::Core::FWeakVersePath WeakPath = GetWeakVersePath(PayloadObject);
	if (WeakPath.IsValidHandle())
	{
		const FPathHandle Handle = FVersePathRegistry::Get().FindPath(WeakPath);
		if (!Handle.IsNull())
		{
			return Handle;
		}
	}

	return FPathHandle::Null;
}

int32 FVersePathStorage::GetSerializedPathBlobIndex(const UObject* /*PayloadObject*/) const
{
	// The blob index is stored directly, so persist it as is. Payload is provided so a future packed
	// representation can recover the index from potentially a resolved handle before writing.
	return PathBlobIndex;
}

void FVersePathStorage::Serialize(FArchive& Ar, const UObject* Payload)
{
	if (Ar.IsLoading())
	{
		int32 LoadedBlobIndex = INDEX_NONE;
		Ar << LoadedBlobIndex;
		SetBlobIndex(LoadedBlobIndex);
	}
	else
	{
		int32 BlobIndexToSave = GetSerializedPathBlobIndex(Payload);
		Ar << BlobIndexToSave;
	}
}

void FVersePathRegistry::FixupAddedPathInternalReferencesNoLock(TConstArrayView<FRegistryBuilder*> Builders, FPathHandle AddedHandle)
{
	using namespace UE::Core;

	FPathData& PathDataToFixup = PathDatas[AddedHandle.Index];

	// The handle may have come from any builder in the batch. Resolve references using whichever builder defines it.
	const FRegistryBuilder::FPathDesc* PathDescPtr = nullptr;
	for (const FRegistryBuilder* Builder : Builders)
	{
		if (Builder->Contains(PathDataToFixup.Path))
		{
			PathDescPtr = &Builder->FindChecked(PathDataToFixup.Path);
			break;
		}
	}
	check(PathDescPtr);
	const FRegistryBuilder::FPathDesc& PathDesc = *PathDescPtr;

	if (PathDesc.Parent.IsValidHandle())
	{
		PathDataToFixup.Parent = FindPathNoLock(PathDesc.Parent);
		if (PathDataToFixup.Parent.IsNull())
		{
			UE_LOGF(LogVersePathRegistry, Warning, "Verse path '%s' has Parent path '%s' that is not registered. Nulling out.",
				*PathDesc.Path.ToString(), *PathDesc.Parent.ToString());
		}
		else
		{
			// The builder may have added a subtree that is rooted under a path already in the registry. 
			// If so we haven't fixed up the hierarchy for this subtree's root yet so ensure that happens now.
			ParentToChildren.FindOrAdd(PathDataToFixup.Parent.Index).Add(AddedHandle.Index);
		}
	}

	PathDataToFixup.ClassSuper = FindPathNoLock(PathDesc.ClassSuper);
	if (PathDataToFixup.ClassSuper.IsNull() && PathDesc.ClassSuper)
	{
		UE_LOGF(LogVersePathRegistry, Warning, "Verse path '%s' has ClassSuper path '%s' that is not registered. Nulling out.",
			*PathDesc.Path.ToString(), *PathDesc.ClassSuper.ToString());
	}

	PathDataToFixup.Interfaces.Reset();
	for (const FStrongVersePath& Path : PathDesc.Interfaces)
	{
		FPathHandle Handle = FindPathNoLock(Path);
		if (Handle.IsNull())
		{
			UE_LOGF(LogVersePathRegistry, Warning, "Verse path '%s' has Interface path '%s' that is not registered. Nulling out.",
				*PathDesc.Path.ToString(), *Path.ToString());
		}
		else
		{
			PathDataToFixup.Interfaces.Add(Handle);
		}
	}
	PathDataToFixup.Interfaces.Shrink();

	PathDataToFixup.ReadScopeAccessPaths.Reset();
	for (const FStrongVersePath& Path : PathDesc.ReadScopeAccessPaths)
	{
		FPathHandle Handle = FindPathNoLock(Path);
		if (Handle.IsNull())
		{
			UE_LOGF(LogVersePathRegistry, Warning, "Verse path '%s' has ReadScopeAccess path '%s' that is not registered. Nulling out.",
				*PathDesc.Path.ToString(), *Path.ToString());
		}
		else
		{
			PathDataToFixup.ReadScopeAccessPaths.Add(Handle);
		}
	}
	PathDataToFixup.ReadScopeAccessPaths.Shrink();

	PathDataToFixup.WriteScopeAccessPaths.Reset();
	for (const FStrongVersePath& Path : PathDesc.WriteScopeAccessPaths)
	{
		FPathHandle Handle = FindPathNoLock(Path);
		if (Handle.IsNull())
		{
			UE_LOGF(LogVersePathRegistry, Warning, "Verse path '%s' has WriteScopeAccess path '%s' that is not registered. Nulling out.",
				*PathDesc.Path.ToString(), *Path.ToString());
		}
		else
		{
			PathDataToFixup.WriteScopeAccessPaths.Add(Handle);
		}
	}
	PathDataToFixup.WriteScopeAccessPaths.Shrink();

	PathDataToFixup.ConstructorScopeAccessPaths.Reset();
	for (const FStrongVersePath& Path : PathDesc.ConstructorScopeAccessPaths)
	{
		FPathHandle Handle = FindPathNoLock(Path);
		if (Handle.IsNull())
		{
			UE_LOGF(LogVersePathRegistry, Warning, "Verse path '%s' has ConstructorScopeAccess path '%s' that is not registered. Nulling out.",
				*PathDesc.Path.ToString(), *Path.ToString());
		}
		else
		{
			PathDataToFixup.ConstructorScopeAccessPaths.Add(Handle);
		}
	}
	PathDataToFixup.ConstructorScopeAccessPaths.Shrink();
}

void FVersePathRegistry::FixupInternalReferencesNoLock(const uint32 IndexToFixup, const TMap<FPathHandle, FPathHandle>& UpdatedHandles)
{
	FPathData& PathDataToFixup = PathDatas[IndexToFixup];
	PathDataToFixup.Parent = UpdatedHandles.FindRef(PathDataToFixup.Parent, PathDataToFixup.Parent);
	PathDataToFixup.ClassSuper = UpdatedHandles.FindRef(PathDataToFixup.ClassSuper, PathDataToFixup.ClassSuper);

	for (FPathHandle& Handle : PathDataToFixup.Interfaces)
	{
		Handle = UpdatedHandles.FindRef(Handle, Handle);
	}
	for (FPathHandle& Handle : PathDataToFixup.ReadScopeAccessPaths)
	{
		Handle = UpdatedHandles.FindRef(Handle, Handle);
	}
	for (FPathHandle& Handle : PathDataToFixup.WriteScopeAccessPaths)
	{
		Handle = UpdatedHandles.FindRef(Handle, Handle);
	}
	for (FPathHandle& Handle : PathDataToFixup.ConstructorScopeAccessPaths)
	{
		Handle = UpdatedHandles.FindRef(Handle, Handle);
	}
}

bool FVersePathRegistry::RemoveSubtreeNoLock(const uint32 Parent, const FRegistryBuilder& Builder,
	const FPathToUpdatedHandlesMap& PathToUpdatedHandles, TMap<FPathHandle, UE::Core::FStrongVersePath>& RemovedHandlesToPath)
{
	const FName PackageName = Builder.GetPackageName();
	FPathData& ParentData = PathDatas[Parent];
	UE::Core::FWeakVersePath ParentPath = ParentData.Path;

	// This node may already have been removed earlier in this Append. e.g. an ancestor module defined in 
	// two builders was removed already and now we are seeing it again. Removing it again would 
	// double-free its handle, so bail if this index is no longer the registered entry for its path.
	const uint32* CurrentIndex = PathToPathDataIndex.FindByHash(GetTypeHashHelper(ParentPath), ParentPath);
	if (CurrentIndex == nullptr || *CurrentIndex != Parent)
	{
		return false;
	}

	const bool bPathIsBeingUpdated = PathToUpdatedHandles.ContainsByHash(GetTypeHashHelper(ParentPath), ParentPath);

	// Modules can be defined by more than one package, so a module is only removed once its last
	// referencing package stops referencing it. If the package being (re)registered still defines this path as a module
	// it is kept in place (preserving its handle and avoiding churn of its subtree). Otherwise if the package removed
	// the module, or redefined a pre-existing path as a non-module we remove the module from the referer set.
	bool bRemovePath = true;
	if (ParentData.Kind == EPathKind::Module)
	{
		const bool bStillDefinedAsModule = Builder.Contains(ParentData.Path) 
			&& Builder.FindChecked(ParentData.Path).Kind == EPathKind::Module;
		if (bStillDefinedAsModule)
		{
			bRemovePath = false;
		}
		else if (TSet<FName>* ReferencingPackages = ModuleToReferencingPackages.Find(ParentData.Path))
		{
			ReferencingPackages->Remove(PackageName);
			if (ReferencingPackages->IsEmpty())
			{
				// Last referencing package removed; remove the module and recurse into its children below
				ModuleToReferencingPackages.Remove(ParentData.Path);
			}
			else
			{
				// Other packages still reference this module
				bRemovePath = false;
			}
		}
	}

	if (!bRemovePath)
	{
		return false;
	}

	// Add the ParentPath to RemovedHandlesToPath before removing from PathToPathDataIndex so any FWeakVersePath's
	// to the parent can remain valid if PathToPathDataIndex holds the last strong reference
	if (!bPathIsBeingUpdated)
	{
		const FPathHandle ParentHandle = { Parent, PathDatas[Parent].Generation };
		if (!RemovedHandlesToPath.Contains(ParentHandle))
		{
			RemovedHandlesToPath.Add(ParentHandle, UE::Core::FStrongVersePath(ParentPath));
		}
	}
	PathToPathDataIndex.RemoveByHash(GetTypeHashHelper(ParentPath), ParentPath);
	FreeHandleNoLock(Parent);

	// Take a copy as we will be mutating ParentToChildren as we recurse
	TSet<uint32> ChildrenToRemove;
	if (!ParentToChildren.RemoveAndCopyValue(Parent, ChildrenToRemove))
	{
		return bRemovePath;
	}

	RemovedHandlesToPath.Reserve(RemovedHandlesToPath.Num() + ChildrenToRemove.Num());
	for (const uint32 Child : ChildrenToRemove)
	{
		RemoveSubtreeNoLock(Child, Builder, PathToUpdatedHandles, RemovedHandlesToPath);
	}

	return bRemovePath;
}

uint32 FVersePathRegistry::AddSubtreeNoLock(const FRegistryBuilder& Builder, const FSetElementId BuilderParentId,
	FPathToUpdatedHandlesMap& PathToUpdatedHandles, TArray<FPathHandle>& AddedHandles)
{
	const FRegistryBuilder::FPathDesc& SrcParentData = Builder.PathDescs.Get(BuilderParentId);

	// Special handling for modules. Modules are shared across packages, so we need to track them so we don't 
	// remove them and their children unless there are no packages referring to them. Otherwise, removing a module might remove all valid 
	// paths under it incorrectly. Even if we don't add a new Module path handle here, we still want to add all children the builder
	// has specified as we are appending nodes for this package even if the module is shared amongst other packages.
	if (SrcParentData.Kind == EPathKind::Module)
	{
		ModuleToReferencingPackages.FindOrAdd(SrcParentData.Path).Add(Builder.GetPackageName());
	}

	FPathHandle DestParentHandle;
	bool bAddPath;
	if (const uint32* ExistingIndex = PathToPathDataIndex.Find(SrcParentData.Path))
	{
		bAddPath = false;
		DestParentHandle = { *ExistingIndex, PathDatas[*ExistingIndex].Generation };

		// This path already lives in the registry, so from this builder's view its handle is unchanged.
		// Normally that means it is not an update and we drop its pending entry but a path shared across builders 
		// in this same batch may have also been removed and then re-added by an earlier builder. Dropping that entry here would 
		// exclude the path from UpdatedHandles, skip its reference fixup, and leave the transient {0,1} parent sentinel unresolved.
		// So only drop the entry when it has not already been re-handled this batch (its Value is still unset).
		FSetElementId SrcParentDataId = PathToUpdatedHandles.FindId(SrcParentData.Path);
		if (SrcParentDataId.IsValidId() && PathToUpdatedHandles.Get(SrcParentDataId).Value.Value.IsNull())
		{
			PathToUpdatedHandles.Remove(SrcParentDataId);
		}
	}
	else if (TPair<FPathHandle, FPathHandle>* UpdatePair = PathToUpdatedHandles.Find(SrcParentData.Path))
	{
		// The path existed before this Append but was removed during the removal phase (e.g. its kind changed).
		bAddPath = true;
		DestParentHandle = AllocateHandleNoLock();
		UpdatePair->Value = DestParentHandle;
	}
	else
	{
		bAddPath = true;
		DestParentHandle = AllocateHandleNoLock();
		AddedHandles.Add(DestParentHandle);
	}

	const uint32 DestParentIndex = DestParentHandle.Index;
	if (bAddPath)
	{
		// We can't assign all fields since we don't know the path handle for all paths yet
		// but we can fill in all non-pathhandle fields and fixup the rest later
		FPathData& DestParentData = PathDatas[DestParentIndex];
		DestParentData.Path = SrcParentData.Path;
		DestParentData.Kind = SrcParentData.Kind;
		DestParentData.ReadAccess = SrcParentData.ReadAccess;
		DestParentData.WriteAccess = SrcParentData.WriteAccess;
		DestParentData.ConstructorAccess = SrcParentData.ConstructorAccess;
		// Parents are added before children, so checking the parent row covers the whole subtree
		DestParentData.Flags = SrcParentData.Flags & ~EFlags::EpicInternalScope;
		bool bEpicInternalScope = EpicInternalCapableRoots.Contains(SrcParentData.Path);
		if (!bEpicInternalScope && SrcParentData.Parent)
		{
			const FPathHandle ParentHandle = FindPathNoLock(SrcParentData.Parent);
			bEpicInternalScope = !ParentHandle.IsNull() && EnumHasAnyFlags(PathDatas[ParentHandle.Index].Flags, EFlags::EpicInternalScope);
		}
		if (bEpicInternalScope)
		{
			DestParentData.Flags |= EFlags::EpicInternalScope;
		}

		// We don't know the parent handle yet but we don't want to signal this is a root path either
		// if the current Parent is Null, so set Parent to an invalid handle (0 index but > 0 generation).
		// In append we will determine if the parent is Null or not to determine if this is a root.
		DestParentData.Parent = !SrcParentData.Parent ? FPathHandle::Null : FPathHandle{0, 1};

		PathToPathDataIndex.Add(SrcParentData.Path, DestParentIndex);
	}

	const TSet<FSetElementId, FRegistryBuilder::FSetElementIdFuncs>* ChildrenToAdd = Builder.ParentToChildren.Find(BuilderParentId);
	if (ChildrenToAdd)
	{
		TSet<uint32> DestChildren;
		DestChildren.Reserve(ChildrenToAdd->Num());
		AddedHandles.Reserve(AddedHandles.Num() + ChildrenToAdd->Num());

		for (const FSetElementId SrcChildId : *ChildrenToAdd)
		{
			const uint32 DestChildIndex = AddSubtreeNoLock(Builder, SrcChildId, PathToUpdatedHandles, AddedHandles);
			DestChildren.Add(DestChildIndex);
		}
		TSet<uint32>& ExistingDestChildren = ParentToChildren.FindOrAdd(DestParentIndex);
		ExistingDestChildren.Append(MoveTemp(DestChildren));
	}
	return DestParentIndex;
}

void FVersePathRegistry::CollectPackageRoots(const FRegistryBuilder& Builder, TSet<uint32>& OutPackageRoots)
{
	check(!Builder.bRebuildHierarchy);
	OutPackageRoots.Reset();
	TArray<FSetElementId, TInlineAllocator<64>> Stack;
	for (const FSetElementId Root : Builder.Roots)
	{
		Stack.Push(Root);
	}

	while (Stack.Num() > 0)
	{
		const FSetElementId ParentBuilderId = Stack.Pop();
		check(Builder.PathDescs.IsValidId(ParentBuilderId));

		const FRegistryBuilder::FPathDesc& ParentDesc = Builder.PathDescs.Get(ParentBuilderId);
		// For now, roots will always be modules, but once dynamic field support is added
		// this check will likely become invalid and need to be updated
		check(ParentDesc.Kind == EPathKind::Module);

		FPathHandle ParentHandle = FindPathNoLock(ParentDesc.Path);
		check(!ParentHandle.IsNull());
		OutPackageRoots.Add(ParentHandle.Index);

		if (const TSet<FSetElementId, FRegistryBuilder::FSetElementIdFuncs>* Children = Builder.ParentToChildren.Find(ParentBuilderId))
		{
			for (FSetElementId ChildBuilderId : *Children)
			{
				const FRegistryBuilder::FPathDesc& ChildDesc = Builder.PathDescs.Get(ChildBuilderId);
				if (ChildDesc.Kind == EPathKind::Module)
				{
					Stack.Push(ChildBuilderId);
				}
				else
				{
					FPathHandle ChildHandle = FindPathNoLock(ChildDesc.Path);
					check(!ChildHandle.IsNull());
					OutPackageRoots.Add(ChildHandle.Index);
				}				
			}
		}
	}
	OutPackageRoots.Shrink();
}

void FVersePathRegistry::DeclareEpicInternalCapableRoot(UE::Core::FStrongVersePath RootPath)
{
	if (!RootPath)
	{
		return;
	}

	TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);
	EpicInternalCapableRoots.Emplace(MoveTemp(RootPath));
}

void FVersePathRegistry::RemoveBuilderPathsNoLock(FRegistryBuilder& Builder, const FPathToUpdatedHandlesMap& PathToUpdatedHandles,
	TMap<FPathHandle, UE::Core::FStrongVersePath>& RemovedHandlesToPath)
{
	// If we are registering the builder for a package already registered, remove the roots added last time before proceeding.
	if (!Builder.GetPackageName().IsNone())
	{
		if (TSet<uint32>* PackageRoots = PackageToRoots.Find(Builder.GetPackageName()))
		{
			for (const uint32 RootIndex : *PackageRoots)
			{
				// Found a matching root. Remove the entire sub-tree from the registry
				const FPathData& Data = PathDatas[RootIndex];
				const uint32 ParentIndex = Data.Parent.Index;
				if (RemoveSubtreeNoLock(RootIndex, Builder, PathToUpdatedHandles, RemovedHandlesToPath))
				{
					Roots.Remove(RootIndex);

					// Since we aren't guaranteed to have removed the package root's parent
					// we need to ensure we remove ourselves from the parent to children list
					if (TSet<uint32>* Children = ParentToChildren.Find(ParentIndex))
					{
						Children->Remove(RootIndex);
					}
				}
			}
		}
	}

	// We may have removed the package roots from the last time we registered the package above but the builder may have new paths
	// that overlap something in the registry, so remove all paths under the builder roots we are about to add
	for (const FSetElementId BuilderRootId : Builder.Roots)
	{
		const FRegistryBuilder::FPathDesc& BuilderRoot = Builder.PathDescs.Get(BuilderRootId);
		if (const uint32* pIndex = PathToPathDataIndex.Find(BuilderRoot.Path))
		{
			// Make a copy RemoveSubtreeNoLock will mutate PathToPathDataIndex
			const uint32 RootIndexToRemove = *pIndex;

			// Found a matching root. Remove the entire sub-tree from the registry
			if (RemoveSubtreeNoLock(RootIndexToRemove, Builder, PathToUpdatedHandles, RemovedHandlesToPath))
			{
				Roots.Remove(RootIndexToRemove);
			}
		}
	}
}

void FVersePathRegistry::AddBuilderPathsNoLock(FRegistryBuilder& Builder, FPathToUpdatedHandlesMap& PathToUpdatedHandles,
	TArray<FPathHandle>& AddedHandles)
{
	// Add all subtrees under the new roots
	for (const FSetElementId BuilderRootId : Builder.Roots)
	{
		// Add new root
		const uint32 NewRootIndex = AddSubtreeNoLock(Builder, BuilderRootId, PathToUpdatedHandles, AddedHandles);

		// If a "root" was added in the builder, it might actually be appending to an existing subtree in
		// the global registry instead so only add it to the Roots list if it has no parent.
		if (PathDatas[NewRootIndex].Parent.IsNull())
		{
			Roots.Add(NewRootIndex);
		}
	}

	// Now that all paths are registered collect the roots for the package
	if (!Builder.GetPackageName().IsNone())
	{
		CollectPackageRoots(Builder, PackageToRoots.FindOrAdd(Builder.GetPackageName()));
	}
}

void FVersePathRegistry::RegisterPackagePaths(FRegistryBuilder& Builder, FRegistryEvents* OutEvents)
{
	FRegistryBuilder* BuilderPtr = &Builder;
	AppendBuilders(MakeArrayView(&BuilderPtr, 1), OutEvents);
}

void FVersePathRegistry::RegisterPackagePaths(TSet<FRegistryBuilder>& Builders, FRegistryEvents* OutEvents)
{
	TArray<FRegistryBuilder*, TInlineAllocator<16>> BuilderPtrs;
	BuilderPtrs.Reserve(Builders.Num());
	for (FRegistryBuilder& Builder : Builders)
	{
		BuilderPtrs.Add(&Builder);
	}
	AppendBuilders(BuilderPtrs, OutEvents);
}

void FVersePathRegistry::UnregisterPackagePaths(const FName PackageName, FRegistryEvents* OutEvents)
{
	if (PackageName.IsNone())
	{
		return;
	}

	FRegistryEvents LocalEvents;
	FRegistryEvents* Events = OutEvents ? OutEvents : &LocalEvents;

	TMap<FPathHandle, UE::Core::FStrongVersePath> RemovedHandlesToPath;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVersePathRegistry::UnregisterPackagePaths);
		TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);

		TSet<uint32> PackageRoots;
		if (!PackageToRoots.RemoveAndCopyValue(PackageName, PackageRoots))
		{
			return; // Package was never registered.
		}

		// An empty builder with package name drives module reference removal
		FRegistryBuilder RemovalBuilder(PackageName);
		const FPathToUpdatedHandlesMap EmptyUpdatedHandles;

		for (const uint32 RootIndex : PackageRoots)
		{
			const uint32 ParentIndex = PathDatas[RootIndex].Parent.Index;
			if (RemoveSubtreeNoLock(RootIndex, RemovalBuilder, EmptyUpdatedHandles, RemovedHandlesToPath))
			{
				Roots.Remove(RootIndex);

				// We are not guaranteed to have removed the root's parent, so detach ourselves from it
				if (TSet<uint32>* Children = ParentToChildren.Find(ParentIndex))
				{
					Children->Remove(RootIndex);
				}
			}
		}

		ShrinkNoLock();
		BakeDerivedDataNoLock();
	}

	Events->RemovedPaths = MoveTemp(RemovedHandlesToPath);
	Events->AddedPaths.Reset();
	Events->UpdatedPaths.Reset();

#if WITH_EDITOR
	TRACE_CPUPROFILER_EVENT_SCOPE(FVersePathRegistry::UnregisterPackagePaths_Broadcast);
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	if (Events->Num())
	{
		// Mirror the broadcast done in RegisterPackagePaths
		if (IsInGameThread())
		{
			OnRegistryUpdatedEvent.Broadcast(*Events);
		}
		else
		{
			ExecuteOnGameThread(TEXT("Deferred FVersePathRegistry::Unregister Broadcast"), [this, EventCopy = *Events]()
				{
					OnRegistryUpdatedEvent.Broadcast(EventCopy);
				});
		}
	}
#endif // WITH_EDITOR
}

void FVersePathRegistry::AppendBuilders(TConstArrayView<FRegistryBuilder*> Builders, FRegistryEvents* OutEvents)
{
	if (Builders.IsEmpty())
	{
		return;
	}

	LLM_SCOPE_BYTAG(VersePathRegistry);
	FRegistryEvents LocalEvents;
	FRegistryEvents* Events = OutEvents ? OutEvents : &LocalEvents;

	TArray<FPathHandle> AddedHandles;
	TMap<FPathHandle, UE::Core::FStrongVersePath> RemovedHandlesToPath;
	TMap<FPathHandle, FPathHandle> UpdatedHandles;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVersePathRegistry::Append);
		TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);
		FPathToUpdatedHandlesMap PathToUpdatedHandles;

		// For each builder, determine which paths are being updated (i.e. exist in the builder and the registry)
		int32 NumNewPaths = 0;
		for (FRegistryBuilder* Builder : Builders)
		{
			Builder->BuildHierarchy();
			for (const FRegistryBuilder::FPathDesc& PathDesc : Builder->PathDescs)
			{
				const uint32* Index = PathToPathDataIndex.Find(PathDesc.Path);
				if (Index == nullptr)
				{
					++NumNewPaths;
				}
				else if (!PathToUpdatedHandles.Contains(PathDesc.Path))
				{
					// Only store key as we don't know the updated handle value yet.
					// The updated handle value will be assigned during the calls to AddSubtreeNoLock.
					TPair<FPathHandle, FPathHandle> UpdatePair;
					UpdatePair.Key = { *Index, PathDatas[*Index].Generation };
					PathToUpdatedHandles.Add(PathDesc.Path, MoveTemp(UpdatePair));
				}
			}
		}

		// For each builder, remove builder root subtrees
		for (FRegistryBuilder* Builder : Builders)
		{
			RemoveBuilderPathsNoLock(*Builder, PathToUpdatedHandles, RemovedHandlesToPath);
		}

		// For each builder, add builder subtrees
		PathToPathDataIndex.Reserve(PathToPathDataIndex.Num() + NumNewPaths);
		PathDatas.Reserve(PathDatas.Num() + NumNewPaths);
		for (FRegistryBuilder* Builder : Builders)
		{
			if (Builder->Num())
			{
				AddBuilderPathsNoLock(*Builder, PathToUpdatedHandles, AddedHandles);
			}
		}

		// Any entries still in PathToUpdatedHandles were removed and re-added under a new handle (e.g. a kind change)
		UpdatedHandles.Reserve(PathToUpdatedHandles.Num());
		for (const TPair<UE::Core::FStrongVersePath, TPair<FPathHandle, FPathHandle>>& Pair : PathToUpdatedHandles)
		{
			const TPair<FPathHandle, FPathHandle>& OldToNewHandles = Pair.Value;
			UpdatedHandles.Add(OldToNewHandles.Key, OldToNewHandles.Value);
		}

		// Correct all added/updated handles -- they were left partially initialized
		for (FPathHandle AddedHandle : AddedHandles)
		{
			FixupAddedPathInternalReferencesNoLock(Builders, AddedHandle);
		}
		for (const TPair<FPathHandle, FPathHandle>& Pair : UpdatedHandles)
		{
			FixupAddedPathInternalReferencesNoLock(Builders, Pair.Value);
		}

		// Now that we have fixed all added/updated paths we must walk all paths (the added ones can be 
		// skipped but we don't currently) in the registry to fix up any internal references that may have been 
		// invalidated. We can't walk only the added or updated paths since it's possible, for example, for a 
		// class path to refer to a ClassSuper path that was updated but the class path itself was not updated.
		const int32 MaxSizeForSingleThreadedFixup = 1024;
		EParallelForFlags PFFlags = PathToPathDataIndex.GetMaxIndex() < MaxSizeForSingleThreadedFixup
			? EParallelForFlags::ForceSingleThread : EParallelForFlags::None;
		ParallelFor(TEXT("FVersePathRegistry_FixupInternalReferences_PF"), PathToPathDataIndex.GetMaxIndex(), 1,
			[this, &UpdatedHandles](int32 Index)
			{
				FSetElementId Id = FSetElementId::FromInteger(Index);
				if (!PathToPathDataIndex.IsValidId(Id))
				{
					return;
				}

				TPair<UE::Core::FStrongVersePath, uint32>& Pair = PathToPathDataIndex.Get(Id);
				const uint32 PathDataIndex = Pair.Value;
				FixupInternalReferencesNoLock(PathDataIndex, UpdatedHandles);
			}, PFFlags);

		ShrinkNoLock();
		BakeDerivedDataNoLock();
	}

	Events->RemovedPaths = MoveTemp(RemovedHandlesToPath);
	Events->AddedPaths = MoveTemp(AddedHandles);
	Events->UpdatedPaths = MoveTemp(UpdatedHandles);

#if WITH_EDITOR
	TRACE_CPUPROFILER_EVENT_SCOPE(FVersePathRegistry::Append_Broadcast);
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	if (Events->Num())
	{
		// Mirror the broadcast done in UnregisterPackagePaths
		if (IsInGameThread())
		{
			OnRegistryUpdatedEvent.Broadcast(*Events);
		}
		else
		{
			ExecuteOnGameThread(TEXT("Deferred FVersePathRegistry::Append Broadcast"), [this, EventCopy = *Events]()
				{
					OnRegistryUpdatedEvent.Broadcast(EventCopy);
				});
		}
	}
#endif // WITH_EDITOR
}

void FVersePathRegistry::ForEachPath(TFunctionRef<void(FPathHandle, const FPathData&)> Visitor) const
{
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		const uint32 Index = Pair.Value;
		const FPathData& Data = PathDatas[Index];
		Visitor(FPathHandle{ Index, Data.Generation }, Data);
	}
}

void FVersePathRegistry::Export(FPathHandle FromHandle, FRegistryBuilder& ToBuilder) const
{
	const struct
	{
		const FVersePathRegistry& Registry;

		UE::Core::FWeakVersePath Translate(const FPathHandle PathHandle) const
		{
			if (!PathHandle.IsNull())
			{
				check(Registry.IsValidHandleNoLock(PathHandle));
				return Registry.PathDatas[PathHandle.Index].Path;
			}
			return UE::Core::InvalidVersePathHandle;
		}
		TArray<UE::Core::FStrongVersePath> Translate(const TArrayView<const FPathHandle> In) const
		{
			TArray<UE::Core::FStrongVersePath> Out;
			Out.Reserve(In.Num());
			for (const FPathHandle& PathHandle : In)
			{
				Out.Emplace(Translate(PathHandle));
			}
			return Out;
		}
		FRegistryBuilder::FPathDesc operator ()(const FPathData& PathData) const
		{
			return FRegistryBuilder::FPathDesc {
				.Path { PathData.Path },
				.Parent { Translate(PathData.Parent) },
				.Kind = PathData.Kind,
				.ReadAccess = PathData.ReadAccess,
				.WriteAccess = PathData.WriteAccess,
				.ConstructorAccess = PathData.ConstructorAccess,
				.ReadScopeAccessPaths { Translate(PathData.ReadScopeAccessPaths) },
				.WriteScopeAccessPaths { Translate(PathData.WriteScopeAccessPaths) },
				.ConstructorScopeAccessPaths { Translate(PathData.ConstructorScopeAccessPaths) },
				.ClassSuper { (PathData.Kind == EPathKind::Class) ? Translate(PathData.ClassSuper) : UE::Core::InvalidVersePathHandle },
				.TypeAliasTarget { (PathData.Kind == EPathKind::Alias) ? Translate(PathData.TypeAliasTarget) : UE::Core::InvalidVersePathHandle },
				.Interfaces { Translate(PathData.Interfaces) },
				.Flags = PathData.Flags,
			};
		}
	} Translate { *this };

	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	if (!IsValidHandleNoLock(FromHandle))
	{
		return;
	}

	TArray<uint32, TInlineAllocator<8>> Stack { FromHandle.Index };
	while (!Stack.IsEmpty())
	{
		uint32 Index = Stack.Pop();
		const FPathData& PathData = PathDatas[Index];
		if (ToBuilder.Contains(PathData.Path))
			continue;
		ToBuilder.RegisterPath(Translate(PathData));
		if (const TSet<uint32>* Children = ParentToChildren.Find(Index))
		{
			for (uint32 ChildIndex : *Children)
			{
				Stack.Push(ChildIndex);
			}
		}
	}
}

FString FVersePathRegistry::GenerateComponentNameForBlueprintPrefab(const UClass* ComponentClass)
{
	FString ClassPath = ComponentClass->GetPathName();
	const uint32 ClassPathHash = CityHash32((const char*)*ClassPath, (uint32)ClassPath.NumBytesWithoutNull());
	return FString::Printf(TEXT("generated_'%s-%08u'"), *ComponentClass->GetName(), ClassPathHash);
}

FString FVersePathRegistry::GenerateEntityNameForBlueprintPrefab(const UObject* EntityInstance)
{
	// Entity names can be unicode and versepaths only support a narrow ASCII range (0x20-0x7E)
	FString EntityName = EntityInstance->GetName();
	const uint32 EntityNameHash = CityHash32((const char*)*EntityName, (uint32)EntityName.NumBytesWithoutNull());
	return FString::Printf(TEXT("generated_entity'%08u'"), EntityNameHash);
}

void FVersePathRegistry::RegisterCompilationPayload(FName VersePackagePath, UVersePathRegistryPayload* Payload)
{
	if (VersePackagePath.IsNone() || Payload == nullptr)
	{
		return;
	}
	CompilationPayloads.Add(VersePackagePath, TStrongObjectPtr<UVersePathRegistryPayload>(Payload));
}

UVersePathRegistryPayload* FVersePathRegistry::FindCompilationPayload(FName VersePackagePath)
{
	const TStrongObjectPtr<UVersePathRegistryPayload> Found = CompilationPayloads.FindRef(VersePackagePath);
	return Found.Get();
}

void FVersePathRegistry::ClearCompilationPayloads()
{
	CompilationPayloads.Empty();
}

void FVersePathRegistry::Dump(const FStringView DumpPath, bool bPrintChildren, TUniquePtr<FArchive> Ar) const
{
	TUtf8StringBuilder<1024> Builder;
	Builder.AppendChar('\n');

	auto AppendFlags = [](TStringBuilderBase<UTF8CHAR>& Builder, EFlags Flags) 
		{
			Builder.Append("Flags: ");
			if (Flags == EFlags::None)
			{
				Builder.Append(LexToString(Flags));
				return;
			}

			uint8 ToPrint = 1;
			do
			{
				if ((uint8)Flags & ToPrint)
				{
					Builder.Appendf("%ls|", LexToString((EFlags)ToPrint));
				}
				ToPrint <<= 1;
			} while ((uint8)Flags >= ToPrint);
			Builder.RemoveSuffix(1);
		};
	auto AppendAccess = [this](TStringBuilderBase<UTF8CHAR>& Builder, const FPathData& PathData)
		{
			if (PathData.ReadAccess != EVerseAccessLevel::Scoped)
			{
				Builder.Appendf("ReadAccess: %ls", *LexToString(PathData.ReadAccess));
			}
			else
			{
				Builder.Append("ScopeReadAccess: [");
				for (const FPathHandle ScopeHandle : PathData.ReadScopeAccessPaths)
				{
					const FPathData& ScopeData = PathDatas[ScopeHandle.Index];
					Builder.Appendf("%s, ", *ScopeData.Path.ToString());
				}
				Builder.RemoveSuffix(2);
				Builder.Append("]");
			}

			if (PathData.IsVar())
			{
				Builder.Append(", ");
				if (PathData.WriteAccess != EVerseAccessLevel::Scoped)
				{
					Builder.Appendf("WriteAccess: %ls", *LexToString(PathData.WriteAccess));
				}
				else
				{
					Builder.Append("ScopeWriteAccess: [");
					for (const FPathHandle ScopeHandle : PathData.WriteScopeAccessPaths)
					{
						const FPathData& ScopeData = PathDatas[ScopeHandle.Index];
						Builder.Appendf("%s, ", *ScopeData.Path.ToString());
					}
					Builder.RemoveSuffix(2);
					Builder.Append("]");
				}
			}
			else if (PathData.Kind == EPathKind::Class)
			{
				Builder.Append(", ");
				if (PathData.ConstructorAccess != EVerseAccessLevel::Scoped)
				{
					Builder.Appendf("ConstructorAccess: %ls", *LexToString(PathData.ConstructorAccess));
				}
				else
				{
					Builder.Append("ScopeConstructorAccess: [");
					for (const FPathHandle ScopeHandle : PathData.ConstructorScopeAccessPaths)
					{
						const FPathData& ScopeData = PathDatas[ScopeHandle.Index];
						Builder.Appendf("%s, ", *ScopeData.Path.ToString());
					}
					Builder.RemoveSuffix(2);
					Builder.Append("]");
				}
			}
		};

	auto AppendPathData = [this, &AppendAccess, &AppendFlags](TStringBuilderBase<UTF8CHAR>& Builder, const FPathData& PathData)
		{
			Builder.Appendf("%s", *PathData.Path.ToString());
			Builder.Appendf(" (Kind: %ls", LexToString(PathData.Kind));
			Builder.Append(", ");
			AppendFlags(Builder, PathData.Flags);
			Builder.Append(", ");
			AppendAccess(Builder, PathData);
			Builder.Append(")");

			if (!PathData.Parent.IsNull())
			{
				const FPathData& ParentData = PathDatas[PathData.Parent.Index];
				Builder.Appendf(" - Parent: %s", *ParentData.Path.ToString());
			}

			if (PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface)
			{
				if (!PathData.ClassSuper.IsNull())
				{
					check(PathData.Kind == EPathKind::Class);
					const FPathData& SuperData = PathDatas[PathData.ClassSuper.Index];
					Builder.Appendf(" - SuperClass: %s", *SuperData.Path.ToString());
				}

				if (PathData.Interfaces.Num())
				{
					Builder.Append(" - Interfaces: [");
					for (FPathHandle InterfaceHandle : PathData.Interfaces)
					{
						const FPathData& InterfaceData = PathDatas[InterfaceHandle.Index];
						check(InterfaceData.Path.IsValidHandle());
						Builder.Appendf("%s, ", *InterfaceData.Path.ToString());
					}
					Builder.RemoveSuffix(2);
					Builder.Append("]");
				}
			}

			Builder.Append("\n");
		};

	auto DumpChildren = [this, &AppendPathData](TStringBuilderBase<UTF8CHAR>& Builder, uint32 Root, int32 Indent, auto&& DumpChildren) -> void
		{
			for (int32 i = 0; i < Indent; ++i)
			{
				Builder.AppendChar('\t');
			}
			const FPathData& PathData = PathDatas[Root];
			AppendPathData(Builder, PathData);

			if (const TSet<uint32>* Children = ParentToChildren.Find(Root))
			{
				// Sort children for more deterministic output
				TArray<uint32> SortedChildren;
				for (const int32 Index : *Children)
				{
					SortedChildren.Add(Index);
				}
				SortedChildren.Sort([this](const int32& Lhs, const int32& Rhs)
					{
						return PathDatas[Lhs].Path.ToString() < PathDatas[Rhs].Path.ToString();
					});


				for (const uint32 Child : SortedChildren)
				{
					Indent++;
					DumpChildren(Builder, Child, Indent, DumpChildren);
					Indent--;
				}
			}
		};

	// No path specified means print everything
	TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
	if (DumpPath.IsEmpty())
	{
		// Sort roots for more deterministic output
		TArray<uint32> SortedRoots;
		for (const int32 Index : Roots)
		{
			SortedRoots.Add(Index);
		}
		SortedRoots.Sort([this](const int32& Lhs, const int32& Rhs)
			{
				return PathDatas[Lhs].Path.ToString() < PathDatas[Rhs].Path.ToString();
			});

		for (uint32 Root : SortedRoots)
		{
			DumpChildren(Builder, Root, 0, DumpChildren);
		}
	}
	else if (UE::Core::FStrongVersePath StrongDumpPath = UE::Core::FStrongVersePath(DumpPath))
	{
		FPathHandle PathHandle = FindPathNoLock(StrongDumpPath);
		if (PathHandle.IsNull())
		{
			UE_LOGFMT(LogVersePathRegistry, Error, "Path '{StrongDumpPath}' is not in the registry.", DumpPath);
		}
		else if (bPrintChildren)
		{
			DumpChildren(Builder, PathHandle.Index, 0, DumpChildren);
		}
		else
		{
			const FPathData& PathData = PathDatas[PathHandle.Index];
			AppendPathData(Builder, PathData);
		}
	}
	else
	{
		UE_LOGFMT(LogVersePathRegistry, Error, "Path '{DumpPath}' is not a valid verse path. Aborting dump request.", DumpPath);
	}

	if (Ar)
	{
		Ar->Logf(TEXT("%hs"), Builder.ToString());
	}
	else
	{
		UE_LOGF(LogVersePathRegistry, Display, "\n\n%s", Builder.ToString());
	}
}

void FVersePathRegistry::Empty()
{
	TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);
	PathDatas.Empty();
	PathToPathDataIndex.Empty();
	FreeList.Empty();
	Roots.Empty();
	ParentToChildren.Empty();
	ModuleToReferencingPackages.Empty();
	PackageToRoots.Empty();
	EpicInternalCapableRoots.Empty();

	// Reserve 0 as invalid
	AllocateHandleNoLock();

	BakeDerivedDataNoLock();
}

///////////////////////////////////////////////////////
// FRegistryEvents
///////////////////////////////////////////////////////

int32 FRegistryEvents::Num() const
{
	return RemovedPaths.Num() + AddedPaths.Num() + UpdatedPaths.Num();
}

void FRegistryEvents::Reset()
{
	RemovedPaths.Empty();
	AddedPaths.Empty();
	UpdatedPaths.Empty();
}

///////////////////////////////////////////////////////
// FRegistryBuilder
///////////////////////////////////////////////////////

FRegistryBuilder::FRegistryBuilder(const FName InPackageName)
	: PackageName(InPackageName)
{
}

bool FRegistryBuilder::ValidatePath(const FPathDesc& PathDesc)
{
	using namespace UE::Core;
	constexpr auto VerifyPath = [](const FWeakVersePath Path)
		{
			if (!Path)
			{
				return false;
			}
			return true;
		};

	if (!VerifyPath(PathDesc.Path))
	{
		UE_LOGF(LogVersePathRegistry, Warning, "Failed to register invalid Verse path '%s'", *PathDesc.Path.ToString());
		return false;
	}

	if (PathDesc.Parent)
	{
		if (!VerifyPath(PathDesc.Parent))
		{
			UE_LOGF(LogVersePathRegistry, Warning,
				"Failed to register Verse path '%s' with invalid Parent Verse path '%s'", *PathDesc.Path.ToString(), *PathDesc.Parent.ToString());
			return false;
		}
	}

	if (PathDesc.Kind == EPathKind::Unknown || ((uint8)PathDesc.Kind >= (uint8)EPathKind::Count))
	{
		UE_LOGF(LogVersePathRegistry, Warning,
			"Failed to register Verse Path '%s' with invalid EPathKind '%ls'", *PathDesc.Path.ToString(), LexToString(PathDesc.Kind));
		return false;
	}

	if (PathDesc.ClassSuper)
	{
		if (PathDesc.Kind != EPathKind::Class)
		{
			UE_LOGF(LogVersePathRegistry, Warning,
				"Failed to register Verse path '%s' as EPathKind '%ls' with ClassSuper '%s'. Only EPathKind::Class may have a ClassSuper",
				*PathDesc.Path.ToString(), LexToString(PathDesc.Kind), *PathDesc.ClassSuper.ToString());
			return false;
		}

		if (!VerifyPath(PathDesc.ClassSuper))
		{
			UE_LOGF(LogVersePathRegistry, Warning,
				"Failed to register Verse path '%s' with invalid ClassSuper Verse path '%s'", *PathDesc.Path.ToString(), *PathDesc.ClassSuper.ToString());
			return false;
		}
	}

	if (!PathDesc.Interfaces.IsEmpty())
	{
		if (PathDesc.Kind != EPathKind::Class && PathDesc.Kind != EPathKind::Interface)
		{
			UE_LOGF(LogVersePathRegistry, Warning,
				"Failed to register Verse path '%s'. This path has Interfaces defined and thus must be a Class or Interface but is EPathKind '%ls'",
				*PathDesc.Path.ToString(), LexToString(PathDesc.Kind));
			return false;
		}

		for (const FStrongVersePath& InterfacePath : PathDesc.Interfaces)
		{
			if (!VerifyPath(InterfacePath))
			{
				UE_LOGF(LogVersePathRegistry, Warning,
					"Failed to register Verse path '%s' with invalid Interface Verse path '%s'", *PathDesc.Path.ToString(), *InterfacePath.ToString());
				return false;
			}
		}
	}

	for (const FStrongVersePath& ScopeAccessPath : PathDesc.ReadScopeAccessPaths)
	{
		if (!VerifyPath(ScopeAccessPath))
		{
			UE_LOGF(LogVersePathRegistry, Warning,
				"Failed to register Verse path '%s' with invalid ReadScopeAccess Verse path '%s'", *PathDesc.Path.ToString(), *ScopeAccessPath.ToString());
			return false;
		}

		// If we have this path registered already we can confirm it matches what we will be writing
		if (const FPathDesc* ScopeAccessDesc = PathDescs.Find(ScopeAccessPath))
		{
			if (ScopeAccessDesc->Kind != EPathKind::Module)
			{
				UE_LOGF(LogVersePathRegistry, Warning,
					"Failed to register Verse path '%s'. ReadScopeAccess Verse path '%s' should be a Module but is instead a %ls ",
					*PathDesc.Path.ToString(), *ScopeAccessPath.ToString(), LexToString(ScopeAccessDesc->Kind));
				return false;
			}
		}
	}
	if (!PathDesc.WriteScopeAccessPaths.IsEmpty())
	{
		if (PathDesc.Kind != EPathKind::Data || !EnumHasAnyFlags(PathDesc.Flags, EFlags::Var))
		{
			UE_LOGF(LogVersePathRegistry, Warning,
				"Failed to register Verse path '%s'. Paths with WriteScopeAccessPaths must be EPathKind Data and be flagged as Var. EPathKind=%ls, Flags=%02x",
				*PathDesc.Path.ToString(), LexToString(PathDesc.Kind), (uint8)PathDesc.Flags);
			return false;
		}

		for (const FStrongVersePath& ScopeAccessPath : PathDesc.WriteScopeAccessPaths)
		{
			if (!VerifyPath(ScopeAccessPath))
			{
				UE_LOGF(LogVersePathRegistry, Warning,
					"Failed to register Verse path '%s' with invalid WriteScopeAccess Verse path '%s'", *PathDesc.Path.ToString(), *ScopeAccessPath.ToString());
				return false;
			}

			// If we have this path registered already we can confirm it matches what we will be writing
			if (const FPathDesc* ScopeAccessDesc = PathDescs.Find(ScopeAccessPath))
			{
				if (ScopeAccessDesc->Kind != EPathKind::Module)
				{
					UE_LOGF(LogVersePathRegistry, Warning,
						"Failed to register Verse path '%s'. WriteScopeAccess Verse path '%s' should be a Module but is instead a %ls",
						*PathDesc.Path.ToString(), *ScopeAccessPath.ToString(), LexToString(ScopeAccessDesc->Kind));
					return false;
				}
			}
		}
	}
	if (!PathDesc.ConstructorScopeAccessPaths.IsEmpty())
	{
		// Verse lets arbitrary functions be treated as constructors as long as they are decorated appropriately
		if (PathDesc.Kind != EPathKind::Function && PathDesc.Kind != EPathKind::Class)
		{
			UE_LOGF(LogVersePathRegistry, Warning,
				"Failed to register Verse path '%s'. Paths with ConstructorScopeAccessPaths must be either Class or Function but is EPathKind '%ls'",
				*PathDesc.Path.ToString(), LexToString(PathDesc.Kind));
			return false;
		}

		for (const FStrongVersePath& ScopeAccessPath : PathDesc.ConstructorScopeAccessPaths)
		{
			if (!VerifyPath(ScopeAccessPath))
			{
				UE_LOGF(LogVersePathRegistry, Warning,
					"Failed to register Verse path '%s' with invalid ConstructorScopeAccess Verse path '%s'", *PathDesc.Path.ToString(), *ScopeAccessPath.ToString());
				return false;
			}

			// If we have this path registered already we can confirm it matches what we will be writing
			if (const FPathDesc* ScopeAccessDesc = PathDescs.Find(ScopeAccessPath))
			{
				if (ScopeAccessDesc->Kind != EPathKind::Module)
				{
					UE_LOGF(LogVersePathRegistry, Warning,
						"Failed to register Verse path '%s'. ConstructorScopeAccess Verse path '%s' should be a Module but is instead a %ls ",
						*PathDesc.Path.ToString(), *ScopeAccessPath.ToString(), LexToString(ScopeAccessDesc->Kind));
					return false;
				}
			}
		}
	}

	return true;
}

void FRegistryBuilder::BuildHierarchy()
{
	if (!bRebuildHierarchy)
	{
		return;
	}

	Roots.Empty();
	ParentToChildren.Empty();
	for (TSet<FPathDesc, FPathDescKeyFuncs>::TConstIterator It = PathDescs.CreateConstIterator(); It; ++It)
	{
		const FSetElementId Id = It.GetId();
		const FPathDesc& PathDesc = *It;
		const FSetElementId ParentId = PathDescs.FindId(PathDesc.Parent);
		if (!ParentId.IsValidId())
		{
			Roots.Add(Id);
		}
		else
		{
			const uint32 Hash = GetTypeHashHelper(ParentId.AsInteger());
			TSet<FSetElementId, FSetElementIdFuncs>* Children = ParentToChildren.FindByHash(Hash, ParentId);
			if (!Children)
			{
				Children = &ParentToChildren.AddByHash(Hash, ParentId);
			}
			Children->Add(Id);
		}
	}
	bRebuildHierarchy = false;
}

bool FRegistryBuilder::RegisterPath(const FPathDesc& PathDesc)
{
	// This type of validation is only necessary when in editor
#if WITH_EDITOR
	if (!ValidatePath(PathDesc))
	{
		return false;
	}
#endif
	bRebuildHierarchy = true;

	// Track first registration order so serialized blob indices are stable as later paths are appended. 
	// A re-registration (same path) keeps its original position/index and only overwrites the description.
	if (!PathDescs.Contains(PathDesc.Path))
	{
		RegistrationOrder.Add(PathDesc.Path);
	}
	PathDescs.Add(PathDesc);
	return true;
}

struct FSerializedPathDesc
{
	int32 Path;
	int32 Parent;
	EPathKind Kind;
	EVerseAccessLevel ReadAccess;
	EVerseAccessLevel WriteAccess;
	EVerseAccessLevel ConstructorAccess;
	TArray<int32> ReadScopeAccessPaths;
	TArray<int32> WriteScopeAccessPaths;
	TArray<int32> ConstructorScopeAccessPaths;
	int32 ClassSuper;
	int32 TypeAliasTarget;
	TArray<int32> Interfaces;
	EFlags Flags;

	FSerializedPathDesc() = default;
	FSerializedPathDesc(const FRegistryBuilder::FPathDesc& PathDesc, UE::Core::FVersePathBlob::FBuilder& PathBlob)
		: Path { PathBlob.Add(PathDesc.Path) }
		, Parent { PathBlob.Add(PathDesc.Parent) }
		, Kind { PathDesc.Kind }
		, ReadAccess { PathDesc.ReadAccess }
		, WriteAccess { PathDesc.WriteAccess }
		, ConstructorAccess { PathDesc.ConstructorAccess }
		, ReadScopeAccessPaths { InitializePathArray(PathDesc.ReadScopeAccessPaths, PathBlob) }
		, WriteScopeAccessPaths { InitializePathArray(PathDesc.WriteScopeAccessPaths, PathBlob) }
		, ConstructorScopeAccessPaths { InitializePathArray(PathDesc.ConstructorScopeAccessPaths, PathBlob) }
		, ClassSuper { PathBlob.Add(PathDesc.ClassSuper) }
		, TypeAliasTarget { PathBlob.Add(PathDesc.TypeAliasTarget) }
		, Interfaces { InitializePathArray(PathDesc.Interfaces, PathBlob) }
		, Flags { PathDesc.Flags }
	{
	}

	FRegistryBuilder::FPathDesc ToPathDesc(TArrayView<const UE::Core::FStrongVersePath> PathArray) const
	{
		const struct
		{
			TArrayView<const UE::Core::FStrongVersePath> PathArray;

			UE::Core::FWeakVersePath operator ()(int32 Index) const noexcept
			{
				if (ensure(Index < PathArray.Num()))
				{
					return (Index < 0) ? UE::Core::InvalidVersePathHandle : PathArray[Index];
				}
				return UE::Core::InvalidVersePathHandle;
			}
			TArray<UE::Core::FStrongVersePath> operator ()(TArrayView<const int32> In) const noexcept
			{
				TArray<UE::Core::FStrongVersePath> Out;
				Out.Reserve(In.Num());
				for (int32 Index : In)
				{
					Out.Emplace((*this)(Index));
				}
				return Out;
			}
		} Get { PathArray };

		return FRegistryBuilder::FPathDesc{
			.Path { Get(Path) },
			.Parent { Get(Parent) },
			.Kind = Kind,
			.ReadAccess = ReadAccess,
			.WriteAccess = WriteAccess,
			.ConstructorAccess = ConstructorAccess,
			.ReadScopeAccessPaths { Get(ReadScopeAccessPaths) },
			.WriteScopeAccessPaths { Get(WriteScopeAccessPaths) },
			.ConstructorScopeAccessPaths { Get(ConstructorScopeAccessPaths) },
			.ClassSuper { Get(ClassSuper) },
			.TypeAliasTarget { Get(TypeAliasTarget) },
			.Interfaces { Get(Interfaces) },
			.Flags = Flags,
		};
	}

	friend FArchive& operator <<(FArchive& Ar, FSerializedPathDesc& PathDesc)
	{
		Ar << PathDesc.Path;
		Ar << PathDesc.Parent;
		Ar << PathDesc.Kind;
		Ar << PathDesc.Flags;
		Ar << PathDesc.ReadAccess;
		Ar << PathDesc.ReadScopeAccessPaths;

		if (PathDesc.Kind == EPathKind::Data || EnumHasAnyFlags(PathDesc.Flags, EFlags::Var))
		{
			Ar << PathDesc.WriteAccess;
			Ar << PathDesc.WriteScopeAccessPaths;
		}
		else if (Ar.IsLoading())
		{
			PathDesc.WriteAccess = EVerseAccessLevel::Private;
			PathDesc.WriteScopeAccessPaths.Empty();
		}

		if (PathDesc.Kind == EPathKind::Function || PathDesc.Kind == EPathKind::Class)
		{
			Ar << PathDesc.ConstructorAccess;
			Ar << PathDesc.ConstructorScopeAccessPaths;
		}
		else if (Ar.IsLoading())
		{
			PathDesc.ConstructorAccess = EVerseAccessLevel::Private;
			PathDesc.ConstructorScopeAccessPaths.Empty();
		}

		if (PathDesc.Kind == EPathKind::Class)
		{
			Ar << PathDesc.ClassSuper;
		}
		else if (Ar.IsLoading())
		{
			PathDesc.ClassSuper = INDEX_NONE;
		}

		if (PathDesc.Kind == EPathKind::Alias)
		{
			Ar << PathDesc.TypeAliasTarget;
		}
		else if (Ar.IsLoading())
		{
			PathDesc.TypeAliasTarget = INDEX_NONE;
		}

		if (PathDesc.Kind == EPathKind::Class || PathDesc.Kind == EPathKind::Interface)
		{
			Ar << PathDesc.Interfaces;
		}
		else if (Ar.IsLoading())
		{
			PathDesc.Interfaces.Empty();
		}

		return Ar;
	}

private:
	static TArray<int32> InitializePathArray(TArrayView<const UE::Core::FStrongVersePath> In, UE::Core::FVersePathBlob::FBuilder& PathBlob)
	{
		TArray<int32> Out;
		Out.Reserve(In.Num());
		for (const UE::Core::FStrongVersePath& Path : In)
		{
			Out.Add(PathBlob.Add(Path));
		}
		return Out;
	}

	static TArray<int32> InitializePathArray(TArrayView<const UE::Core::FWeakVersePath> In, UE::Core::FVersePathBlob::FBuilder& PathBlob)
	{
		TArray<int32> Out;
		Out.Reserve(In.Num());
		for (UE::Core::FWeakVersePath Path : In)
		{
			UE::Core::FStrongVersePath Strong(Path);
			check(!Path || Strong);
			Out.Add(PathBlob.Add(MoveTemp(Strong)));
		}
		return Out;
	}
};

// Builds the on-disk descriptor list in registration order, interning each descriptor's own path and its dependency
// paths (parent, superclass, interfaces, scope paths) into PathBlob. Used only by Serialize(). The published
// FVersePathStorage index is a path's registration position (see BuildSerializedPaths) and is deliberately independent
// of this blob layout, whose positions interleave dependencies and shift when a descriptor is overwritten.
static TArray<FSerializedPathDesc> BuildSerializedPathDescs(TConstArrayView<const FRegistryBuilder::FPathDesc*> OrderedDescs, UE::Core::FVersePathBlob::FBuilder& PathBlob)
{
	TArray<FSerializedPathDesc> SerializedPathDescs;
	SerializedPathDescs.Reserve(OrderedDescs.Num());
	for (const FRegistryBuilder::FPathDesc* PathDesc : OrderedDescs)
	{
		SerializedPathDescs.Emplace(*PathDesc, PathBlob);
	}
	return SerializedPathDescs;
}

TArray<const FRegistryBuilder::FPathDesc*> FRegistryBuilder::GetPathDescsInRegistrationOrder() const
{
	TArray<const FPathDesc*> OrderedDescs;
	OrderedDescs.Reserve(RegistrationOrder.Num());

	// Walk paths in the order they were first registered
	for (const UE::Core::FStrongVersePath& Path : RegistrationOrder)
	{
		const FSetElementId Id = PathDescs.FindId(Path);
		if (Id.IsValidId())
		{
			OrderedDescs.Add(&PathDescs[Id]);
		}
	}

	return OrderedDescs;
}

void FRegistryBuilder::BuildSerializedPaths()
{
	const TArray<const FPathDesc*> OrderedDescs = GetPathDescsInRegistrationOrder();

	// The published index is a path's registration position, which is append-only. RegisterPath only grows
	// RegistrationOrder and re-registering an existing path keeps its slot. The registry is typically built once after
	// visiting a package's .verse paths but can be appended to _after_ publishing indices to VM objects for serialization.
	// Thus we must serialize in registration order, but should confirm no remapping of indices has occurred since otherwise
	// there would be silent mismatching of path indices leading to hard to debug behaviour.
	const TMap<UE::Core::FWeakVersePath, int32> PreviousIndices = MoveTemp(PathToSerializedIndex);

	PathToSerializedIndex.Reset();
	PathToSerializedIndex.Reserve(OrderedDescs.Num());
	CommittedPaths.Reset(OrderedDescs.Num());

	for (int32 Index = 0; Index < OrderedDescs.Num(); ++Index)
	{
		const UE::Core::FStrongVersePath& Path = OrderedDescs[Index]->Path;

		if (const int32* PreviousIndex = PreviousIndices.Find(Path.ToWeak()))
		{
			UE_CLOGF(*PreviousIndex != Index, LogVersePathRegistry, Fatal,  "VersePathRegistry: a serialized path index changed from %d to %d on rebuild: an already-published index will resolve to the wrong path.", *PreviousIndex, Index);
		}

		PathToSerializedIndex.Add(Path.ToWeak(), Index);
		CommittedPaths.Add(Path);
	}
}

int32 FRegistryBuilder::GetSerializedPathIndex(const UE::Core::FWeakVersePath Path) const
{
	return PathToSerializedIndex.FindRef(Path, INDEX_NONE);
}

UE::Core::FWeakVersePath FRegistryBuilder::GetCommittedPath(const int32 SerializedIndex) const
{
	if (SerializedIndex < 0)
	{
		return UE::Core::InvalidVersePathHandle;
	}

	// No stripped data
	if (CommittedIndices.Num() == 0)
	{
		// The serialized index provided maps directly in CommittedPaths
		return CommittedPaths.IsValidIndex(SerializedIndex) ? CommittedPaths[SerializedIndex] : UE::Core::InvalidVersePathHandle;
	}

	// Stripped data
	// The serialized index is from the pre-strip index space. A clear bit in CommittedIndices means the path was stripped
	if (SerializedIndex >= CommittedIndices.Num() || !CommittedIndices[SerializedIndex])
	{
		return UE::Core::InvalidVersePathHandle;
	}
	
	// A set bit's rank resolves to the committed path that wasn't stripped
	const int32 SurvivorPos = CommittedIndices.CountSetBits(0, SerializedIndex);
	return CommittedPaths.IsValidIndex(SurvivorPos) ? CommittedPaths[SurvivorPos] : UE::Core::InvalidVersePathHandle;
}

int32 FRegistryBuilder::GetStrippedIndexRank(const int32 SerializedIndex) const
{
	// Only a stripped builder has an index map. A set bit, a non-stripped builder (empty CommittedIndices), or an
	// out-of-range index is not a stripped slot, so it has no rank in the editor optional builder.
	if (CommittedIndices.Num() == 0
		|| SerializedIndex < 0
		|| SerializedIndex >= CommittedIndices.Num()
		|| CommittedIndices[SerializedIndex])
	{
		return INDEX_NONE;
	}

	// The clear-rank (count of clear bits before SerializedIndex) is the path's position in the editor optional's Data array.
	return SerializedIndex - CommittedIndices.CountSetBits(0, SerializedIndex);
}

FArchive& FRegistryBuilder::Serialize(FArchive& Ar, ESerializeStripMode StripMode)
{
	Ar.UsingCustomVersion(FVersePathRegistrySerializationVersion::GUID);

	Ar << PackageName;

	UE::Core::FVersePathBlob PathBlob;
	TArray<FSerializedPathDesc> SerializedPathDescs;

	if (Ar.IsSaving())
	{
		const TArray<const FPathDesc*> OrderedDescs = GetPathDescsInRegistrationOrder();

		// CommittedIndices is both the format discriminator and the index map. Empty means no stripping has occurred
		// and any FVersePathStorage index is a path's position in registration order in CommittedPaths. Non-empty means stripping has occurred.
		// A set bit in CommittedIndices records whether the path at index I survived stripping, and only survivors are written to CommittedPaths.
		// We never renumber FVersePathStorage indices, so a published index stays valid and can be checked against CommittedIndices for path existence.
		TBitArray<> PresentIndices;
		TArray<const FPathDesc*> PathDescsToWrite;
		if (StripMode == ESerializeStripMode::StripData)
		{
			PresentIndices.Init(false, OrderedDescs.Num());
			PathDescsToWrite.Reserve(OrderedDescs.Num());
			for (int32 Index = 0; Index < OrderedDescs.Num(); ++Index)
			{
				if (OrderedDescs[Index]->Kind != EPathKind::Data)
				{
					PresentIndices[Index] = true;
					PathDescsToWrite.Add(OrderedDescs[Index]);
				}
			}
		}
		else
		{
			// No stripping so leave PresentIndices empty so the loader indexes CommittedPaths directly by the published index.
			PathDescsToWrite = OrderedDescs;
		}

		UE::Core::FVersePathBlob::FBuilder PathBlobBuilder;
		SerializedPathDescs = BuildSerializedPathDescs(PathDescsToWrite, PathBlobBuilder);
		PathBlob = PathBlobBuilder.Build();

		Ar << PresentIndices;
		Ar << PathBlob;
		Ar << SerializedPathDescs;

		return Ar;
	}

	// A non-saving, non-loading archive (e.g. a reference collector such as FArchiveHasReferences) also reaches this point. 
	// The builder holds no object references, and its committed path tables must survive such a pass so a loaded payload's VM 
	// objects keep resolving their recorded indices. Only a genuine load reconstructs below.
	if (!Ar.IsLoading())
	{
		return Ar;
	}

	// Loading
	// Archives older than StrippableData predate the index map and have no stripping (i.e. empty CommittedIndices)
	CommittedIndices.Empty();
	if (Ar.CustomVer(FVersePathRegistrySerializationVersion::GUID) >= FVersePathRegistrySerializationVersion::StrippableData)
	{
		Ar << CommittedIndices;
	}

	Ar << PathBlob;
	Ar << SerializedPathDescs;

	// The blob is the on-disk dependency table whose indices are only used to rebuild descriptor cross-references.
	const TArray<UE::Core::FStrongVersePath> BlobPaths = PathBlob.Commit();

	// Rebuild RegistrationOrder from the serialized order (which is itself registration order) so a loaded builder can be
	// re-serialized (editor re-save / incremental cook) without losing paths. CommittedPaths is the registration-ordered 
	// path table that FVersePathStorage indices address.
	// A stripped builder has dropped its Data descriptors, so it is intentionally lossy and is never re-serialized at runtime. 
	// CommittedPaths is the registration-ordered path table that FVersePathStorage indices address (contains survivors only when stripping enabled).
	PathDescs.Empty(SerializedPathDescs.Num());
	RegistrationOrder.Empty(SerializedPathDescs.Num());
	CommittedPaths.Reset(SerializedPathDescs.Num());
	for (const FSerializedPathDesc& SerializedPathDesc : SerializedPathDescs)
	{
		FPathDesc PathDesc = SerializedPathDesc.ToPathDesc(BlobPaths);
		RegistrationOrder.Add(PathDesc.Path);
		CommittedPaths.Add(PathDesc.Path);
		PathDescs.Add(MoveTemp(PathDesc));
	}

	// A non-empty index map is the stripped format. Each set bit must correspond to exactly one written survivor path.
	checkf(CommittedIndices.Num() == 0 || CommittedIndices.CountSetBits() == CommittedPaths.Num(),
		TEXT("VersePathRegistry: %d present bits but %d committed survivor paths"),
		CommittedIndices.CountSetBits(), CommittedPaths.Num());

	bRebuildHierarchy = true;
	return Ar;
}

#if WITH_EDITORONLY_DATA
void UVersePathRegistryEditorOnlyData::InitFromBuilder(const FRegistryBuilder& SourceBuilder)
{
	StrippedDataDescs.Reset();
	StrippedDataPaths.Reset();
	for (const FRegistryBuilder::FPathDesc* Desc : SourceBuilder.GetPathDescsInRegistrationOrder())
	{
		if (Desc->Kind == EPathKind::Data)
		{
			StrippedDataPaths.Add(Desc->Path.ToWeak());
			StrippedDataDescs.Add(*Desc);
		}
	}
}
#endif

void UVersePathRegistryEditorOnlyData::AppendDataDescsTo(FRegistryBuilder& TargetBuilder) const
{
	// RegisterPath adds to PathDescs/RegistrationOrder (and flags BuildHierarchy) but never touches CommittedPaths, so the
	// resolution table stays stripped. Data paths are leaves, so appending them after the survivors keeps parents resolvable.
	for (const FRegistryBuilder::FPathDesc& Desc : StrippedDataDescs)
	{
		TargetBuilder.RegisterPath(Desc);
	}
}

UE::Core::FWeakVersePath UVersePathRegistryEditorOnlyData::GetStrippedPath(const int32 ClearRank) const
{
	return StrippedDataPaths.IsValidIndex(ClearRank) ? StrippedDataPaths[ClearRank] : UE::Core::InvalidVersePathHandle;
}

void UVersePathRegistryEditorOnlyData::ResetAfterLoad()
{
	// The descriptors are registered now so get rid of the data. 
	// The registry keeps the weak paths alive so StrippedDataPaths stay valid for resolution.
	StrippedDataDescs.Empty();
}

void UVersePathRegistryEditorOnlyData::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	UE::Core::FVersePathBlob PathBlob;
	TArray<FSerializedPathDesc> SerializedDataDescs;

	if (Ar.IsSaving())
	{
		UE::Core::FVersePathBlob::FBuilder PathBlobBuilder;
		SerializedDataDescs.Reserve(StrippedDataDescs.Num());
		for (const FRegistryBuilder::FPathDesc& Desc : StrippedDataDescs)
		{
			SerializedDataDescs.Emplace(Desc, PathBlobBuilder);
		}
		PathBlob = PathBlobBuilder.Build();

		Ar << PathBlob;
		Ar << SerializedDataDescs;
		return;
	}
	if (!Ar.IsLoading())
	{
		return;
	}

	Ar << PathBlob;
	Ar << SerializedDataDescs;
	const TArray<UE::Core::FStrongVersePath> BlobPaths = PathBlob.Commit();

	StrippedDataDescs.Reset(SerializedDataDescs.Num());
	StrippedDataPaths.Reset(SerializedDataDescs.Num());
	for (const FSerializedPathDesc& Serialized : SerializedDataDescs)
	{
		FRegistryBuilder::FPathDesc Desc = Serialized.ToPathDesc(BlobPaths);
		StrippedDataPaths.Add(Desc.Path.ToWeak()); // grab the weak handle before the move
		StrippedDataDescs.Add(MoveTemp(Desc));
	}
}

#if WITH_EDITORONLY_DATA
static bool ShouldWriteEditorOnlyData(const FObjectPreSaveContext& ObjectSaveContext)
{
#if WITH_EDITOR
	// Create the editor-only delta for any non-server cook. The runtime payload is stripped for every cook target, and a
	// cooked editor recovers the stripped Data from this delta. Server runtimes never need it. The delta is editor-only
	// data: a client/server cook filters the reference and strips it, while an editor-allowing cook keeps it inline.
	const ITargetPlatform* CookTarget = ObjectSaveContext.GetTargetPlatform();
	return CookTarget && !CookTarget->IsServerOnly();
#else
	return false;
#endif
}
#endif

void UVersePathRegistryPayload::Serialize(FArchive& Ar)
{
	// Serialize the editor-only EditorOnlyData reference the cooked editor loads. This must be an unconditional Super call,
	// instead of a WITH_EDITORONLY_DATA special case. The cooker always runs with editor-only data compiled in, so only
	// Super::Serialize's editor-only property filtering keeps the stream aligned between the cooker (writes the delta for
	// editor-allowing targets, filters it for client/server) and the runtime that reads it.
	//
	// Adding this call changes the payload's serialized layout. This is safe here because the payload
	// is only ever persisted during a cook -- it is created with a transient outer at compile time and is re-outered into the
	// Verse UPackage and made saveable solely when IsRunningCookCommandlet()/IsRunningCookOnTheFly() (SolarisIde.cpp). There
	// are no versioned/uncooked payloads on disk, and cooked packages are unversioned (CustomVer returns the current binary's
	// LatestVersion), so a custom-version gate cannot distinguish old cooked data from new. The standard mitigation for any
	// cooked-serialization change therefore applies: re-cook.
	Super::Serialize(Ar);

	if (Ar.IsSaving())
	{
		// Any cook strips Kind::Data from the runtime payload so its resident FWeakVersePaths and path strings are dropped and
		// a cooked editor recovers them from the editor-only delta. In-editor saves, duplication, and transactions are not
		// cooking, so they keep the full registry inline (there is no delta to recover from). Published indices are unchanged
		// either way. The payload is never itself an optional object, so !IsSavingOptionalObject() is defensive.
		// The builtins payload is never stripped, so it needs no delta and registers its complete paths while it serializes,
		// before any payload that depends on it.
		const ESerializeStripMode StripMode = (Ar.IsCooking() && !Ar.IsSavingOptionalObject() && !IsBuiltinsPayload())
			? ESerializeStripMode::StripData
			: ESerializeStripMode::None;
		Builder.Serialize(Ar, StripMode);
	}
	else
	{
		Ar << Builder;
	}

	if (Ar.IsLoading())
	{
		// GetPreloadDependencies orders the builtins payload's serialize before this one, and the builtins payload registers
		// within its serialize, so this payload's references to builtin paths resolve when it registers below. The explicit
		// Preload only matters on the FLinkerLoad path.
		if (BuiltinsPayload)
		{
			if (FLinkerLoad* BuiltinsLinker = BuiltinsPayload->GetLinker())
			{
				BuiltinsLinker->Preload(BuiltinsPayload);
			}
		}
		// Every cooked package payload refers to the builtins payload, so a null reference means its import failed to load,
		// e.g. content cooked against a base release that lacks the builtins package
		UE_CLOGF(Ar.IsLoadingFromCookedPackage() && !BuiltinsPayload && !IsBuiltinsPayload(), LogVersePathRegistry, Error,
			"Verse path registry payload '%ls' did not load the builtin Verse paths from '%ls', so its references to builtin paths will not resolve.",
			*GetPathName(), BuiltinsPackageName);

#if WITH_EDITORONLY_DATA
		// The editor-only forward pointer does not reliably restore on load for cooked data -- Super::Serialize can leave
		// EditorOnlyData null even though the delta sub-object itself loaded. Recover it by its outer instead of trusting the
		// forward pointer (UVerseDigest likewise links its editor-only sub-object via GetOuter rather than the owner pointer).
		if (!EditorOnlyData)
		{
			ForEachObjectWithOuter(this, [this](UObject* Inner)
			{
				if (UVersePathRegistryEditorOnlyData* Delta = Cast<UVersePathRegistryEditorOnlyData>(Inner))
				{
					EditorOnlyData = Delta;
				}
			}, EGetObjectsFlags::None);
		}
		if (EditorOnlyData)
		{
			// GetPreloadDependencies declares the delta as a serialize-before-serialize dependency, so every loader has fully
			// deserialized its descriptors by now. The explicit Preload is a belt for the FLinkerLoad path only; it is a no-op
			// under AsyncLoading2 (GetLinker() is null there), which relies on that preload dependency for the ordering instead.
			if (FLinkerLoad* Linker = GetLinker())
			{
				Linker->Preload(EditorOnlyData);
			}
			EditorOnlyData->AppendDataDescsTo(Builder);
		}
#endif
		// Registration happens during serialize as Verse code can execute during PostLoad and we need the registry to be
		// populated by the time Verse code from this package can be executed since it may rely on the registry for access checks.
		// A single registration covers survivors (and the appended Data in a cooked editor) so parents resolve before children.
		FVersePathRegistry::Get().RegisterPackagePaths(Builder);

		// Drop the path data now that it is registered, but keep the package name so BeginDestroy can unregister on unmount.
		Builder.ResetAfterLoad();
#if WITH_EDITORONLY_DATA
		if (EditorOnlyData)
		{
			EditorOnlyData->ResetAfterLoad();
		}
#endif
	}
}

void UVersePathRegistryPayload::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);
#if WITH_EDITORONLY_DATA
	// Plain editor saves keep the full builder inline, so no delta is needed; only non-server cooks carry the delta. The
	// builtins payload is never stripped, so it needs no delta either.
	if (ObjectSaveContext.IsCooking() && ShouldWriteEditorOnlyData(ObjectSaveContext) && !IsBuiltinsPayload())
	{
		if (!EditorOnlyData)
		{
			// Create the delta as an editor-only sub-object of this payload. It is not RF_Standalone as it must be kept only
			// by the editor-only EditorOnlyData reference so that a client/server cook (which filters that reference) strips
			// it, while an editor-allowing cook keeps it inline. A stable name lets it round-trip as a package sub-object.
			const EObjectFlags DeltaFlags = GetMaskedFlags(RF_PropagateToSubObjects) & ~RF_Standalone;
			EditorOnlyData = NewObject<UVersePathRegistryEditorOnlyData>(this, TEXT("EditorOnlyData"), DeltaFlags);
		}
		// Always re-snapshot the stripped data from the current builder. SetBuilder can change the paths after the delta
		// was first created (e.g. a prefab/link pass or a recompile before a later cook); a stale snapshot would describe a
		// different path set than the builder being serialized here, so the stripped-index clear-ranks would resolve wrongly.
		EditorOnlyData->InitFromBuilder(Builder);
	}
#endif
}

void UVersePathRegistryPayload::GetPreloadDependencies(TArray<UObject*>& OutDeps)
{
	Super::GetPreloadDependencies(OutDeps);
	// This payload's paths refer to builtin paths by string, which only resolve if the builtins are already registered. The
	// builtins payload is a runtime export of another package, so a runtime export may depend on it.
	if (BuiltinsPayload)
	{
		OutDeps.Add(BuiltinsPayload);
	}
#if WITH_EDITORONLY_DATA
	// Declare the editor-only delta as a serialize-before-serialize preload dependency. This guarantees every loader fully 
	// deserializes the delta's descriptors before this payload runs its single RegisterPackagePaths. 
	ForEachObjectWithOuter(this, [&OutDeps](UObject* Inner)
	{
		if (Inner->IsA<UVersePathRegistryEditorOnlyData>())
		{
			OutDeps.Add(Inner);
		}
	}, EGetObjectsFlags::None);
#endif
}

void UVersePathRegistryPayload::BeginDestroy()
{
	// Remove any registered paths that came from the loaded payload now that we are being GC'd. The builtin paths stay, as a
	// package loaded later can refer to them and loading the builtins again would register the same paths.
	if (HasAnyFlags(RF_WasLoaded) && !IsBuiltinsPayload())
	{
		FVersePathRegistry::Get().UnregisterPackagePaths(Builder.GetPackageName());
	}
	Super::BeginDestroy();
}

void UVersePathRegistryPayload::SetBuiltinsPayload(UVersePathRegistryPayload* InBuiltinsPayload)
{
	check(InBuiltinsPayload != this);
	BuiltinsPayload = InBuiltinsPayload;
}

bool UVersePathRegistryPayload::IsBuiltinsPayload() const
{
	static const FName BuiltinsPackageFName(BuiltinsPackageName);
	return Builder.GetPackageName() == BuiltinsPackageFName;
}

void UVersePathRegistryPayload::SetBuilder(const UE::VersePathRegistry::FRegistryBuilder& InBuilder)
{
	// SetBuilder may be called more than once after visiting a verse package's paths and again after the link step appends new paths. 
	// A VM object may have serialized out its path index after the first call, so the second build must not move it. 
	// Carry the already-published indices across the assignment so BuildSerializedPaths can validate none have changed.
	TMap<UE::Core::FWeakVersePath, int32> PreviouslyPublishedIndices = MoveTemp(Builder.PathToSerializedIndex);

	Builder = InBuilder;
	Builder.PathToSerializedIndex = MoveTemp(PreviouslyPublishedIndices);
	Builder.BuildSerializedPaths();
}

int32 UVersePathRegistryPayload::GetPathIndex(const UE::Core::FWeakVersePath Path) const
{
	return Builder.GetSerializedPathIndex(Path);
}

UE::Core::FWeakVersePath UVersePathRegistryPayload::GetCommittedPath(const int32 Index) const
{
#if WITH_EDITORONLY_DATA
	if (EditorOnlyData)
	{
		// In a cooked editor, a stripped index resolves from the editor-optional instead of to an invalid path.
		const int32 ClearRank = Builder.GetStrippedIndexRank(Index);
		if (ClearRank != INDEX_NONE)
		{
			return EditorOnlyData->GetStrippedPath(ClearRank);
		}
	}
#endif
	// Survivor/dense index, or invalid (stripped on client / out of range).
	return Builder.GetCommittedPath(Index);
}

} // namespace VersePathRegistry
