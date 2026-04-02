// Copyright Epic Games, Inc. All Rights Reserved.

#include "Verse/VersePathRegistry.h"

#include "AssetRegistryPrivate.h"
#include "Containers/StringFwd.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"

FAutoConsoleCommand StaticVersePathRegistryDump(
	TEXT("VersePathRegistry.Dump"), 
	TEXT("Dumps paths in the Verse Path Registry.\n")
	TEXT("Args: [<Path>] [-children] [-file]\n")
	TEXT("\tPath: Verse path to dump. If not provided, all registry paths are dumped\n")
	TEXT("\t-children: Prints all child paths for the provided path\n")
	TEXT("\t-file: Output is print to a file instead of console\n"),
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
			UE_LOGF(LogAssetRegistry, Error, "Too many arguments passed. Expected: '[<Path>] [-children] [-file]'");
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
			UE_LOGF(LogAssetRegistry, Error, "The first argument must be the verse path to dump, which should always start with a '/'.");
			return;
		}

		TUniquePtr<FArchive> Ar = nullptr;
		if (bPrintToFile)
		{
			FString OutputPath = FPaths::ProjectLogDir() / FString::Printf(TEXT("VersePathRegistry_%s.txt"), *FDateTime::Now().ToString());
			Ar.Reset(IFileManager::Get().CreateFileWriter(*OutputPath));
			if (!Ar)
			{
				UE_LOGF(LogAssetRegistry, Error, "Failed to create file %ls", *OutputPath);
				return;
			}
			UE_LOGF(LogAssetRegistry, Display, "Writing output to %ls", *OutputPath);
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

			if (Args.Num() < 2)
			{
				UE_LOGF(LogAssetRegistry, Error, "Two path arguments are expected to VersePathRegistry.CanAccess: <ContextPath> <TargetPath>");
				return;
			}
			const FString& ContextPath = Args[0];
			const FString& TargetPath = Args[1];
			FVersePathRegistry& Registry = FVersePathRegistry::Get();

			if (Registry.FindPath(ContextPath).IsNull())
			{
				UE_LOGFMT(LogAssetRegistry, Error, "ContextPath path {ContextPath} isn't registered.", *ContextPath);
				return;
			}
			FPathData TargetData;
			if (!Registry.TryGetPathData(TargetPath, TargetData))
			{
				UE_LOGFMT(LogAssetRegistry, Error, "TargetPath path {TargetPath} isn't registered.", *TargetPath);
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

			UE_LOGFMT(LogAssetRegistry, Display, "{Builder}", Builder.ToString());
		}));

namespace UE::VersePathRegistry
{
const FPathHandle FPathHandle::Null = { 0, 0 };

const TCHAR* LexToString(EAccess Access)
{
	static_assert((int32)EAccess::Count == 6, "Missing handling of an EAccess value");
	switch (Access)
	{
		case EAccess::EpicInternal: return TEXT("EpicInternal");
		case EAccess::Scoped: return TEXT("Scoped");
		case EAccess::Private: return TEXT("Private");
		case EAccess::Protected: return TEXT("Protected");
		case EAccess::Internal: return TEXT("Internal");
		case EAccess::Public: return TEXT("Public");
	}
	return TEXT("<Invalid>");
}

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
	static_assert((int32)EFlags::Count == 3, "Missing handling of an EFlags value");
	switch (Flags)
	{
		case EFlags::None: return TEXT("None");
		case EFlags::Var: return TEXT("Var");
		case EFlags::Abstract: return TEXT("Abstract");
	}
	return TEXT("<Invalid>");
}

FVersePathRegistry& FVersePathRegistry::Get()
{
	static FVersePathRegistry Singleton;
	return Singleton;
}

FVersePathRegistry::FVersePathRegistry()
{
	// Reserve 0 as invalid 
	AllocateHandleNoLock();
}

FVersePathRegistry::~FVersePathRegistry()
{
}

