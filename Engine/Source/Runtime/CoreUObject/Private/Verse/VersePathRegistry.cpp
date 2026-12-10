// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/VersePathRegistry.h" 

#include "Async/ParallelFor.h"
#include "Async/UniqueLock.h"
#include "Containers/StringFwd.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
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
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtr.h"
#include "VerseVM/VVMVerse.h"

DEFINE_LOG_CATEGORY(LogVersePathRegistry);
LLM_DEFINE_STATIC_TAG(VersePathRegistry);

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

static TAutoConsoleVariable<bool> CVarVersePathRegistryReportStaleReferences(
	TEXT("VersePathRegistry.ReportStaleReferences"),
	!UE_BUILD_SHIPPING, // Enabled for non-shipping temporarily while we let CI harden stale reference culling
	TEXT("When true, every registry change that removes paths walks all live paths and logs a warning for each ")
	TEXT("reference to a removed path.\n"),
	ECVF_Default);

namespace UE::VersePathRegistry
{
const FGuid FVersePathRegistrySerializationVersion::GUID(0x7B3E1A42, 0x9C5D4F18, 0xA6E20B7C, 0x4D8F3E90);
static FCustomVersionRegistration GRegisterVersePathRegistryVersion(
	FVersePathRegistrySerializationVersion::GUID,
	FVersePathRegistrySerializationVersion::LatestVersion,
	TEXT("VersePathRegistrySerializationVersion"));
	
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
	static_assert((int32)EFlags::Count == 8, "Missing handling of an EFlags value");
	switch (Flags)
	{
		case EFlags::None: return TEXT("None");
		case EFlags::Var: return TEXT("Var");
		case EFlags::Abstract: return TEXT("Abstract");
		case EFlags::Final: return TEXT("Final");
		case EFlags::EpicInternalScope: return TEXT("EpicInternalScope");
		case EFlags::IgnoreAccessSpecifiers: return TEXT("IgnoreAccessSpecifiers");
		case EFlags::IgnoreConstructorAccessSpecifier: return TEXT("IgnoreConstructorAccessSpecifier");
		case EFlags::Preserve: return TEXT("Preserve");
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

	// Garbage collection destroys payloads in no particular order, possibly over several frames, so a package can go before
	// the packages that depend on it. Flushing after the purge unregisters everything it collected together, so no
	// remaining path references a freed one.
	[[maybe_unused]] static const FDelegateHandle FlushUnregistersAfterPurge = FCoreUObjectDelegates::GetPostPurgeGarbageDelegate().AddLambda(
		[]()
		{
			Get().FlushPendingUnregisters();
		});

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

bool FVersePathRegistry::CanAccessDynamicField(const UE::Core::FWeakVersePath ContextVersePath, const UE::Core::FWeakVersePath DeclaringClassVersePath, const EVerseAccessLevel AccessLevel, TConstArrayView<UE::Core::FStrongVersePath> ScopePaths) const
{
	// Hot path
	{
		TSharedLock<FTransactionallySafeSharedMutex> _(Lock);
		if (bIntervalLabelsValid)
		{
			return CanAccessDynamicFieldNoLock(ContextVersePath, DeclaringClassVersePath, AccessLevel, ScopePaths);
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
	return CanAccessDynamicFieldNoLock(ContextVersePath, DeclaringClassVersePath, AccessLevel, ScopePaths);
}

bool FVersePathRegistry::CanAccessDynamicFieldNoLock(const UE::Core::FWeakVersePath ContextVersePath, const UE::Core::FWeakVersePath DeclaringClassVersePath, const EVerseAccessLevel AccessLevel, TConstArrayView<UE::Core::FStrongVersePath> ScopePaths) const
{
	const uint32* ContextIndexPtr = PathToPathDataIndex.FindByHash(GetTypeHashHelper(ContextVersePath), ContextVersePath);
	if (!ContextIndexPtr)
	{
		// A context can't be checked without its registry data, so an unknown one, the invalid handle included, fails closed at every level,
		// Public too. A caller whose path was lost to a bug then can't read a field it otherwise couldn't.
		UE_LOGFMT(LogVersePathRegistry, Warning, "Context path {VersePath} does not exist in the Verse Path Registry.", ContextVersePath.ToString());
		return false;
	}
	const uint32 ContextIndex = *ContextIndexPtr;

	// Like a static field, a dynamic one is only accessible where the class declaring it is readable, enclosing modules included.
	// A class registers when its package is compiled or loaded with its cooked payload, so one the registry doesn't know is stale data,
	// such as content cooked without a payload, and fails closed like an unknown context. A field without a declaring class, such as a
	// child added at runtime, has nothing enclosing it.
	uint32 DeclaringClassIndex = FPathHandle::Null.Index;
	if (DeclaringClassVersePath.IsValidHandle())
	{
		const uint32* DeclaringClassIndexPtr = PathToPathDataIndex.FindByHash(GetTypeHashHelper(DeclaringClassVersePath), DeclaringClassVersePath);
		if (!DeclaringClassIndexPtr)
		{
			UE_LOGFMT(LogVersePathRegistry, Warning, "Declaring class path {VersePath} does not exist in the Verse Path Registry.", DeclaringClassVersePath.ToString());
			return false;
		}
		DeclaringClassIndex = *DeclaringClassIndexPtr;
		if (!CanAccessNoLock(ContextIndex, DeclaringClassIndex, EAccessType::Read))
		{
			return false;
		}
	}

	if (AccessLevel == EVerseAccessLevel::Public)
	{
		return true;
	}
	if (AccessLevel == EVerseAccessLevel::EpicInternal)
	{
		return EnumHasAnyFlags(PathDatas[ContextIndex].Flags, EFlags::EpicInternalScope);
	}

	const uint32 ContextModuleIndex = GetModuleNoLock(ContextIndex);
	const uint32 ContextClassOrInterfaceIndex = GetScopeClassOrInterfaceNoLock(ContextIndex);
	// Unlike a CanRead target, a scope is what the field is declared in or scoped to, so a module scope is its own module.
	const auto IsGrantedByScope = [this, AccessLevel, ContextModuleIndex, ContextClassOrInterfaceIndex](const uint32 ScopeIndex)
	{
		switch (AccessLevel)
		{
			case EVerseAccessLevel::Internal:
			case EVerseAccessLevel::Scoped:
			{
				const uint32 ScopeModuleIndex = GetModuleNoLock(ScopeIndex);
				return ContextModuleIndex && ScopeModuleIndex && IsModuleSameOrChildOfNoLock(ContextModuleIndex, ScopeModuleIndex);
			}
			case EVerseAccessLevel::Private:
			{
				return ContextClassOrInterfaceIndex && ContextClassOrInterfaceIndex == GetScopeClassOrInterfaceNoLock(ScopeIndex);
			}
			case EVerseAccessLevel::Protected:
			{
				return IsProtectedAccessibleNoLock(ContextClassOrInterfaceIndex, GetScopeClassOrInterfaceNoLock(ScopeIndex));
			}
			default:
			{
				return false;
			}
		}
	};

	// From FN 42.00 a field's own level depends only on where it's declared and the modules it names, as CheckScopedAccessLevelHelper no
	// longer looks at the definitions enclosing it. So the declaring class grants what it does for a static field without a scope naming it.
	if (DeclaringClassIndex != FPathHandle::Null.Index && IsGrantedByScope(DeclaringClassIndex))
	{
		return true;
	}

	for (const UE::Core::FStrongVersePath& ScopePath : ScopePaths)
	{
		const UE::Core::FWeakVersePath ScopeVersePath = ScopePath.ToWeak();
		const uint32* ScopeIndexPtr = PathToPathDataIndex.FindByHash(GetTypeHashHelper(ScopeVersePath), ScopeVersePath);
		// A scope that is not registered grants nothing until it is registered.
		if (ScopeIndexPtr && IsGrantedByScope(*ScopeIndexPtr))
		{
			return true;
		}
	}

	return false;
}

bool FVersePathRegistry::CanAccessNoLock(const uint32 ContextIndex, const uint32 TargetIndex, EAccessType AccessType) const
{
	if (!CanAccessDefinitionNoLock(ContextIndex, TargetIndex, AccessType))
	{
		return false;
	}

	// CScope::CanAccess also requires the enclosing definition to be accessible, recursively, so a public member of an internal class is
	// denied wherever the class is. A path's parent is its enclosing definition, and an enclosing definition is only ever read.
	// A public parent grants everywhere, so the walk only visits the non-public ones.
	bool bEnclosesContext = false;
	for (uint32 AncestorIndex = GetNonPublicAncestorNoLock(TargetIndex); AncestorIndex != FPathHandle::Null.Index; AncestorIndex = GetNonPublicAncestorNoLock(AncestorIndex))
	{
		// Once a parent encloses the context, every parent above it does too, and an internal or scoped definition is readable from
		// inside itself, so only the other levels still need the full check. The interval test works for any path, not only modules.
		bEnclosesContext = bEnclosesContext || IsModuleSameOrChildOfNoLock(ContextIndex, AncestorIndex);
		const EVerseAccessLevel AncestorAccess = PathDatas[AncestorIndex].ReadAccess;
		const bool bGrantedFromInside = bEnclosesContext && (AncestorAccess == EVerseAccessLevel::Internal || AncestorAccess == EVerseAccessLevel::Scoped);
		if (!bGrantedFromInside && !CanAccessDefinitionNoLock(ContextIndex, AncestorIndex, EAccessType::Read))
		{
			return false;
		}
	}
	return true;
}

bool FVersePathRegistry::CanAccessDefinitionNoLock(const uint32 ContextIndex, const uint32 TargetIndex, EAccessType AccessType) const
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

	const auto GetAccessLevel = [this](EAccessType AccessType, const FPathData& PathData, const TArray<FScopeAccessPath>*& OutScopeAccessPaths)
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

	const TArray<FScopeAccessPath>* ScopeAccessPaths = nullptr;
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
			// Both grant the module enclosing the target, and scoped also grants the modules it names.
			const uint32 ReferenceSiteModuleIndex = GetModuleNoLock(ContextIndex);

			// Note, Solaris has the concept of constrained definitions which allows us to conditionally perform these checks.
			// We can likely capture that flag in our PathData to do the same optimization here

			// Like Definition._EnclosingScope.GetModule() in CScope::CanAccess, this is the module enclosing the target, which for a
			// module is its parent's. The compiler makes root modules public, so a root module stands in for its own.
			const uint32 TargetModuleIndex = TargetData.Kind == EPathKind::Module && IsValidHandleNoLock(TargetData.Parent)
				? GetModuleNoLock(TargetData.Parent.Index)
				: GetModuleNoLock(TargetIndex);
			if (IsModuleSameOrChildOfNoLock(ReferenceSiteModuleIndex, TargetModuleIndex))
			{
				return true;
			}

			// A scoped enclosing definition doesn't grant the definitions inside it, as CheckScopedAccessLevelHelper skips that walk
			// from FN 42.00, so only the target's own scopes are left.
			if (AccessLevel != EVerseAccessLevel::Scoped)
			{
				return false;
			}
			check(ScopeAccessPaths);
			for (const FScopeAccessPath& Scope : *ScopeAccessPaths)
			{
				// A grant to a module that is not registered grants nothing until it is.
				const uint32 ScopeIndex = ResolveScopeIndexNoLock(Scope);
				if (ScopeIndex != FPathHandle::Null.Index && IsModuleSameOrChildOfNoLock(ReferenceSiteModuleIndex, ScopeIndex))
				{
					return true;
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
			return IsProtectedAccessibleNoLock(ContextClassOrInterfaceIndex, GetScopeClassOrInterfaceNoLock(TargetLogicalScopeIndex));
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

bool FVersePathRegistry::IsProtectedAccessibleNoLock(const uint32 ContextClassOrInterfaceIndex, const uint32 TargetClassOrInterfaceIndex) const
{
	if (!ContextClassOrInterfaceIndex || !TargetClassOrInterfaceIndex)
	{
		return false;
	}

	const FPathData& ContextClassOrInterfaceData = PathDatas[ContextClassOrInterfaceIndex];
	const FPathData& TargetClassOrInterfaceData = PathDatas[TargetClassOrInterfaceIndex];
	if (ContextClassOrInterfaceData.Kind == EPathKind::Class)
	{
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
		if (TargetClassOrInterfaceData.Kind == EPathKind::Interface)
		{
			return IsInterfaceNoLock(ContextClassOrInterfaceIndex, TargetClassOrInterfaceIndex);
		}
	}
	return false;
}

uint32 FVersePathRegistry::GetModuleRawNoLock(const uint32 Index) const
{
	const FPathData* PathData = &PathDatas[Index];
	uint32 ModuleIndex = Index;
	// An acyclic parent chain visits each slot at most once, so more than PathDatas.Num() steps means a parent cycle (input
	// corruption). Bail instead of spinning under the registry lock, because this bake-time walk runs before
	// RebuildIntervalLabelsNoLock gets a chance to assert on the cycle.
	int32 StepsRemaining = PathDatas.Num();
	while (PathData->Kind != EPathKind::Module)
	{
		ModuleIndex = PathData->Parent.Index;
		if (ModuleIndex == FPathHandle::Null.Index)
		{
			break;
		}
		if (--StepsRemaining < 0)
		{
			checkf(false, TEXT("VersePathRegistry: parent cycle detected resolving module -- input corruption"));
			return FPathHandle::Null.Index;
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
	// Depth cap against a parent cycle, see GetModuleRawNoLock.
	int32 StepsRemaining = PathDatas.Num();
	while (PathData->Kind != EPathKind::Class && PathData->Kind != EPathKind::Interface)
	{
		ModuleIndex = PathData->Parent.Index;
		if (ModuleIndex == FPathHandle::Null.Index)
		{
			break;
		}
		if (--StepsRemaining < 0)
		{
			checkf(false, TEXT("VersePathRegistry: parent cycle detected resolving scope class/interface -- input corruption"));
			return FPathHandle::Null.Index;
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

uint32 FVersePathRegistry::GetNonPublicAncestorRawNoLock(const uint32 Index) const
{
	// Depth cap against a parent cycle, see GetModuleRawNoLock.
	int32 StepsRemaining = PathDatas.Num();
	FPathHandle ParentHandle = PathDatas[Index].Parent;
	while (IsValidHandleNoLock(ParentHandle))
	{
		if (PathDatas[ParentHandle.Index].ReadAccess != EVerseAccessLevel::Public)
		{
			return ParentHandle.Index;
		}
		if (--StepsRemaining < 0)
		{
			checkf(false, TEXT("VersePathRegistry: parent cycle detected walking non-public ancestors -- input corruption"));
			return FPathHandle::Null.Index;
		}
		ParentHandle = PathDatas[ParentHandle.Index].Parent;
	}
	return FPathHandle::Null.Index;
}

uint32 FVersePathRegistry::GetNonPublicAncestorNoLock(const uint32 Index) const
{
	checkSlow(BakedNonPublicAncestor.IsValidIndex(Index));
	return BakedNonPublicAncestor[Index];
}

void FVersePathRegistry::BakeDerivedDataNoLock(TArray<FPathHandle>* OutEpicInternalFlipped)
{
	const int32 Num = PathDatas.Num();

	// Default free/invalid slots to the invalid index so stray reads are detectable, not UB.
	BakedModuleIndex.Init(FPathHandle::Null.Index, Num);
	BakedScopeClassOrInterface.Init(FPathHandle::Null.Index, Num);
	BakedNonPublicAncestor.Init(FPathHandle::Null.Index, Num);

	// Only live indices (values of PathToPathDataIndex) have valid Kind/Parent to walk.
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		const uint32 Index = Pair.Value;
		BakedModuleIndex[Index] = GetModuleRawNoLock(Index);
		BakedScopeClassOrInterface[Index] = GetScopeClassOrInterfaceRawNoLock(Index);
		BakedNonPublicAncestor[Index] = GetNonPublicAncestorRawNoLock(Index);
	}

	// EpicInternalScope is inherited, so a reparent that moved a capable-root boundary can change it on descendants.
	BakeEpicInternalScopeNoLock(OutEpicInternalFlipped);

	// The full bake is O(live). Rebuild the interval labels here so large-batch/Empty/construction all leave the labels
	// valid. The incremental path (BakeDerivedDataForAffectedNoLock) instead just invalidates
	// them to be lazily rebuilt on the next read.
	RebuildIntervalLabelsNoLock();
}

void FVersePathRegistry::BakeDerivedDataForAffectedNoLock(TConstArrayView<FPathHandle> AddedHandles,
	TConstArrayView<FPathHandle> UpdatedHandles, TArray<FPathHandle>* OutEpicInternalFlipped)
{
	// A no-op mutation (e.g. an identical re-registration) leaves every baked value and the interval labels valid. Return
	// before invalidating the labels, which would force an O(live) rebuild for nothing.
	if (AddedHandles.IsEmpty() && UpdatedHandles.IsEmpty())
	{
		return;
	}

	// Untouched live slots keep their previous baked values (see the completeness argument at the end).
	//
	// When a large fraction of the registry is affected (e.g. initial registration), overlapping subtree re-bakes cost
	// O(affected * depth), so a flat O(live) full bake with the same result is cheaper.
	const int32 NumLive = PathToPathDataIndex.Num();
	if (AddedHandles.Num() + UpdatedHandles.Num() >= NumLive / 2)
	{
		BakeDerivedDataNoLock(OutEpicInternalFlipped);
		return;
	}

	// PathDatas only grows across mutations, so this only appends the slots allocated this mutation. New slots default to
	// 0 (FPathHandle::Null.Index), matching what a full bake stores for free slots.
	const int32 Num = PathDatas.Num();
	BakedModuleIndex.SetNum(Num);
	BakedScopeClassOrInterface.SetNum(Num);
	BakedNonPublicAncestor.SetNum(Num);
	// The interval labels are left invalid here, but their arrays must stay co-sized with PathDatas.
	BakedEnter.SetNum(Num);
	BakedExit.SetNum(Num);
	BakedClassEnter.SetNum(Num);
	BakedClassExit.SetNum(Num);

	// Every baked value (including the inherited flags) depends on the data of all ancestors, so a changed node re-bakes its
	// whole subtree, even unchanged descendants. ParentToChildren and Parent are already reconciled, so both walk directions
	// see the final hierarchy.
	// Each node is baked at most once per mutation. The result depends only on the final hierarchy, so this skips overlapping
	// subtrees, and it bounds the walk if a malformed batch left a ParentToChildren cycle (which would otherwise spin forever
	// under the unique lock).
	TSet<uint32> RebakedIndices;
	auto RebakeSubtree = [this, OutEpicInternalFlipped, &RebakedIndices](const uint32 RootIndex)
	{
		TArray<uint32, TInlineAllocator<64>> Stack;
		Stack.Push(RootIndex);
		while (!Stack.IsEmpty())
		{
			const uint32 Index = Stack.Pop();
			bool bAlreadyRebaked = false;
			RebakedIndices.Add(Index, &bAlreadyRebaked);
			if (bAlreadyRebaked)
			{
				continue;
			}
			BakedModuleIndex[Index] = GetModuleRawNoLock(Index);
			BakedScopeClassOrInterface[Index] = GetScopeClassOrInterfaceRawNoLock(Index);
			BakedNonPublicAncestor[Index] = GetNonPublicAncestorRawNoLock(Index);
			// This also reaches descendants from other packages, which the per-builder reconcile never revisits. A flip has no
			// own-data change, so collect it for the caller to report as updated (e.g. for TEDS access tags).
			if (ApplyEpicInternalScopeNoLock(Index) && OutEpicInternalFlipped)
			{
				OutEpicInternalFlipped->Add(FPathHandle{ Index, Generations[Index] });
			}
			if (const TSet<uint32>* Children = ParentToChildren.Find(Index))
			{
				for (const uint32 Child : *Children)
				{
					Stack.Push(Child);
				}
			}
		}
	};

	for (const FPathHandle Handle : AddedHandles)
	{
		RebakeSubtree(Handle.Index);
	}
	for (const FPathHandle Handle : UpdatedHandles)
	{
		RebakeSubtree(Handle.Index);
	}

	// Rebuilding the interval labels is O(live), so only mark them dirty to keep registration O(delta). The next access query
	// rebuilds them lazily, and until then the ancestry checks fall back to the raw walk.
	bIntervalLabelsValid = false;

	// Why this is complete. A live path P that was neither added nor updated was not re-baked. Its baked value depends only on
	// its own data (unchanged) and its ancestors'. An ancestor whose data changed fails PathDataMatchesDescNoLock and is marked
	// updated (or is new), so P was re-baked as part of that subtree. Inserting a node into P's chain re-parents P, which marks
	// P updated. A cull removes whole subtrees, so P's ancestor handles still resolve to the same live paths, and P's previous
	// value and interval labels are still correct.
}

void FVersePathRegistry::RebuildIntervalLabelsNoLock() const
{
	const int32 Num = PathDatas.Num();

	// -----------------------------------------------------------------------------------------------------------------
	// Module interval labels. Built from Parent.Index -- the exact data IsModuleSameOrChildOfRawNoLock walks -- rather
	// than the registry's Roots/ParentToChildren, so the O(1) interval test is consistent with the raw walk for every
	// live node (Roots/ParentToChildren can diverge from Parent.Index, e.g. a stale or cyclic ParentToChildren). Both
	// non-clean-forest cases are input corruption and assert.
	//   - A Parent.Index cycle (Verse types cannot have a parent cycle).
	//   - A live node whose parent is not live. A cull removes whole subtrees, and a package is only removed together with
	//     the packages that depend on it, so a live path's parent is always live.
	BakedEnter.Init(0, Num);
	BakedExit.Init(0, Num);

	TMap<uint32, TArray<uint32>> ParentToLiveChildren;
	TArray<uint32, TInlineAllocator<64>> ModuleRoots;
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		const uint32 Index = Pair.Value;
		const FPathHandle ParentHandle = PathDatas[Index].Parent;
		if (ParentHandle.IsNull())
		{
			ModuleRoots.Add(Index);
		}
		else
		{
			checkf(IsValidHandleNoLock(ParentHandle), TEXT("VersePathRegistry: a live path has a freed parent building module interval labels -- input corruption"));
			ParentToLiveChildren.FindOrAdd(ParentHandle.Index).Add(Index);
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

	// With roots = live nodes with a null parent, following Parent.Index up from any live node terminates at a root, so
	// every live node is reachable. A still-unvisited live node can only be part of a Parent.Index cycle, which is input
	// corruption (Verse types cannot have a parent cycle) -- assert. (RunDFS still labels it in a checks-off build so every
	// node has an interval.)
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
	// single-parent so the super graph is a forest unless it has a cycle, which is input corruption (Verse classes cannot
	// have a cyclic hierarchy) and asserts. These labels are compared only against each other, never against the module
	// labels, so they use a fresh counter.
	BakedClassEnter.Init(0, Num);
	BakedClassExit.Init(0, Num);

	// Transient super -> subclasses adjacency, bucketing each live class under its ClassSuper. A class whose ClassSuper is
	// Null or not a live class is a class-forest root. Only live classes are considered, so only live indices get labeled.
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
			// A null super, or a super path that is no longer a class (another package's reconcile can change its kind without
			// revisiting this subclass), is not an inheritance edge, so this class is a root. IsClassRawNoLock stops at the same
			// point, so the labels stay consistent with the raw walk.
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

	// Any still-unvisited live class can only be part of a ClassSuper cycle (classes with a null or non-class super are
	// roots and were already visited). A cyclic class hierarchy is input corruption -- assert. (RunClassDFS still labels
	// it in a checks-off build so every class has an interval.)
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
		// A null super, or one changed to a non-class by another package's reconcile (which does not revisit this subclass),
		// ends the chain instead of walking onto a non-class.
		const FPathHandle SuperHandle = RelatedClassData.ClassSuper;
		if (!IsValidHandleNoLock(SuperHandle) || PathDatas[SuperHandle.Index].Kind != EPathKind::Class)
		{
			return false;
		}
		RelatedClass = SuperHandle.Index;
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
	// (A ClassSuper cycle asserts during the rebuild, and a super that is not a live class roots the subclass there just as it
	// ends the raw walk, so valid labels always match the raw walk.)
	if (bIntervalLabelsValid)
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
		// A stable handle can point at a path whose kind changed (e.g. an interface re-registered as a non-interface), so
		// only follow edges that still resolve to a live Interface, as IsClassRawNoLock does for classes.
		if (IsValidHandleNoLock(SuperInterface) && PathDatas[SuperInterface.Index].Kind == EPathKind::Interface
			&& IsInterfaceNoLock(SuperInterface.Index, TargetIndex))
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
		// Only follow a live Interface edge (see IsInterfaceNoLock).
		if (IsValidHandleNoLock(SuperInterface) && PathDatas[SuperInterface.Index].Kind == EPathKind::Interface
			&& IsInterfaceNoLock(SuperInterface.Index, TargetIndex))
		{
			return true;
		}
	}
	// ClassSuper shares storage with TypeAliasTarget, so if a super is re-registered as an Alias, the subclass's ClassSuper
	// points at an Alias holding the alias target. Following it would report a bogus implements relation and grant
	// protected access through an unrelated class.
	const FPathHandle Super = ContextData.ClassSuper;
	if (IsValidHandleNoLock(Super) && PathDatas[Super.Index].Kind == EPathKind::Class)
	{
		return IsInterfaceImplementorNoLock(Super.Index, TargetIndex);
	}
	return false;
}

bool FVersePathRegistry::IsModuleSameOrChildOfRawNoLock(const uint32 ContextIndex, const uint32 TargetIndex) const
{
	uint32 ContextParentIndex = ContextIndex;
	// Depth cap against a parent cycle, see GetModuleRawNoLock. This is the dirty-label fallback, so it can run before the
	// rebuild has asserted on the cycle.
	int32 StepsRemaining = PathDatas.Num();
	do
	{
		if (TargetIndex == ContextParentIndex)
		{
			return true;
		}
		check(ContextParentIndex < (uint32)PathDatas.Num());
		const FPathData& ContextParentData = PathDatas[ContextParentIndex];
		ContextParentIndex = ContextParentData.Parent.Index;
		if (--StepsRemaining < 0)
		{
			checkf(false, TEXT("VersePathRegistry: parent cycle detected in module ancestor walk -- input corruption"));
			return false;
		}
	} while (ContextParentIndex);
	return false;
}

bool FVersePathRegistry::IsModuleSameOrChildOfNoLock(const uint32 ContextIndex, const uint32 TargetIndex) const
{
	// O(1) Euler-tour interval test: TargetIndex is ancestor-or-equal of ContextIndex iff Target's [Enter,Exit]
	// interval contains Context's. Equivalent to the raw upward walk (see IsModuleSameOrChildOfRawNoLock) because
	// the raw walk returns true exactly when Target is encountered walking up from Context. Falls back to the walk
	// whenever the labels are dirty (invalidated by an incremental registration and not yet lazily rebuilt), so a
	// writer invalidating between a rebuild and a reader's shared lock can never produce a wrong answer. (A freed parent or
	// a parent cycle asserts during the rebuild, so valid labels always match the raw walk.)
	if (bIntervalLabelsValid)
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

	// The handle may have come from any builder in the batch. AddSubtreeNoLock lets the last builder describing a shared path
	// win, so resolve references from that same descriptor. Mixing builders could pair one builder's access level with
	// another's scope list (e.g. a Scoped level with no scope paths).
	const FRegistryBuilder::FPathDesc* PathDescPtr = nullptr;
	for (int32 BuilderIndex = Builders.Num() - 1; BuilderIndex >= 0; --BuilderIndex)
	{
		const FRegistryBuilder* Builder = Builders[BuilderIndex];
		if (Builder->Contains(PathDataToFixup.Path))
		{
			PathDescPtr = &Builder->FindChecked(PathDataToFixup.Path);
			break;
		}
	}
	// A handle can be in UpdatedHandles only to request downstream re-evaluation (the Function case in AddSubtreeNoLock).
	// Such a path may belong to another package with no descriptor in this batch, and its own data did not change, so there
	// is nothing to resolve.
	if (!PathDescPtr)
	{
		return;
	}
	const FRegistryBuilder::FPathDesc& PathDesc = *PathDescPtr;

	if (PathDesc.Parent.IsValidHandle())
	{
		PathDataToFixup.Parent = FindPathNoLock(PathDesc.Parent);
		if (PathDataToFixup.Parent.IsNull())
		{
			// An unregistered parent is bad input, since builders declare their ancestors and a package's dependencies register
			// first. The warning reports it, so the path is not added to Roots.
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

	// ClassSuper and TypeAliasTarget share storage in FPathData, so resolve the one relevant to Kind, matching
	// PathDataMatchesDescNoLock. Otherwise an Alias would store no target, so each re-registration would compare as changed
	// and Export would lose the target.
	const FStrongVersePath& SuperOrAliasPath =
		(PathDesc.Kind == EPathKind::Alias) ? PathDesc.TypeAliasTarget : PathDesc.ClassSuper;
	PathDataToFixup.ClassSuper = FindPathNoLock(SuperOrAliasPath);
	if (PathDataToFixup.ClassSuper.IsNull() && SuperOrAliasPath)
	{
		UE_LOGF(LogVersePathRegistry, Warning, "Verse path '%s' has %ls path '%s' that is not registered. Nulling out.",
			*PathDesc.Path.ToString(),
			(PathDesc.Kind == EPathKind::Alias) ? TEXT("TypeAliasTarget") : TEXT("ClassSuper"),
			*SuperOrAliasPath.ToString());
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

	// Scope grants keep every path, registered or not, so a grant to a module that is registered later, or removed and
	// re-added, applies while that module is registered. The cached handle only saves the lookup.
	auto SetScopeAccessPaths = [this, &PathDesc](TArray<FScopeAccessPath>& OutScopes, const TArray<FStrongVersePath>& Paths,
		const TCHAR* ReferenceKind)
	{
		OutScopes.Reset(Paths.Num());
		for (const FStrongVersePath& Path : Paths)
		{
			FScopeAccessPath& Scope = OutScopes.Emplace_GetRef(Path);
			Scope.CachedHandle = FindPathNoLock(Path);
			UE_CLOGF(Scope.CachedHandle.IsNull(), LogVersePathRegistry, Verbose,
				"Verse path '%s' has %ls path '%s' that is not registered yet. The grant applies once it is.",
				*PathDesc.Path.ToString(), ReferenceKind, *Path.ToString());
		}
		OutScopes.Shrink();
	};
	SetScopeAccessPaths(PathDataToFixup.ReadScopeAccessPaths, PathDesc.ReadScopeAccessPaths, TEXT("ReadScopeAccess"));
	SetScopeAccessPaths(PathDataToFixup.WriteScopeAccessPaths, PathDesc.WriteScopeAccessPaths, TEXT("WriteScopeAccess"));
	SetScopeAccessPaths(PathDataToFixup.ConstructorScopeAccessPaths, PathDesc.ConstructorScopeAccessPaths,
		TEXT("ConstructorScopeAccess"));
}

void FVersePathRegistry::AddModuleReferenceNoLock(const UE::Core::FWeakVersePath ModulePath, const FName PackageName)
{
	ModuleToReferencingPackages.FindOrAdd(ModulePath).Add(PackageName);
}

bool FVersePathRegistry::RemoveModuleReferenceNoLock(const UE::Core::FWeakVersePath ModulePath, const FName PackageName)
{
	if (TSet<FName>* ReferencingPackages = ModuleToReferencingPackages.Find(ModulePath))
	{
		ReferencingPackages->Remove(PackageName);
		if (ReferencingPackages->IsEmpty())
		{
			ModuleToReferencingPackages.Remove(ModulePath);
			return false;
		}
		// Other packages still reference this module.
		return true;
	}
	return false;
}

void FVersePathRegistry::RemoveNodeNoLock(const uint32 Index, const UE::Core::FWeakVersePath Path,
	TMap<FPathHandle, UE::Core::FStrongVersePath>& RemovedHandlesToPath)
{
	// Record the path before PathToPathDataIndex drops it, since that may be the last strong reference keeping
	// FWeakVersePaths to this node valid. Capture the generation before FreeHandleNoLock bumps it so the key matches the
	// handle consumers were given.
	const FPathHandle Handle = { Index, Generations[Index] };
	if (!RemovedHandlesToPath.Contains(Handle))
	{
		RemovedHandlesToPath.Add(Handle, UE::Core::FStrongVersePath(Path));
	}

	// Otherwise the freed index lingers in the parent's child set, and a later cull of the parent would remove whatever
	// unrelated path reuses the slot.
	const FPathHandle ParentHandle = PathDatas[Index].Parent;
	if (!ParentHandle.IsNull())
	{
		if (TSet<uint32>* ParentChildren = ParentToChildren.Find(ParentHandle.Index))
		{
			ParentChildren->Remove(Index);
		}
	}

	PathToPathDataIndex.RemoveByHash(GetTypeHashHelper(Path), Path);
	FreeHandleNoLock(Index);
}

static bool IsDescribedByAnyBuilder(TConstArrayView<FRegistryBuilder*> Builders, const UE::Core::FWeakVersePath Path)
{
	for (const FRegistryBuilder* Builder : Builders)
	{
		if (Builder->Contains(Path))
		{
			return true;
		}
	}
	return false;
}

bool FVersePathRegistry::RemoveSubtreeNoLock(const uint32 Parent, const FRegistryBuilder& Builder,
	TConstArrayView<FRegistryBuilder*> Builders, TMap<FPathHandle, UE::Core::FStrongVersePath>& RemovedHandlesToPath)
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

	// Keep any path the new builder still describes, even if its kind changed (e.g. module to class). The add phase
	// reconciles it in place so its handle stays stable, and adjusts the module reference count there. A module absent from
	// the builder is removed only once its last referencing package drops it.
	bool bRemovePath = true;
	if (Builder.Contains(ParentData.Path))
	{
		bRemovePath = false;
	}
	else if (ParentData.Kind == EPathKind::Module && RemoveModuleReferenceNoLock(ParentData.Path, PackageName))
	{
		// Other packages still reference this module, so it keeps its subtree too.
		bRemovePath = false;
	}
	else if (IsDescribedByAnyBuilder(Builders, ParentData.Path))
	{
		// The path moved to another package in this batch. It keeps its handle, and the add phase records the new package's
		// module reference.
		bRemovePath = false;
	}

	if (!bRemovePath)
	{
		return false;
	}

	RemoveNodeNoLock(Parent, ParentPath, RemovedHandlesToPath);

	// Take a copy as we will be mutating ParentToChildren as we recurse
	TSet<uint32> ChildrenToRemove;
	if (!ParentToChildren.RemoveAndCopyValue(Parent, ChildrenToRemove))
	{
		return bRemovePath;
	}

	RemovedHandlesToPath.Reserve(RemovedHandlesToPath.Num() + ChildrenToRemove.Num());
	for (const uint32 Child : ChildrenToRemove)
	{
		// Module children are reference counted and may survive. A non-module child the new builder still contains (e.g.
		// reparented under a surviving ancestor) must keep its handle, so it is culled selectively rather than wholesale.
		if (PathDatas[Child].Kind == EPathKind::Module)
		{
			RemoveSubtreeNoLock(Child, Builder, Builders, RemovedHandlesToPath);
		}
		else
		{
			CullNonModuleSubtreeNoLock(Child, Builder, Builders, RemovedHandlesToPath);
		}
	}

	return bRemovePath;
}

bool FVersePathRegistry::CullNonModuleSubtreeNoLock(const uint32 Index, const FRegistryBuilder& Builder,
	TConstArrayView<FRegistryBuilder*> Builders, TMap<FPathHandle, UE::Core::FStrongVersePath>& RemovedHandlesToPath)
{
	const UE::Core::FWeakVersePath Path = PathDatas[Index].Path;

	// Bail if this index is no longer the registered entry for its path (already removed earlier this Append).
	const uint32* CurrentIndex = PathToPathDataIndex.FindByHash(GetTypeHashHelper(Path), Path);
	if (CurrentIndex == nullptr || *CurrentIndex != Index)
	{
		return false;
	}

	// Modules are only removed through RemoveSubtreeNoLock, because freeing one here would bypass its
	// ModuleToReferencingPackages count.
	checkf(PathDatas[Index].Kind != EPathKind::Module,
		TEXT("VersePathRegistry: a module was reached while culling a non-module subtree -- module reference counting would be bypassed"));

	// Children are culled even if this path survives. The compiler does not nest modules under non-modules, but the registry
	// accepts arbitrary parent/kind, so a module child still goes through the reference-counted removal.
	if (const TSet<uint32>* Children = ParentToChildren.Find(Index))
	{
		// Copied because each removed child detaches itself from ParentToChildren[Index].
		TSet<uint32> ChildrenCopy = *Children;
		for (const uint32 Child : ChildrenCopy)
		{
			if (PathDatas[Child].Kind == EPathKind::Module)
			{
				RemoveSubtreeNoLock(Child, Builder, Builders, RemovedHandlesToPath);
			}
			else
			{
				CullNonModuleSubtreeNoLock(Child, Builder, Builders, RemovedHandlesToPath);
			}
		}
	}

	// Paths still described in this batch keep their handle, including one that moved to another package.
	// AddBuilderPathsNoLock reconciles their own data.
	if (IsDescribedByAnyBuilder(Builders, Path))
	{
		return false;
	}

	const FPathHandle ParentHandle = PathDatas[Index].Parent;
	RemoveNodeNoLock(Index, Path, RemovedHandlesToPath);
	Roots.Remove(Index);
	if (!ParentHandle.IsNull())
	{
		if (TSet<uint32>* ParentChildren = ParentToChildren.Find(ParentHandle.Index))
		{
			ParentChildren->Remove(Index);
		}
	}
	ParentToChildren.Remove(Index);
	return true;
}

bool FVersePathRegistry::PathDataMatchesDescNoLock(const FPathData& Existing, const FRegistryBuilder::FPathDesc& Desc,
	TConstArrayView<FRegistryBuilder*> Builders) const
{
	if (Existing.Kind != Desc.Kind
		|| Existing.ReadAccess != Desc.ReadAccess
		|| Existing.WriteAccess != Desc.WriteAccess
		|| Existing.ConstructorAccess != Desc.ConstructorAccess
		|| (Existing.Flags & ~EFlags::EpicInternalScope) != (Desc.Flags & ~EFlags::EpicInternalScope))
	{
		return false;
	}

	// A reference to a path culled this mutation is stale. If the culled slot was reused, resolving the handle by index
	// would yield the new occupant's path, so a reference changed to that path would look unchanged and keep the stale
	// handle. IsValidHandleNoLock rejects it by generation, so it compares as the invalid path and the descriptor is
	// re-resolved.
	auto HandlePath = [this](const FPathHandle Handle) -> UE::Core::FWeakVersePath
	{
		return IsValidHandleNoLock(Handle) ? PathDatas[Handle.Index].Path : UE::Core::InvalidVersePathHandle;
	};

	// Map a descriptor reference to what FixupAddedPathInternalReferencesNoLock will store, which is the path if it will be
	// registered after the add phase and otherwise the invalid path (the fixup nulls or drops unregistered references). Comparing raw
	// descriptor paths would make every identical re-registration naming an unregistered path mismatch, causing spurious
	// updates and an O(live) label rebuild. Culls have already run, so "registered after the add phase" means registered now
	// or described by some builder in this batch, including later builders whose paths are not registered yet.
	auto ResolvedDescPath = [this, Builders](const UE::Core::FWeakVersePath DescPath) -> UE::Core::FWeakVersePath
	{
		if (DescPath == UE::Core::InvalidVersePathHandle || !FindPathNoLock(DescPath).IsNull())
		{
			return DescPath;
		}
		for (const FRegistryBuilder* Builder : Builders)
		{
			if (Builder->Contains(DescPath))
			{
				return DescPath;
			}
		}
		return UE::Core::InvalidVersePathHandle;
	};

	// HandlePath maps a non-null handle that no longer resolves to the invalid path, which equals a descriptor reference that
	// is absent or will not be registered. Such a single reference must never match, so the fixup re-resolves it:
	//   - A parent still holding the transient {0,1} sentinel (set by an earlier builder in this batch, not yet fixed up) would
	//     never be replaced if a later builder describes the path as a root, tripping the RebuildIntervalLabelsNoLock assert.
	//   - A super or alias target culled this mutation, e.g. a recompile that drops a class's super and deletes the super in
	//     the same package, would stay referenced by the path.
	// Reference lists need no such check, as a stale entry already fails ListMatches below.
	auto IsStale = [this](const FPathHandle Handle) { return !Handle.IsNull() && !IsValidHandleNoLock(Handle); };
	if (IsStale(Existing.Parent) || IsStale(Existing.ClassSuper))
	{
		return false;
	}

	if (HandlePath(Existing.Parent) != ResolvedDescPath(Desc.Parent.ToWeak()))
	{
		return false;
	}

	// ClassSuper and TypeAliasTarget share storage in FPathData. Compare the one relevant to Kind.
	const UE::Core::FWeakVersePath ExistingSuperOrAlias = HandlePath(Existing.ClassSuper);
	const UE::Core::FWeakVersePath DescSuperOrAlias = (Desc.Kind == EPathKind::Class)
		? Desc.ClassSuper.ToWeak() : (Desc.Kind == EPathKind::Alias)
			? Desc.TypeAliasTarget.ToWeak() : UE::Core::InvalidVersePathHandle;
	if (ExistingSuperOrAlias != ResolvedDescPath(DescSuperOrAlias))
	{
		return false;
	}

	// Order-independent multiset compare, so an existing [A, A] does not match a descriptor [A, B] and skip installing B.
	// Descriptor entries that will not resolve are excluded, since the fixup dropped them from the stored list.
	auto ListMatches = [&HandlePath, &ResolvedDescPath](const TArray<FPathHandle>& Handles, const TArray<UE::Core::FStrongVersePath>& Paths) -> bool
	{
		if (Paths.IsEmpty())
		{
			return Handles.IsEmpty();
		}
		TMap<UE::Core::FWeakVersePath, int32, TInlineSetAllocator<16>> RemainingCounts;
		int32 NumResolvable = 0;
		for (const UE::Core::FStrongVersePath& Path : Paths)
		{
			const UE::Core::FWeakVersePath Resolved = ResolvedDescPath(Path.ToWeak());
			if (Resolved != UE::Core::InvalidVersePathHandle)
			{
				++RemainingCounts.FindOrAdd(Resolved, 0);
				++NumResolvable;
			}
		}
		if (Handles.Num() != NumResolvable)
		{
			return false;
		}
		for (const FPathHandle Handle : Handles)
		{
			// A stale handle resolves to the invalid path, which is never a key, so it reports a mismatch.
			int32* Count = RemainingCounts.Find(HandlePath(Handle));
			if (!Count || *Count == 0)
			{
				return false;
			}
			--*Count;
		}
		return true;
	};

	// Scope grants are stored by path, unresolved ones included, so they compare with the descriptor as given. Order-independent
	// multiset compare, as for ListMatches.
	auto ScopesMatch = [](const TArray<FScopeAccessPath>& Scopes, const TArray<UE::Core::FStrongVersePath>& Paths) -> bool
	{
		if (Scopes.Num() != Paths.Num())
		{
			return false;
		}
		if (Paths.IsEmpty())
		{
			return true;
		}
		TMap<UE::Core::FWeakVersePath, int32, TInlineSetAllocator<16>> RemainingCounts;
		for (const UE::Core::FStrongVersePath& Path : Paths)
		{
			++RemainingCounts.FindOrAdd(Path.ToWeak(), 0);
		}
		for (const FScopeAccessPath& Scope : Scopes)
		{
			int32* Count = RemainingCounts.Find(Scope.Path.ToWeak());
			if (!Count || *Count == 0)
			{
				return false;
			}
			--*Count;
		}
		return true;
	};

	return ListMatches(Existing.Interfaces, Desc.Interfaces)
		&& ScopesMatch(Existing.ReadScopeAccessPaths, Desc.ReadScopeAccessPaths)
		&& ScopesMatch(Existing.WriteScopeAccessPaths, Desc.WriteScopeAccessPaths)
		&& ScopesMatch(Existing.ConstructorScopeAccessPaths, Desc.ConstructorScopeAccessPaths);
}

bool FVersePathRegistry::ComputeEpicInternalScopeNoLock(const uint32 Index) const
{
	// True if this path or any ancestor is a declared Epic-internal capable root. Deriving it from the settled parent chain,
	// rather than per descriptor during reconcile, keeps it correct for descendants in other packages that the per-builder
	// reconcile never revisits.

	// Capable-root membership is append-only, so an empty set means no path can be Epic-internal and the walk is skipped.
	if (EpicInternalCapableRoots.IsEmpty())
	{
		return false;
	}

	// Depth cap against a parent cycle, see GetModuleRawNoLock. A reparent can form a cycle from individually valid
	// descriptors.
	int32 StepsRemaining = PathDatas.Num();
	for (FPathHandle Cur = { Index, Generations[Index] }; IsValidHandleNoLock(Cur); Cur = PathDatas[Cur.Index].Parent)
	{
		if (EpicInternalCapableRoots.Contains(UE::Core::FStrongVersePath(PathDatas[Cur.Index].Path)))
		{
			return true;
		}
		if (--StepsRemaining < 0)
		{
			checkf(false, TEXT("VersePathRegistry: parent cycle detected computing EpicInternalScope -- input corruption"));
			return false;
		}
	}
	return false;
}

bool FVersePathRegistry::ApplyEpicInternalScopeNoLock(const uint32 Index)
{
	const bool bOld = EnumHasAnyFlags(PathDatas[Index].Flags, EFlags::EpicInternalScope);
	const bool bNew = ComputeEpicInternalScopeNoLock(Index);
	if (bNew == bOld)
	{
		return false;
	}
	if (bNew)
	{
		PathDatas[Index].Flags |= EFlags::EpicInternalScope;
	}
	else
	{
		PathDatas[Index].Flags &= ~EFlags::EpicInternalScope;
	}
	return true;
}

void FVersePathRegistry::BakeEpicInternalScopeNoLock(TArray<FPathHandle>* OutFlipped)
{
	// O(live * depth). A flip has no own-data change, so the path is not otherwise reported as updated. Collect the flips so
	// the caller can report them to downstream consumers (e.g. TEDS access tags).
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		if (ApplyEpicInternalScopeNoLock(Pair.Value) && OutFlipped)
		{
			OutFlipped->Add(FPathHandle{ Pair.Value, Generations[Pair.Value] });
		}
	}
}

void FVersePathRegistry::AssignOwnFieldsNoLock(FPathData& Dest, const FRegistryBuilder::FPathDesc& Src)
{
	Dest.Kind = Src.Kind;
	Dest.ReadAccess = Src.ReadAccess;
	Dest.WriteAccess = Src.WriteAccess;
	Dest.ConstructorAccess = Src.ConstructorAccess;
	// EpicInternalScope is derived from the parent chain by the bake, not carried per descriptor.
	Dest.Flags = Src.Flags & ~EFlags::EpicInternalScope;
}

uint32 FVersePathRegistry::AddSubtreeNoLock(const FRegistryBuilder& Builder, const FSetElementId BuilderParentId,
	TConstArrayView<FRegistryBuilder*> Builders, TArray<FPathHandle>& AddedHandles, TArray<FPathHandle>& UpdatedHandles)
{
	const FRegistryBuilder::FPathDesc& SrcParentData = Builder.PathDescs.Get(BuilderParentId);

	FPathHandle DestParentHandle;
	const bool bNewPath = (PathToPathDataIndex.Find(SrcParentData.Path) == nullptr);
	if (!bNewPath)
	{
		const uint32 ExistingIndex = PathToPathDataIndex.FindChecked(SrcParentData.Path);
		DestParentHandle = { ExistingIndex, Generations[ExistingIndex] };
	}
	else
	{
		DestParentHandle = AllocateHandleNoLock();
		AddedHandles.Add(DestParentHandle);
	}
	const uint32 DestParentIndex = DestParentHandle.Index;

	// Modules are shared across packages, so they are reference counted per package.
	const EPathKind OldKind = bNewPath ? EPathKind::Unknown : PathDatas[DestParentIndex].Kind;
	if (SrcParentData.Kind == EPathKind::Module)
	{
		AddModuleReferenceNoLock(SrcParentData.Path, Builder.GetPackageName());
	}
	else if (!bNewPath && OldKind == EPathKind::Module)
	{
		// If another package still references this path as a module, its Kind is overwritten below anyway. Verse disallows
		// a path being a module in one package and a non-module in another, so this conflict is not expected.
		RemoveModuleReferenceNoLock(SrcParentData.Path, Builder.GetPackageName());
	}

	if (bNewPath)
	{
		// We can't assign all fields since we don't know the path handle for all paths yet
		// but we can fill in all non-pathhandle fields and fixup the rest later
		FPathData& DestParentData = PathDatas[DestParentIndex];
		DestParentData.Path = SrcParentData.Path;
		AssignOwnFieldsNoLock(DestParentData, SrcParentData);

		// We don't know the parent handle yet but we don't want to signal this is a root path either
		// if the current Parent is Null, so set Parent to an invalid handle (0 index but > 0 generation).
		// In append we will determine if the parent is Null or not to determine if this is a root.
		DestParentData.Parent = !SrcParentData.Parent ? FPathHandle::Null : FPathHandle{0, 1};

		PathToPathDataIndex.Add(SrcParentData.Path, DestParentIndex);
	}
	else
	{
		// Keep the existing handle stable and only overwrite and report its data when something changed. This entry is still
		// the previous registration's settled data, which PathDataMatchesDescNoLock requires.
		FPathData& DestParentData = PathDatas[DestParentIndex];
		if (!PathDataMatchesDescNoLock(DestParentData, SrcParentData, Builders))
		{
			const bool bWasRoot = DestParentData.Parent.IsNull();

			// FixupAddedPathInternalReferencesNoLock re-attaches to the (possibly new) parent once its handle is resolved.
			if (!bWasRoot)
			{
				if (TSet<uint32>* OldParentChildren = ParentToChildren.Find(DestParentData.Parent.Index))
				{
					OldParentChildren->Remove(DestParentIndex);
				}
			}

			// Reference fields are resolved later by the fixup pass.
			AssignOwnFieldsNoLock(DestParentData, SrcParentData);
			// A root (no parent) won't be touched by the fixup pass, so clear the parent handle explicitly here.
			if (!SrcParentData.Parent)
			{
				DestParentData.Parent = FPathHandle::Null;
			}
			else if (bWasRoot)
			{
				// The path gained a parent. Hold the non-null sentinel until the fixup resolves it, so AddBuilderPathsNoLock's
				// pre-fixup Parent.IsNull() check does not re-add it to Roots. The bake does not rebuild Roots, so Dump would
				// otherwise list the path twice.
				Roots.Remove(DestParentIndex);
				DestParentData.Parent = FPathHandle{ 0, 1 };
			}

			UpdatedHandles.Add(DestParentHandle);

			// TEDS skips children of a Function parent, so when this path stops being a Function its existing children can
			// become eligible for a row even though their own data is unchanged, so report them as updated. The reverse
			// direction would need a row removal that TEDS does not perform.
			if (OldKind == EPathKind::Function && SrcParentData.Kind != EPathKind::Function)
			{
				if (const TSet<uint32>* ExistingChildren = ParentToChildren.Find(DestParentIndex))
				{
					for (const uint32 ChildIndex : *ExistingChildren)
					{
						UpdatedHandles.Add(FPathHandle{ ChildIndex, Generations[ChildIndex] });
					}
				}
			}
		}
		// EpicInternalScope needs no handling here because the bake re-derives it for every affected path, including
		// descendants this per-builder reconcile never revisits.
	}

	const TSet<FSetElementId, FRegistryBuilder::FSetElementIdFuncs>* ChildrenToAdd = Builder.ParentToChildren.Find(BuilderParentId);
	if (ChildrenToAdd)
	{
		TSet<uint32> DestChildren;
		DestChildren.Reserve(ChildrenToAdd->Num());
		AddedHandles.Reserve(AddedHandles.Num() + ChildrenToAdd->Num());

		for (const FSetElementId SrcChildId : *ChildrenToAdd)
		{
			const uint32 DestChildIndex = AddSubtreeNoLock(Builder, SrcChildId, Builders, AddedHandles, UpdatedHandles);
			// Set the parent now rather than leaving the {0,1} sentinel for the fixup (which would resolve the same handle).
			// Otherwise Parent (index 0) disagrees with the ParentToChildren edge added below, and a later builder in this batch
			// that reparents the child would detach from index 0, leaving a stale edge that a cull could follow onto whatever
			// path reuses the slot.
			PathDatas[DestChildIndex].Parent = DestParentHandle;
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

void FVersePathRegistry::CullBuilderPathsNoLock(FRegistryBuilder& Builder, TConstArrayView<FRegistryBuilder*> Builders,
	TMap<FPathHandle, UE::Core::FStrongVersePath>& RemovedHandlesToPath)
{
	// Only paths this package contributed last time can be culled. Paths still in the new builder keep their handle and are
	// reconciled by AddBuilderPathsNoLock. The previous registration's roots are the entry points into those paths.
	if (Builder.GetPackageName().IsNone())
	{
		return;
	}

	TSet<uint32>* PackageRoots = PackageToRoots.Find(Builder.GetPackageName());
	if (!PackageRoots)
	{
		return; // Package was never registered before, nothing to cull.
	}

	// Copied because the removal helpers mutate registry state.
	const TSet<uint32> PackageRootsCopy = *PackageRoots;
	for (const uint32 RootIndex : PackageRootsCopy)
	{
		const FPathData& Data = PathDatas[RootIndex];
		const UE::Core::FWeakVersePath RootPath = Data.Path;

		// Skip entries that are no longer the live registration for their path (already removed this Append).
		const uint32* CurrentIndex = PathToPathDataIndex.FindByHash(GetTypeHashHelper(RootPath), RootPath);
		if (CurrentIndex == nullptr || *CurrentIndex != RootIndex)
		{
			continue;
		}

		if (Data.Kind == EPathKind::Module)
		{
			// A module the new builder still contains stays in place (its children are tracked as their own package roots).
			// An absent one goes through reference counting, so another package can keep it alive.
			if (!Builder.Contains(RootPath))
			{
				const uint32 ParentIndex = Data.Parent.Index;
				if (RemoveSubtreeNoLock(RootIndex, Builder, Builders, RemovedHandlesToPath))
				{
					Roots.Remove(RootIndex);
					// We aren't guaranteed to have removed the root's parent, so detach ourselves from it.
					if (TSet<uint32>* Children = ParentToChildren.Find(ParentIndex))
					{
						Children->Remove(RootIndex);
					}
				}
			}
		}
		else
		{
			// A non-module subtree is owned entirely by this package, so it is safe to recurse through it.
			CullNonModuleSubtreeNoLock(RootIndex, Builder, Builders, RemovedHandlesToPath);
		}
	}
}

void FVersePathRegistry::AddBuilderPathsNoLock(FRegistryBuilder& Builder, TConstArrayView<FRegistryBuilder*> Builders,
	TArray<FPathHandle>& AddedHandles, TArray<FPathHandle>& UpdatedHandles)
{
	for (const FSetElementId BuilderRootId : Builder.Roots)
	{
		const uint32 NewRootIndex = AddSubtreeNoLock(Builder, BuilderRootId, Builders, AddedHandles, UpdatedHandles);

		// If a "root" was added in the builder, it might actually be appending to an existing subtree in
		// the global registry instead so only add it to the Roots list if it has no parent. A path whose declared parent
		// was never registered also has a null parent once its package re-registers unchanged, but it is not a root.
		if (PathDatas[NewRootIndex].Parent.IsNull() && !Builder.PathDescs.Get(BuilderRootId).Parent)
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
	UnregisterPackagesInternal(MakeArrayView(&PackageName, 1), /*bFlushPending*/ false, OutEvents);
}

void FVersePathRegistry::UnregisterPackagePaths(TConstArrayView<FName> PackageNames, FRegistryEvents* OutEvents)
{
	UnregisterPackagesInternal(PackageNames, /*bFlushPending*/ false, OutEvents);
}

void FVersePathRegistry::QueueUnregisterPackagePaths(const FName PackageName)
{
	if (PackageName.IsNone())
	{
		return;
	}
	TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);
	PendingUnregisterPackages.Add(PackageName);
}

void FVersePathRegistry::FlushPendingUnregisters(FRegistryEvents* OutEvents)
{
	UnregisterPackagesInternal({}, /*bFlushPending*/ true, OutEvents);
}

void FVersePathRegistry::UnregisterPackagesInternal(TConstArrayView<FName> PackageNames, const bool bFlushPending, FRegistryEvents* OutEvents)
{
	FRegistryEvents LocalEvents;
	FRegistryEvents* Events = OutEvents ? OutEvents : &LocalEvents;

	TMap<FPathHandle, UE::Core::FStrongVersePath> RemovedHandlesToPath;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVersePathRegistry::UnregisterPackagePaths);
		TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);

		// The packages are chosen under the same lock that removes them, so a registration on the loading thread cannot
		// land in between and be unregistered with them.
		TArray<FName> PackageNamesToRemove(PackageNames);
		for (const FName Name : PackageNames)
		{
			PendingUnregisterPackages.Remove(Name);
		}
		if (bFlushPending)
		{
			PackageNamesToRemove.Append(PendingUnregisterPackages.Array());
			PendingUnregisterPackages.Reset();
		}

		bool bAnyRegistered = false;
		for (const FName Name : PackageNamesToRemove)
		{
			TSet<uint32> PackageRoots;
			if (Name.IsNone() || !PackageToRoots.RemoveAndCopyValue(Name, PackageRoots))
			{
				continue; // Package was never registered.
			}
			bAnyRegistered = true;

			// An empty builder with package name drives module reference removal
			FRegistryBuilder RemovalBuilder(Name);
			FRegistryBuilder* RemovalBuilderPtr = &RemovalBuilder;
			const TConstArrayView<FRegistryBuilder*> RemovalBatch = MakeArrayView(&RemovalBuilderPtr, 1);

			for (const uint32 RootIndex : PackageRoots)
			{
				const uint32 ParentIndex = PathDatas[RootIndex].Parent.Index;
				if (RemoveSubtreeNoLock(RootIndex, RemovalBuilder, RemovalBatch, RemovedHandlesToPath))
				{
					Roots.Remove(RootIndex);

					// We are not guaranteed to have removed the root's parent, so detach ourselves from it
					if (TSet<uint32>* Children = ParentToChildren.Find(ParentIndex))
					{
						Children->Remove(RootIndex);
					}
				}
			}
		}

		if (!bAnyRegistered)
		{
			return;
		}

		ReportReferencesToCulledNoLock(RemovedHandlesToPath);

		// Each package leaves with every path that depends on it, so the remaining paths keep their baked values and interval
		// labels.
		ShrinkNoLock();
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

void FVersePathRegistry::ReportReferencesToCulledNoLock(const TMap<FPathHandle, UE::Core::FStrongVersePath>& CulledHandles) const
{
	// The access path dereferences by raw index, so a reference to a freed slot would alias whatever reuses it.
	if (CulledHandles.IsEmpty() || !CVarVersePathRegistryReportStaleReferences.GetValueOnAnyThread())
	{
		return;
	}
	auto ReportIfCulled = [&CulledHandles](const FPathData& Data, const FPathHandle Handle, const TCHAR* ReferenceKind)
	{
		if (const UE::Core::FStrongVersePath* CulledPath = CulledHandles.Find(Handle))
		{
			UE_LOGF(LogVersePathRegistry, Warning, "Verse path '%s' has %ls path '%s' that was removed.",
				*Data.Path.ToString(), ReferenceKind, *CulledPath->ToString());
		}
	};
	auto ReportListIfCulled = [&ReportIfCulled](const FPathData& Data, const TArray<FPathHandle>& List, const TCHAR* ReferenceKind)
	{
		for (const FPathHandle Handle : List)
		{
			ReportIfCulled(Data, Handle, ReferenceKind);
		}
	};
	for (const TPair<UE::Core::FStrongVersePath, uint32>& Pair : PathToPathDataIndex)
	{
		const FPathData& Data = PathDatas[Pair.Value];
		ReportIfCulled(Data, Data.Parent, TEXT("Parent"));
		ReportIfCulled(Data, Data.ClassSuper, (Data.Kind == EPathKind::Alias) ? TEXT("TypeAliasTarget") : TEXT("ClassSuper"));
		ReportListIfCulled(Data, Data.Interfaces, TEXT("Interface"));
	}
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
	TArray<FPathHandle> UpdatedHandles;
	TMap<FPathHandle, UE::Core::FStrongVersePath> RemovedHandlesToPath;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FVersePathRegistry::Append);
		TUniqueLock<FTransactionallySafeSharedMutex> _(Lock);

		// NumNewPaths is only a reserve hint.
		int32 NumNewPaths = 0;
		for (FRegistryBuilder* Builder : Builders)
		{
			Builder->BuildHierarchy();
			for (const FRegistryBuilder::FPathDesc& PathDesc : Builder->PathDescs)
			{
				if (PathToPathDataIndex.Find(PathDesc.Path) == nullptr)
				{
					++NumNewPaths;
				}
			}
		}

		// A package registered again before its queued unregister is flushed is reconciled in place instead.
		for (const FRegistryBuilder* Builder : Builders)
		{
			PendingUnregisterPackages.Remove(Builder->GetPackageName());
		}

		// Declared before the bake so the added paths get the flag. A new root can already have paths from another package under
		// it, such as a project's assets package loaded before its code package, so it's re-baked below.
		TArray<UE::Core::FStrongVersePath, TInlineAllocator<4>> NewCapableRoots;
		for (const FRegistryBuilder* Builder : Builders)
		{
			for (const UE::Core::FStrongVersePath& Root : Builder->EpicInternalCapableRoots)
			{
				bool bAlreadyDeclared = false;
				EpicInternalCapableRoots.Add(Root, &bAlreadyDeclared);
				if (!bAlreadyDeclared)
				{
					NewCapableRoots.Add(Root);
				}
			}
		}

		// Cull before adding, so paths that survive keep their handle and are reconciled in place below.
		for (FRegistryBuilder* Builder : Builders)
		{
			CullBuilderPathsNoLock(*Builder, Builders, RemovedHandlesToPath);
		}

		PathToPathDataIndex.Reserve(PathToPathDataIndex.Num() + NumNewPaths);
		PathDatas.Reserve(PathDatas.Num() + NumNewPaths);
		Generations.Reserve(Generations.Num() + NumNewPaths);
		for (FRegistryBuilder* Builder : Builders)
		{
			if (Builder->Num())
			{
				AddBuilderPathsNoLock(*Builder, Builders, AddedHandles, UpdatedHandles);
			}
			else if (!Builder->GetPackageName().IsNone())
			{
				// AddBuilderPathsNoLock, which rebuilds PackageToRoots, is skipped for an empty builder. Drop the stale root set so
				// a later package reusing one of the freed slots is not culled as ours.
				PackageToRoots.Remove(Builder->GetPackageName());
			}
		}

		// References can only be resolved to handles once every builder path is registered.
		for (FPathHandle AddedHandle : AddedHandles)
		{
			FixupAddedPathInternalReferencesNoLock(Builders, AddedHandle);
		}
		for (FPathHandle UpdatedHandle : UpdatedHandles)
		{
			FixupAddedPathInternalReferencesNoLock(Builders, UpdatedHandle);
		}

		ReportReferencesToCulledNoLock(RemovedHandlesToPath);

		ShrinkNoLock();

		// A cull removes whole subtrees, so every remaining path keeps its ancestors and only the added and updated subtrees
		// need a re-bake, plus the subtree under each new capable root, whose paths may be unchanged.
		TArray<FPathHandle> EpicInternalFlipped;
		if (!NewCapableRoots.IsEmpty())
		{
			TArray<FPathHandle> NewCapableRootHandles;
			NewCapableRootHandles.Reserve(NewCapableRoots.Num() + UpdatedHandles.Num());
			for (const UE::Core::FStrongVersePath& Root : NewCapableRoots)
			{
				if (const uint32* RootIndex = PathToPathDataIndex.Find(Root))
				{
					NewCapableRootHandles.Add(FPathHandle{ *RootIndex, Generations[*RootIndex] });
				}
			}
			NewCapableRootHandles.Append(UpdatedHandles);
			BakeDerivedDataForAffectedNoLock(AddedHandles, NewCapableRootHandles, &EpicInternalFlipped);			
		}
		else
		{
			BakeDerivedDataForAffectedNoLock(AddedHandles, UpdatedHandles, &EpicInternalFlipped);
		}

		// A descendant whose inherited EpicInternalScope flipped has no own-data change, so report it as updated for consumers
		// (e.g. TEDS) to refresh the access tag. Added paths already carry the final flag, and skipping them keeps the event
		// small on initial registration. The index set avoids AddUnique, which would be quadratic under the exclusive lock.
		if (!EpicInternalFlipped.IsEmpty())
		{
			TSet<uint32> ReportedIndices;
			ReportedIndices.Reserve(AddedHandles.Num() + UpdatedHandles.Num() + EpicInternalFlipped.Num());
			for (const FPathHandle Handle : AddedHandles)
			{
				ReportedIndices.Add(Handle.Index);
			}
			for (const FPathHandle Handle : UpdatedHandles)
			{
				ReportedIndices.Add(Handle.Index);
			}
			for (const FPathHandle Flipped : EpicInternalFlipped)
			{
				bool bAlreadyReported = false;
				ReportedIndices.Add(Flipped.Index, &bAlreadyReported);
				if (!bAlreadyReported)
				{
					UpdatedHandles.Add(Flipped);
				}
			}
		}

#if WITH_EDITOR
		// The OnRegistryUpdated broadcast below holds a shared lock, and a listener may issue an access query. With dirty
		// labels, CanAccessLazy would take an exclusive lock on this same thread to rebuild them and deadlock, so rebuild
		// them now under the unique lock. Runtime has no broadcast, so it keeps the O(delta) incremental path.
		if (!bIntervalLabelsValid)
		{
			RebuildIntervalLabelsNoLock();
		}
#endif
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
		Visitor(FPathHandle{ Index, Generations[Index] }, PathDatas[Index]);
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
		TArray<UE::Core::FStrongVersePath> Translate(const TArrayView<const FScopeAccessPath> In) const
		{
			TArray<UE::Core::FStrongVersePath> Out;
			Out.Reserve(In.Num());
			for (const FScopeAccessPath& Scope : In)
			{
				Out.Add(Scope.Path);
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
				for (const FScopeAccessPath& Scope : PathData.ReadScopeAccessPaths)
				{
					Builder.Appendf("%s, ", *Scope.Path.ToString());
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
					for (const FScopeAccessPath& Scope : PathData.WriteScopeAccessPaths)
					{
						Builder.Appendf("%s, ", *Scope.Path.ToString());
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
					for (const FScopeAccessPath& Scope : PathData.ConstructorScopeAccessPaths)
					{
						Builder.Appendf("%s, ", *Scope.Path.ToString());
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
	Generations.Empty();
	PathToPathDataIndex.Empty();
	FreeList.Empty();
	Roots.Empty();
	ParentToChildren.Empty();
	ModuleToReferencingPackages.Empty();
	PackageToRoots.Empty();
	PendingUnregisterPackages.Empty();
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

void FRegistryBuilder::DeclareEpicInternalCapableRoot(UE::Core::FStrongVersePath RootPath)
{
	if (RootPath)
	{
		EpicInternalCapableRoots.AddUnique(MoveTemp(RootPath));
	}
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
				if (!OrderedDescs[Index]->IsStrippable())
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
		TArray<int32> SerializedCapableRoots;
		SerializedCapableRoots.Reserve(EpicInternalCapableRoots.Num());
		for (const UE::Core::FStrongVersePath& Root : EpicInternalCapableRoots)
		{
			SerializedCapableRoots.Add(PathBlobBuilder.Add(Root));
		}
		PathBlob = PathBlobBuilder.Build();

		Ar << PresentIndices;
		Ar << PathBlob;
		Ar << SerializedPathDescs;
		Ar << SerializedCapableRoots;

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

	// Archives older than EpicInternalCapableRoots declare no roots, as before
	TArray<int32> SerializedCapableRoots;
	if (Ar.CustomVer(FVersePathRegistrySerializationVersion::GUID) >= FVersePathRegistrySerializationVersion::EpicInternalCapableRoots)
	{
		Ar << SerializedCapableRoots;
	}

	// The blob is the on-disk dependency table whose indices are only used to rebuild descriptor cross-references.
	const TArray<UE::Core::FStrongVersePath> BlobPaths = PathBlob.Commit();

	EpicInternalCapableRoots.Reset(SerializedCapableRoots.Num());
	for (const int32 RootIndex : SerializedCapableRoots)
	{
		if (ensure(BlobPaths.IsValidIndex(RootIndex)))
		{
			EpicInternalCapableRoots.AddUnique(BlobPaths[RootIndex]);
		}
	}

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

void UVersePathRegistryEditorOnlyData::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

#if WITH_EDITOR
	// Ensures the payload is not presented in the Content Browser
	Context.AddTag(FAssetRegistryTag(::Verse::InternalCodegenAssetRegistryTagName, TEXT("True"), FAssetRegistryTag::TT_Hidden));
#endif
}

#if WITH_EDITORONLY_DATA
void UVersePathRegistryEditorOnlyData::InitFromBuilder(const FRegistryBuilder& SourceBuilder)
{
	StrippedDataDescs.Reset();
	StrippedDataPaths.Reset();
	for (const FRegistryBuilder::FPathDesc* Desc : SourceBuilder.GetPathDescsInRegistrationOrder())
	{
		if (Desc->IsStrippable())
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

#if WITH_EDITORONLY_DATA
	// Cooks filter the payload's editor-only reference to this sidecar, so restore it for the payload's registration.
	GetOuterUVersePathRegistryPayload()->EditorOnlyData = this;
#endif
}

void UVersePathRegistryPayload::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	if (Ar.IsSaving())
	{
		// Any cook strips Kind::Data paths not flagged EFlags::Preserve from the runtime payload so their resident FWeakVersePaths
		// and path strings are dropped and a cooked editor recovers them from the editor-optional sidecar. In-editor saves,
		// duplication, and transactions are not cooking, so they keep the full registry inline (there is no sidecar to recover
		// from). Published indices are
		// unchanged either way. The payload is never itself an optional object, so !IsSavingOptionalObject() is defensive.
		// For builtins, the payload is never stripped so it has no sidecar to wait for and registers while it serializes before
		// any payload that depends on it.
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
		// within its serialize, so this payload's references to builtin paths resolve whether it registers below or from the
		// external read callback. The explicit Preload only matters on the FLinkerLoad path.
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
		// A cooked editor may also load the sidecar from this package's optional (.o) segment. This runtime export cannot
		// declare a dependency on an optional one, and the sidecar may not even exist yet: with multithreaded loading off,
		// the zen loader creates and serializes the runtime segment before creating the optional one. The loader runs
		// external read callbacks only once every export of both segments has serialized, and before this package or any
		// package importing it can PostLoad, so register from there with whichever sidecar has loaded.
		// The builtins payload has no sidecar and must register before the payloads that depend on it. Their serialize, not
		// their external read callbacks, waits for its serialize, so it registers here.
		if (!IsBuiltinsPayload())
		{
			FExternalReadCallback RegisterOnceExportsSerialized = [WeakThis = TWeakObjectPtr<UVersePathRegistryPayload>(this)](double /*RemainingTime*/)
			{
				if (UVersePathRegistryPayload* Payload = WeakThis.Get())
				{
					Payload->RegisterLoadedPackagePaths();
				}
				return true;
			};
			if (Ar.AttachExternalReadDependency(RegisterOnceExportsSerialized))
			{
				return;
			}
		}
#endif
		RegisterLoadedPackagePaths();
	}
}

void UVersePathRegistryPayload::RegisterLoadedPackagePaths()
{
	// Registration happens before any PostLoad, as Verse code can execute during PostLoad and may rely on the registry for access checks.
	// Append the editoronly data to the builder before registration as we must register a single complete builder to the registry per payload.
#if WITH_EDITORONLY_DATA
	if (EditorOnlyData)
	{
		EditorOnlyData->AppendDataDescsTo(Builder);
	}
#endif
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

void UVersePathRegistryPayload::PreSave(FObjectPreSaveContext ObjectSaveContext)
{
	Super::PreSave(ObjectSaveContext);
#if WITH_EDITORONLY_DATA
	// Only a cook that writes optional packages (-editoroptional) produces the .o segment a cooked editor loads next to
	// the stripped runtime payload. Plain editor saves keep the full builder inline and need no sidecar. The builtins payload
	// is never stripped, so it needs no sidecar either.
	if (ObjectSaveContext.IsCooking() && (ObjectSaveContext.GetSaveFlags() & SAVE_Optional) && !IsBuiltinsPayload())
	{
		if (!EditorOnlyData)
		{
			// RF_Public makes the sidecar a harvest root of the cook. Nothing in the runtime package references it, as the
			// cook filters the editor-only EditorOnlyData reference. A stable name lets it round-trip as a package sub-object.
			const EObjectFlags SidecarFlags = GetMaskedFlags(RF_PropagateToSubObjects) | RF_Public;
			EditorOnlyData = NewObject<UVersePathRegistryEditorOnlyData>(this, TEXT("EditorOnlyData"), SidecarFlags);
		}
		// Always re-snapshot the stripped data from the current builder. SetBuilder can change the paths after the sidecar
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
}

void UVersePathRegistryPayload::BeginDestroy()
{
	// Remove any registered paths that came from the loaded payload now that we are being GC'd. The builtin paths stay, as a
	// package loaded later can refer to them and loading the builtins again would register the same paths.
	// The exit purge destroys every payload but only unregisters the RF_WasLoaded ones, and saving a package also sets that
	// flag. A cook would then unregister the packages it saved while the compiled packages it did not save still refer to
	// them. Everything is torn down at exit anyway, so the paths stay registered.
	if (HasAnyFlags(RF_WasLoaded) && !IsBuiltinsPayload() && !GExitPurge)
	{
		FVersePathRegistry::Get().QueueUnregisterPackagePaths(Builder.GetPackageName());
	}
	Super::BeginDestroy();
}

#if WITH_EDITORONLY_DATA
void UVersePathRegistryPayload::AppendToClassSchema(FAppendToClassSchemaContext& Context)
{
	Super::AppendToClassSchema(Context);
	// Payloads are saved in packages generated in memory, whose incremental cook key holds the schemas of their export classes
	// but no custom versions. So a payload format change only recooks them through this, including packages cooked before the
	// builtins package had a saved hash.
	Context.Update(&FVersePathRegistrySerializationVersion::GUID, sizeof(FVersePathRegistrySerializationVersion::GUID));
	const int32 SerializationVersion = FVersePathRegistrySerializationVersion::LatestVersion;
	Context.Update(&SerializationVersion, sizeof(SerializationVersion));
}
#endif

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

void UVersePathRegistryPayload::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

#if WITH_EDITOR
	// Ensures the payload is not presented in the Content Browser
	Context.AddTag(FAssetRegistryTag(::Verse::InternalCodegenAssetRegistryTagName, TEXT("True"), FAssetRegistryTag::TT_Hidden));
#endif
}

} // namespace VersePathRegistry