const bool FVersePathRegistry::TryGetContextAndTargetIndicesNoLock(const FStringView ContextVersePath, const FStringView TargetVersePath, 
	uint32& OutContextIndex, uint32& OutTargetIndex) const
{
	// to consider: we could refactor to hoist the normalization and hashing outside of the read lock
	TStringBuilder<256> ContextBuilder;
	NormalizeVersePath(ContextBuilder, ContextVersePath);
	const FStringView NormalizedContextVersePath = ContextBuilder.ToView();
	const uint32 ContextHash = GetTypeHash(NormalizedContextVersePath);

	TStringBuilder<256> TargetBuilder;
	NormalizeVersePath(TargetBuilder, TargetVersePath);
	const FStringView NormalizedTargetVersePath = TargetBuilder.ToView();
	const uint32 TargetHash = GetTypeHash(NormalizedTargetVersePath);

	const uint32* ContextIndex = PathToPathDataIndex.FindByHash(ContextHash, NormalizedContextVersePath);
	const uint32* TargetIndex = PathToPathDataIndex.FindByHash(TargetHash, NormalizedTargetVersePath);
	if (!ContextIndex)
	{
		UE_LOGFMT(LogAssetRegistry, Warning, "Context path {VersePath} does not exist in the Verse Path Registry.", ContextVersePath);
		return false;
	}
	if (!TargetIndex)
	{
		// To consider: We don't do any path walking at the moment. i.e. the registry doesn't care about the actual
		// path strings beyond using them as a key. If we end up with a mechanism to efficiently walk up a path's outer chain
		// we could avoid storing some paths (e.g. private paths) in the registry and resolve access checks by walking path
		// chains inside of CanAccess. This would mean we don't want to warn here since it's expected to be passed paths to things
		// that might exist but the registry doesn't know about (but can deduce the access is simply Private by its non-existance)
		UE_LOGFMT(LogAssetRegistry, Warning, "Target path {VersePath} does not exist in the Verse Path Registry.", TargetVersePath);
		return false;
	}

	OutContextIndex = *ContextIndex;
	OutTargetIndex = *TargetIndex;
	return true;
}

bool FVersePathRegistry::CanConstruct(const FStringView ContextVersePath, const FStringView TargetVersePath) const
{
	uint32 ContextIndex;
	uint32 TargetIndex;
	UE::TReadScopeLock _(Lock);
	if (!TryGetContextAndTargetIndicesNoLock(ContextVersePath, TargetVersePath, ContextIndex, TargetIndex))
	{
		return false;
	}
	return CanAccessNoLock(ContextIndex, TargetIndex, EAccessType::Construct);
}

bool FVersePathRegistry::CanConstruct(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const
{
	UE::TReadScopeLock _(Lock);
	if (!IsValidHandleNoLock(ContextHandle) || !IsValidHandleNoLock(TargetHandle))
	{
		return false;
	}
	return CanAccessNoLock(ContextHandle.Index, TargetHandle.Index, EAccessType::Construct);
}

bool FVersePathRegistry::CanWrite(const FStringView ContextVersePath, const FStringView TargetVersePath) const
{
	uint32 ContextIndex;
	uint32 TargetIndex;
	UE::TReadScopeLock _(Lock);
	if (!TryGetContextAndTargetIndicesNoLock(ContextVersePath, TargetVersePath, ContextIndex, TargetIndex))
	{
		return false;
	}
	return CanAccessNoLock(ContextIndex, TargetIndex, EAccessType::Write);
}

bool FVersePathRegistry::CanWrite(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const
{
	UE::TReadScopeLock _(Lock);
	if (!IsValidHandleNoLock(ContextHandle) || !IsValidHandleNoLock(TargetHandle))
	{
		return false;
	}
	return CanAccessNoLock(ContextHandle.Index, TargetHandle.Index, EAccessType::Write);
}

bool FVersePathRegistry::CanRead(const FStringView ContextVersePath, const FStringView TargetVersePath) const
{
	uint32 ContextIndex;
	uint32 TargetIndex;
	UE::TReadScopeLock _(Lock);
	if (!TryGetContextAndTargetIndicesNoLock(ContextVersePath, TargetVersePath, ContextIndex, TargetIndex))
	{
		return false;
	}
	return CanAccessNoLock(ContextIndex, TargetIndex, EAccessType::Read);
}

bool FVersePathRegistry::CanRead(const FPathHandle ContextHandle, const FPathHandle TargetHandle) const
{
	UE::TReadScopeLock _(Lock);
	if (!IsValidHandleNoLock(ContextHandle) || !IsValidHandleNoLock(TargetHandle))
	{
		return false;
	}
	return CanAccessNoLock(ContextHandle.Index, TargetHandle.Index, EAccessType::Read);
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
	}
	else if (AccessType == EAccessType::Write && !TargetData.IsVar())
	{
		// We can only write to var types
		return false;
	}

	const auto GetAccessLevel = [this](EAccessType AccessType, const FPathData& PathData, const TArray<FPathHandle>*& OutScopeAccessPaths)
		{
			EAccess AccessLevel;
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
	const EAccess AccessLevel = GetAccessLevel(AccessType, TargetData, ScopeAccessPaths);

	// Do access resolution logic. See CScope::CanAccess
	switch (AccessLevel)
	{
		case EAccess::Public:
		{
			// Access is permitted anywhere
			// This case is present to be complete for switch
			return true;
		}
		case EAccess::Scoped:
		case EAccess::Internal:
		{
			// for both internal and scoped, we may need to do some work to see if any parent scopes are scoped
			const uint32 ReferenceSiteModuleIndex = GetModuleNoLock(ContextIndex);
			const FPathData& ReferenceSiteModule = PathDatas[ReferenceSiteModuleIndex];

			// Note, Solaris has the concept of constrained definitions which allows us to conditionally perform these checks.
			// We can likely capture that flag in our PathData to do the same optimization here

			const uint32 TargetModuleIndex = GetModuleNoLock(TargetIndex);
			const FPathData& TargetModule = PathDatas[TargetModuleIndex];
			if (IsModuleSameOrChildOfNoLock(ReferenceSiteModuleIndex, TargetModuleIndex))
			{
				return true;
			}

			auto HasScopedAccess = [this, ReferenceSiteModuleIndex](const EAccess AccessLevel, const TArray<FPathHandle>* ScopeAccessPaths)
				{
					if (AccessLevel != EAccess::Scoped)
					{
						return false;
					}
					check(ScopeAccessPaths);
					FPathData Scope;
					for (const FPathHandle& ScopePath : *ScopeAccessPaths)
					{
						// The registry should know about any internal paths it contains
						checkf(IsValidHandleNoLock(ScopePath), TEXT("The verse path registry should know about all internal paths"));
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
			// parents of the definition gave access to the reference site
			FPathHandle ParentHandle = TargetData.Parent;
			while (IsValidHandleNoLock(ParentHandle))
			{
				const FPathData& ParentData = PathDatas[ParentHandle.Index];
				const TArray<FPathHandle>* ParentScopeAccessPaths = nullptr;
				const EAccess ParentAccessLevel = GetAccessLevel(AccessType, ParentData, ParentScopeAccessPaths);
				if (HasScopedAccess(ParentAccessLevel, ParentScopeAccessPaths))
				{
					return true;
				}
				ParentHandle = ParentData.Parent;
			}
			return false;
		}
		case EAccess::Protected:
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
		case EAccess::Private:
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
		case EAccess::EpicInternal:
		{
			// Todo: Will check if the target is under a few fixed epic owned modules
			return false;
		}
	}

	return false;
}

uint32 FVersePathRegistry::GetModuleNoLock(const uint32 Index) const
{
	FPathData PathData = PathDatas[Index];
	FPathHandle ModuleHandle = { Index, 0 }; // Generation isn't important for iteration
	while (PathData.Kind != EPathKind::Module)
	{
		ModuleHandle = PathData.Parent;
		if (!IsValidHandleNoLock(ModuleHandle))
		{
			break;
		}
		PathData = PathDatas[ModuleHandle.Index];
	}
	check(PathData.Kind == EPathKind::Module);
	return ModuleHandle.Index;
}

uint32 FVersePathRegistry::GetScopeClassOrInterfaceNoLock(const uint32 Index) const
{
	FPathData PathData = PathDatas[Index];
	FPathHandle ModuleHandle = { Index, 0 }; // Generation isn't important for iteration
	while (PathData.Kind != EPathKind::Class && PathData.Kind != EPathKind::Interface)
	{
		ModuleHandle = PathData.Parent;
		if (!IsValidHandleNoLock(ModuleHandle))
		{
			break;
		}
		PathData = PathDatas[ModuleHandle.Index];
	}
	check(ModuleHandle.IsNull() || PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface);
	return ModuleHandle.Index;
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

bool FVersePathRegistry::IsClassNoLock(uint32 ContextIndex, uint32 TargetIndex) const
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

bool FVersePathRegistry::IsModuleSameOrChildOfNoLock(const uint32 ContextIndex, const uint32 TargetIndex) const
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

template<typename CharType>
void FVersePathRegistry::NormalizeVersePath(TStringBuilderBase<CharType>& Builder, const FStringView VersePath) const
{
	// noop currently
	Builder.Append(VersePath);
}

FPathHandle FVersePathRegistry::FindOrAddPath(const FStringView VersePath, bool* bAlreadyExisted)
{
	// todo: change this to be conditional on a new method IsFullyQualifiedVersePath() so we can avoid a 
	// copy if the user keeps paths in a form the registry expects (whatever that ends up being).
	// Might moot once we intern the paths and defer the responsibility to the pathing impl. 
	TStringBuilder<256> Builder;
	NormalizeVersePath(Builder, VersePath);
	const FStringView NormalizedVersePath = Builder.ToView();
	const uint32 Hash = GetTypeHash(NormalizedVersePath);

	const auto FindByHash = [this](const uint32 Hash, const FStringView VersePath, bool* bAlreadyExisted) -> FPathHandle
		{
			const uint32* Index = PathToPathDataIndex.FindByHash(Hash, VersePath);
			if (bAlreadyExisted)
			{
				*bAlreadyExisted = !!Index;
			}

			if (Index)
			{
				return { *Index, Generations[*Index] };
			}
			return FPathHandle::Null;
		};

	{
		UE::TReadScopeLock _(Lock);
		const FPathHandle Handle = FindByHash(Hash, NormalizedVersePath, bAlreadyExisted);
		if (!Handle.IsNull())
		{
			return Handle;
		}
	}

	// Failed to find, take a write lock and try again, allocating if we fail again
	UE::TWriteScopeLock _(Lock);
	FPathHandle Handle = FindByHash(Hash, NormalizedVersePath, bAlreadyExisted);
	if (!Handle.IsNull())
	{
		return Handle;
	}
	Handle = AllocateHandleNoLock();
	PathToPathDataIndex.EmplaceByHash(Hash, NormalizedVersePath, Handle.Index);
	return Handle;
}

bool FVersePathRegistry::TryGetPathData(const FStringView VersePath, FPathData& OutPathData) const
{
	TStringBuilder<256> Builder;
	NormalizeVersePath(Builder, VersePath);
	const FStringView NormalizedVersePath = Builder.ToView();
	const uint32 Hash = GetTypeHash(NormalizedVersePath);

	UE::TReadScopeLock _(Lock);
	const uint32* Index = PathToPathDataIndex.FindByHash(Hash, NormalizedVersePath);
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

	UE::TReadScopeLock _(Lock);
	OutPathData = PathDatas[Handle.Index];
	return true;
}

FPathHandle FVersePathRegistry::FindPath(const FStringView VersePath) const
{
	TStringBuilder<256> Builder;
	NormalizeVersePath(Builder, VersePath);
	const FStringView NormalizedVersePath = Builder.ToView();

	UE::TReadScopeLock _(Lock);
	return FindPathNoLock(NormalizedVersePath);
}

void FVersePathRegistry::FixupInternalReferencesNoLock(const FRegistryBuilder& Builder, FPathHandle FixupHandle)
{
	FPathData& PathDataToFixup = PathDatas[FixupHandle.Index];
	if (PathDataToFixup.Parent.IsBuilderHandle())
	{
		const FPathData& BuilderParent = Builder.GetPathData(PathDataToFixup.Parent);
		PathDataToFixup.Parent = FindPathNoLock(BuilderParent.Path);
	}
	else if (!PathDataToFixup.Parent.IsNull())
	{
		// We have parent reference that doesn't come from the builder. Ensure our new path is marked as a child
		// We might be adding a child for the first time so FindOrAdd to ensure the child array exists
		ParentToChildren.FindOrAdd(PathDataToFixup.Parent.Index).Add(FixupHandle.Index);
	}

	if (PathDataToFixup.ClassSuper.IsBuilderHandle())
	{
		check(PathDataToFixup.Kind == EPathKind::Class || PathDataToFixup.Kind == EPathKind::Alias);
		const FPathData& BuilderSuper = Builder.GetPathData(PathDataToFixup.ClassSuper);
		PathDataToFixup.ClassSuper = FindPathNoLock(BuilderSuper.Path);
	}

	for (FPathHandle& InterfaceHandle : PathDataToFixup.Interfaces)
	{
		check(!InterfaceHandle.IsNull());
		if (InterfaceHandle.IsBuilderHandle())
		{
			const FPathData& BuilderInterface = Builder.GetPathData(InterfaceHandle);
			InterfaceHandle = FindPathNoLock(BuilderInterface.Path);
		}
	}

	for (FPathHandle& ScopeAccessHandle : PathDataToFixup.ReadScopeAccessPaths)
	{
		check(!ScopeAccessHandle.IsNull());
		if (ScopeAccessHandle.IsBuilderHandle())
		{
			const FPathData& BuilderInterface = Builder.GetPathData(ScopeAccessHandle);
			ScopeAccessHandle = FindPathNoLock(BuilderInterface.Path);
		}
	}

	for (FPathHandle& ScopeAccessHandle : PathDataToFixup.WriteScopeAccessPaths)
	{
		check(!ScopeAccessHandle.IsNull());
		if (ScopeAccessHandle.IsBuilderHandle())
		{
			const FPathData& BuilderInterface = Builder.GetPathData(ScopeAccessHandle);
			ScopeAccessHandle = FindPathNoLock(BuilderInterface.Path);
		}
	}

	for (FPathHandle& ScopeAccessHandle : PathDataToFixup.ConstructorScopeAccessPaths)
	{
		check(!ScopeAccessHandle.IsNull());
		if (ScopeAccessHandle.IsBuilderHandle())
		{
			const FPathData& BuilderInterface = Builder.GetPathData(ScopeAccessHandle);
			ScopeAccessHandle = FindPathNoLock(BuilderInterface.Path);
		}
	}
}

void FVersePathRegistry::RemoveSubtreeNoLock(const uint32 Root, 
	TMap<FString, TPair<FPathHandle, FPathHandle>>& PathToUpdatedHandles, FRegistryEvents* OutEvents)
{
	TSet<uint32>* ChildrenToRemove = ParentToChildren.Find(Root);
	if (!ChildrenToRemove)
	{
		return;
	}

	if (OutEvents)
	{
		OutEvents->RemovedPaths.Reserve(OutEvents->RemovedPaths.Num() + ChildrenToRemove->Num());
	}

	for (const uint32 Child : *ChildrenToRemove)
	{
		RemoveSubtreeNoLock(Child, PathToUpdatedHandles, OutEvents);

		if (OutEvents)
		{
			if (!PathToUpdatedHandles.Contains(PathDatas[Child].Path))
			{
				OutEvents->RemovedPaths.Emplace(Child, Generations[Child]);
			}
		}
		PathToPathDataIndex.Remove(PathDatas[Child].Path);
		FreeHandleNoLock(Child);
	}

	Roots.Remove(Root);
	ParentToChildren.Remove(Root);
}

void FVersePathRegistry::AddSubtreeNoLock(const FRegistryBuilder& Builder, const uint32 BuilderRoot, const uint32 DestRoot,
	TMap<FString, TPair<FPathHandle, FPathHandle>>& PathToUpdatedHandles, TArray<FPathHandle>& AddedHandles)
{
	const TSet<uint32>* ChildrenToAdd = Builder.Registry.ParentToChildren.Find(BuilderRoot);
	if (!ChildrenToAdd)
	{
		return;
	}

	TSet<uint32> DestChildren;
	DestChildren.Reserve(ChildrenToAdd->Num());
	AddedHandles.Reserve(AddedHandles.Num() + ChildrenToAdd->Num());

	for (const uint32 SrcChildIndex : *ChildrenToAdd)
	{
		const FPathData& SrcChildData = Builder.Registry.PathDatas[SrcChildIndex];
		FPathHandle DestChildHandle = AllocateHandleNoLock();
		if (TPair<FPathHandle, FPathHandle>* UpdatePair = PathToUpdatedHandles.Find(SrcChildData.Path))
		{
			UpdatePair->Value = DestChildHandle;
		}
		else
		{
			AddedHandles.Add(DestChildHandle);
		}
		
		const uint32 DestChildIndex = DestChildHandle.Index;
		PathDatas[DestChildIndex] = SrcChildData;
		PathToPathDataIndex.Add(SrcChildData.Path, DestChildIndex);
		DestChildren.Add(DestChildIndex);

		AddSubtreeNoLock(Builder, SrcChildIndex, DestChildIndex, PathToUpdatedHandles, AddedHandles);
	}
	ParentToChildren.Add(DestRoot, MoveTemp(DestChildren));
}

void FVersePathRegistry::Append(const FRegistryBuilder& Builder, FRegistryEvents* OutEvents)
{
	if (!Builder.Num())
	{
		return;
	}

	UE::TWriteScopeLock _(Lock);
	TMap<FString, TPair<FPathHandle, FPathHandle>> PathToUpdatedHandles;
	TArray<FPathHandle> AddedHandles;
	AddedHandles.Reserve(Builder.Registry.Roots.Num());

	for (const TPair<FString, uint32>& BuilderData : Builder.Registry.PathToPathDataIndex)
	{
		if (uint32* Index = PathToPathDataIndex.Find(BuilderData.Key))
		{
			// Only store key as we don't know the updated handle value yet
			TPair<FPathHandle, FPathHandle> UpdatePair;
			UpdatePair.Key = { *Index, 0 };
			PathToUpdatedHandles.Add(BuilderData.Key, MoveTemp(UpdatePair));
		}
	}

	// Remove all paths under the roots we are about to add
	for (const uint32 BuilderRootIndex : Builder.Registry.Roots)
	{
		const FPathData& BuilderRoot = Builder.Registry.PathDatas[BuilderRootIndex];

		// Remove old root
		uint32 RootIndexToRemove;
		if (PathToPathDataIndex.RemoveAndCopyValue(BuilderRoot.Path, RootIndexToRemove))
		{
			if (OutEvents)
			{
				if (!PathToUpdatedHandles.Contains(BuilderRoot.Path))
				{
					OutEvents->RemovedPaths.Emplace(RootIndexToRemove, Generations[RootIndexToRemove]);
				}
			}
			PathToPathDataIndex.Remove(PathDatas[RootIndexToRemove].Path);
			FreeHandleNoLock(RootIndexToRemove);

			// Found a matching root. Remove the entire sub-tree from the registry
			RemoveSubtreeNoLock(RootIndexToRemove, PathToUpdatedHandles, OutEvents);
		}
	}

	// Add all subtrees under the new roots
	for (const uint32 BuilderRootIndex : Builder.Registry.Roots)
	{
		// Add new root
		FPathHandle NewRootHandle = AllocateHandleNoLock();
		const FPathData& NewRootData = Builder.Registry.PathDatas[BuilderRootIndex];
		if (TPair<FPathHandle, FPathHandle>* UpdatePair = PathToUpdatedHandles.Find(NewRootData.Path))
		{
			UpdatePair->Value = NewRootHandle;
		}
		else
		{
			AddedHandles.Add(NewRootHandle);
		}

		const uint32 NewRootIndex = NewRootHandle.Index;
		PathDatas[NewRootIndex] = NewRootData;
		PathToPathDataIndex.Add(NewRootData.Path, NewRootIndex);

		// If a "root" was added in the builder, it might actually be a subtree instead so
		// only add it to the Roots list if it has no parent.
		if (PathDatas[NewRootIndex].Parent.IsNull())
		{
			Roots.Add(NewRootIndex);
		}

		AddSubtreeNoLock(Builder, BuilderRootIndex, NewRootIndex, PathToUpdatedHandles, AddedHandles);
	}

	// Now that we have added/update all paths, fixup any internal references for the new FPathDatas
	for (FPathHandle AddedHandle : AddedHandles)
	{
		FixupInternalReferencesNoLock(Builder, AddedHandle);
	}

	for (const TPair<FString, TPair<FPathHandle, FPathHandle>>& Pair : PathToUpdatedHandles)
	{
		const TPair<FPathHandle, FPathHandle>& OldToNewHandles = Pair.Value;
		FPathHandle NewHandle = OldToNewHandles.Value;
		FixupInternalReferencesNoLock(Builder, NewHandle);
	}

	if (OutEvents)
	{
		OutEvents->AddedPaths = MoveTemp(AddedHandles);
		PathToUpdatedHandles.GenerateValueArray(OutEvents->UpdatedPaths);
	}

	ShrinkNoLock();
}

void FVersePathRegistry::Dump(const FStringView DumpPath, bool bPrintChildren, TUniquePtr<FArchive> Ar) const
{
	TStringBuilder<1024> Builder;
	Builder.AppendChar(TEXT('\n'));

	auto AppendFlags = [](TStringBuilderBase<TCHAR>& Builder, EFlags Flags) 
		{
			Builder.Append(TEXT("Flags: "));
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
					Builder.Appendf(TEXT("%s|"), LexToString((EFlags)ToPrint));
				}
				ToPrint <<= 1;
			} while ((uint8)Flags >= ToPrint);
			Builder.RemoveSuffix(1);
		};
	auto AppendAccess = [this](TStringBuilderBase<TCHAR>& Builder, const FPathData& PathData) 
		{
			if (PathData.ReadAccess != EAccess::Scoped)
			{
				Builder.Appendf(TEXT("ReadAccess: %s"), LexToString(PathData.ReadAccess));
			}
			else
			{
				Builder.Append(TEXT("ScopeReadAccess: ["));
				for (const FPathHandle ScopeHandle : PathData.ReadScopeAccessPaths)
				{
					const FPathData& ScopeData = PathDatas[ScopeHandle.Index];
					Builder.Appendf(TEXT("%s, "), *ScopeData.Path);
				}
				Builder.RemoveSuffix(2);
				Builder.Append(TEXT("]"));
			}

			if (PathData.IsVar())
			{
				Builder.Append(TEXT(", "));
				if (PathData.WriteAccess != EAccess::Scoped)
				{
					Builder.Appendf(TEXT("WriteAccess: %s"), LexToString(PathData.WriteAccess));
				}
				else
				{
					Builder.Append(TEXT("ScopeWriteAccess: ["));
					for (const FPathHandle ScopeHandle : PathData.WriteScopeAccessPaths)
					{
						const FPathData& ScopeData = PathDatas[ScopeHandle.Index];
						Builder.Appendf(TEXT("%s, "), *ScopeData.Path);
					}
					Builder.RemoveSuffix(2);
					Builder.Append(TEXT("]"));
				}
			}
			else if (PathData.Kind == EPathKind::Class)
			{
				Builder.Append(TEXT(", "));
				if (PathData.ConstructorAccess != EAccess::Scoped)
				{
					Builder.Appendf(TEXT("ConstructorAccess: %s"), LexToString(PathData.ConstructorAccess));
				}
				else
				{
					Builder.Append(TEXT("ScopeConstructorAccess: ["));
					for (const FPathHandle ScopeHandle : PathData.ConstructorScopeAccessPaths)
					{
						const FPathData& ScopeData = PathDatas[ScopeHandle.Index];
						Builder.Appendf(TEXT("%s, "), *ScopeData.Path);
					}
					Builder.RemoveSuffix(2);
					Builder.Append(TEXT("]"));
				}
			}
		};

	auto AppendPathData = [this, &AppendAccess, &AppendFlags](TStringBuilderBase<TCHAR>& Builder, const FPathData& PathData)
		{
			Builder.Appendf(TEXT("%ls"), *PathData.Path);
			Builder.Appendf(TEXT(" (Kind: %s"), LexToString(PathData.Kind));
			Builder.Append(TEXT(", "));
			AppendFlags(Builder, PathData.Flags);
			Builder.Append(TEXT(", "));
			AppendAccess(Builder, PathData);
			Builder.Append(TEXT(")"));

			if (!PathData.Parent.IsNull())
			{
				const FPathData& ParentData = PathDatas[PathData.Parent.Index];
				Builder.Appendf(TEXT(" - Parent: %s"), *ParentData.Path);
			}

			if (PathData.Kind == EPathKind::Class || PathData.Kind == EPathKind::Interface)
			{
				if (!PathData.ClassSuper.IsNull())
				{
					check(PathData.Kind == EPathKind::Class);
					const FPathData& SuperData = PathDatas[PathData.ClassSuper.Index];
					Builder.Appendf(TEXT(" - SuperClass: %s"), *SuperData.Path);
				}

				if (PathData.Interfaces.Num())
				{
					Builder.Append(TEXT(" - Interfaces: ["));
					for (FPathHandle InterfaceHandle : PathData.Interfaces)
					{
						const FPathData& InterfaceData = PathDatas[InterfaceHandle.Index];
						Builder.Appendf(TEXT("%s, "), *InterfaceData.Path);
					}
					Builder.RemoveSuffix(2);
					Builder.Append(TEXT("]"));
				}
			}

			Builder.Append(TEXT("\n"));
		};

	auto DumpChildren = [this, &AppendPathData](TStringBuilderBase<TCHAR>& Builder, uint32 Root, int32 Indent, auto&& DumpChildren) -> void
		{
			for (int32 i = 0; i < Indent; ++i)
			{
				Builder.AppendChar(TEXT('\t'));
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
						return PathDatas[Lhs].Path < PathDatas[Rhs].Path;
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
	UE::TReadScopeLock _(Lock);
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
				return PathDatas[Lhs].Path < PathDatas[Rhs].Path;
			});

		for (uint32 Root : SortedRoots)
		{
			DumpChildren(Builder, Root, 0, DumpChildren);
		}
	}
	else 
	{
		FPathHandle PathHandle = FindPathNoLock(DumpPath);
		if (PathHandle.IsNull())
		{
			UE_LOGFMT(LogAssetRegistry, Error, "Path '{DumpPath}' is not in the registry.", DumpPath);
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

	if (Ar)
	{
		Ar->Logf(TEXT("%s"), Builder.ToString());
	}
	else
	{
		UE_LOGF(LogAssetRegistry, Display, "\n\n%ls", Builder.ToString());
	}
}

///////////////////////////////////////////////////////
// FRegistryEvents
///////////////////////////////////////////////////////

void FRegistryEvents::Reset()
{
	RemovedPaths.Empty();
	AddedPaths.Empty();
	UpdatedPaths.Empty();
}

///////////////////////////////////////////////////////
// FRegistryBuilder
///////////////////////////////////////////////////////

FPathHandle FRegistryBuilder::FindPath(const FStringView VersePath)
{
	FPathHandle Handle = Registry.FindPath(VersePath);
	Handle.Generation |= (!Handle.IsNull() * FPathHandle::BuilderHandleFlag);
	return Handle;
}

FPathHandle FRegistryBuilder::FindOrAddRootPath(const FStringView VersePath, bool* bAlreadyExisted)
{
	bool bLocalAlreadyExists = false;
	FPathHandle Handle = Registry.FindOrAddPath(VersePath, &bLocalAlreadyExists);
	Handle.Generation |= (!Handle.IsNull() * FPathHandle::BuilderHandleFlag);

	if (bAlreadyExisted)
	{
		*bAlreadyExisted = bLocalAlreadyExists;
	}
	// We haven't seen this path before so add it as a root.
	if (!bLocalAlreadyExists)
	{
		Registry.Roots.Add(Handle.Index);
	}
	return Handle;
}

FPathHandle FRegistryBuilder::FindOrAddPath(const FStringView VersePath, bool* bAlreadyExisted)
{
	FPathHandle Handle = Registry.FindOrAddPath(VersePath, bAlreadyExisted);
	Handle.Generation |= (!Handle.IsNull() * FPathHandle::BuilderHandleFlag);
	return Handle;
}

bool FRegistryBuilder::AddRoot(const FPathHandle PathHandle)
{
	checkf(PathHandle.IsBuilderHandle(),
		TEXT("It is not valid to add handles from the global registry as a root of the FRegistryBuilder. ")
		TEXT("Children to global registry handles should be added as a root in the builder with a reference to the external parent handle forming a new subtree in the builder."));
	if (!Registry.IsValidHandleNoLock(PathHandle))
	{
		return false;
	}
	Registry.Roots.Add(PathHandle.Index);	
	return true;
}

bool FRegistryBuilder::AddChild(const FPathHandle ParentHandle, const FPathHandle ChildHandle)
{
	if (!Registry.IsValidHandleNoLock(ParentHandle))
	{
		return false;
	}

	if (!Registry.IsValidHandleNoLock(ChildHandle))
	{
		return false;
	}

	checkf(ParentHandle.IsBuilderHandle() && ChildHandle.IsBuilderHandle(),
		TEXT("It is not valid to add handles from the global registry as a part of the FRegistryBuilder tree. ")
		TEXT("Children to global registry handles should be added as a root in the builder with a reference to the external parent handle forming a new subtree in the builder."));

	TSet<uint32>& Children = Registry.ParentToChildren.FindOrAdd(ParentHandle.Index);
	Children.Add(ChildHandle.Index);

	return true;
}

} // namespace VersePathRegistry
