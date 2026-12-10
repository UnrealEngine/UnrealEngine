// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * Dropping the generated structs: on a Verse rebuild or a record rules change, deferred while entity metadata is in use; the generation
 * and read revision counters.
 */

#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/Record/EntityMetaDataRecord.h"

#if WITH_EDITORONLY_DATA

#include "Misc/StringBuilder.h"
#include "Component.h"
#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidationPrivate.h"
#include "UObject/OverridableManager.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/UnrealType.h"
#include "Assets/AssetTypes.h"
#include "UObject/CoreRedirects.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::EntityMetaData
{

/**
 * Whether a path FindClassFollowingRedirects was asked for now leads elsewhere; brings those paths up to date.
 *
 * Results:
 *   - true when a class redirect was registered or removed since, and a path now leads elsewhere (RecordLoadingRules::RedirectClassPath).
 *
 * Edge cases:
 *   - a class loaded or unloaded since changes no path.
 */
static bool UpdateRedirectedClassPaths()
{
	bool bChanged = false;
	for (TPair<FTopLevelAssetPath, FTopLevelAssetPath>& Pair : Generated::Private::GetLookupCaches().RedirectedClassPaths)
	{
		const FTopLevelAssetPath RedirectedPath = RecordLoadingRules::RedirectClassPath(Pair.Key);
		if (RedirectedPath != Pair.Value)
		{
			Pair.Value = RedirectedPath;
			bChanged = true;
		}
	}
	return bChanged;
}

static FSimpleMulticastDelegate& GetInvalidatedDelegate()
{
	static FSimpleMulticastDelegate Delegate;
	return Delegate;
}

/** The handler other modules register (SetGeneratedStructsInvalidatedHandler), called after GetInvalidatedDelegate's broadcast. */
static TFunction<void()>& GetInvalidatedHandler()
{
	static TFunction<void()> Handler;
	return Handler;
}

namespace Generated
{

/** Whether an InvalidateGeneratedStructs requested while metadata is in use is already queued: several requests run as one. */
static bool bInvalidationQueued = false;

/** Number of FMetaDataUseScope in use; game thread only. */
static int32 GMetaDataUseDepth = 0;

} // namespace Generated

/** Unregisters every redirect mirrored onto a generated struct. */
static void RemoveMirroredRedirects()
{
	Generated::Private::FCache& Cache = Generated::Private::GetCache();
	for (const TPair<TObjectKey<UScriptStruct>, TArray<FCoreRedirect>>& Pair : Cache.MirroredRedirects)
	{
		FCoreRedirects::RemoveRedirectList(Pair.Value, Generated::Private::MirroredRedirectsSource);
	}
	Cache.MirroredRedirects.Reset();
}

/** Warns when a Type_Struct core redirect maps to or from the nested struct name, which no redirect is ever expected to name. */
static void WarnIfNestedStructNameRedirected()
{
	if (Generated::IsNestedStructNameRedirected())
	{
		UE_LOGF(LogEntity, Warning, "Entity metadata generated structs: a struct redirect names '%ls', the name of every nested struct; saved nested structs may be read wrong.", *Generated::GetNestedStructName().ToString());
	}
}

/** Work DeferWhileMetaDataInUse queued while a scope was in use. */
static TArray<TFunction<void()>>& GetDeferredWork()
{
	static TArray<TFunction<void()>> Work;
	return Work;
}

bool Generated::IsNestedStructNameRedirected()
{
	const FCoreRedirectObjectName Name(GetNestedStructName(), NAME_None, FName(Private::PackageName));
	if (FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Struct, Name, ECoreRedirectMatchFlags::AllowPartialMatch) != Name)
	{
		return true;
	}
	TArray<FCoreRedirectObjectName> PreviousNames;
	FCoreRedirects::FindPreviousNames(ECoreRedirectFlags::Type_Struct, Name, PreviousNames);
	return PreviousNames.ContainsByPredicate([&Name](const FCoreRedirectObjectName& Previous) { return Previous != Name; });
}

void Generated::InvalidateGeneratedStructs()
{
	check(IsInGameThread());
	if (IsMetaDataInUse())
	{
		// Values and levels of the current types are being read: drop the types once the outermost reader is done, once for all requests
		// made meanwhile
		if (!Generated::bInvalidationQueued)
		{
			Generated::bInvalidationQueued = true;
			UE_LOGF(LogEntity, Verbose, "Entity metadata generated structs: invalidation deferred until the metadata in use is released.");
			DeferWhileMetaDataInUse([]()
			{
				Generated::bInvalidationQueued = false;
				InvalidateGeneratedStructs();
			});
		}
		return;
	}
	Private::FCache& Cache = Private::GetCache();
	++Cache.NumInvalidations;
	++Cache.Revision;
	RemoveMirroredRedirects();
	for (const TWeakObjectPtr<UScriptStruct>& WeakType : Cache.Types)
	{
		if (UScriptStruct* GeneratedStruct = WeakType.Get())
		{
			Private::RenameAway(*GeneratedStruct);
		}
	}
	// Values may keep the dropped types until their owners remake them on the delegate: the stores report their types to the GC, which
	// frees each dropped type once no value of it is left
	Private::GetKeeper().Types.Reset();
	Cache.GeneratedStructs.Reset();
	Cache.SourceClasses.Reset();
	Cache.Classes.Reset();
	Cache.Types.Reset();
	Generated::Private::ResetLookupCaches();
	// This module's caches first, then the handler, which composes and reads again (the class metadata, then the worlds and their listeners)
	GetInvalidatedDelegate().Broadcast();
	if (GetInvalidatedHandler())
	{
		// A copy: the handler may unregister itself
		const TFunction<void()> Handler = GetInvalidatedHandler();
		Handler();
	}
}

void Generated::SetGeneratedStructsInvalidatedHandler(TFunction<void()> InHandler)
{
	check(IsInGameThread());
	checkf(!InHandler || !GetInvalidatedHandler(), TEXT("SetGeneratedStructsInvalidatedHandler: a handler is registered already; unregister it (an empty function) first"));
	GetInvalidatedHandler() = MoveTemp(InHandler);
}

int32 Generated::GetGeneratedStructsGeneration()
{
	return Private::GetCache().NumInvalidations;
}

void Generated::RefreshMirroredPropertyRedirects()
{
	check(IsInGameThread());
	// Changed redirects change where record paths lead and the previous names of recorded properties
	const bool bClassPathsChanged = UpdateRedirectedClassPaths();
	Private::GetLookupCaches().ClassesByPath.Reset();
	Private::GetLookupCaches().RecordedPathsByHash.Reset();
	bool bChanged = false;
	for (const TPair<TObjectKey<UScriptStruct>, TObjectKey<UClass>>& Pair : Private::GetCache().SourceClasses)
	{
		const UScriptStruct* GeneratedStruct = Pair.Key.ResolveObjectPtr();
		const UClass* Class = Pair.Value.ResolveObjectPtr();
		if (GeneratedStruct != nullptr && Class != nullptr)
		{
			bChanged |= Private::SyncMirroredRedirects(*GeneratedStruct, *Class);
		}
	}
	if (bChanged || bClassPathsChanged)
	{
		++Private::GetCache().Revision;
	}
	WarnIfNestedStructNameRedirected();
}

uint32 Generated::GetRecordReadRevision()
{
	return Private::GetCache().Revision;
}

FSimpleMulticastDelegate& Generated::Private::OnGeneratedStructsInvalidated()
{
	return GetInvalidatedDelegate();
}

void Generated::NotifyObjectsReinstanced(const TMap<UObject*, UObject*>& InReplacementMap)
{
	const Private::FCache& Cache = Private::GetCache();
	if (Cache.Classes.IsEmpty())
	{
		return;
	}
	for (const TPair<UObject*, UObject*>& Pair : InReplacementMap)
	{
		// The key itself, or a CDO's class (a map may hold CDOs without their classes)
		const UClass* OldClass = Cast<UClass>(Pair.Key);
		if (OldClass == nullptr && Pair.Key != nullptr && Pair.Key->HasAnyFlags(RF_ClassDefaultObject))
		{
			OldClass = Pair.Key->GetClass();
		}
		// A composed record holds the class of every component it lists, with values or not: any component class counts, even with no type
		// made from it
		if (OldClass != nullptr && (Cache.Classes.Contains(OldClass) || OldClass->IsChildOf<verse::component>()))
		{
			UE_LOGF(LogEntity, Verbose, "Entity metadata generated structs: '%ls' was reinstanced; dropping every generated struct.", *OldClass->GetPathName());
			InvalidateGeneratedStructs();
			return;
		}
	}
}

FMetaDataUseScope::FMetaDataUseScope()
{
	check(IsInGameThread());
	++Generated::GMetaDataUseDepth;
}

FMetaDataUseScope::~FMetaDataUseScope()
{
	check(IsInGameThread() && Generated::GMetaDataUseDepth > 0);
	if (--Generated::GMetaDataUseDepth > 0)
	{
		return;
	}
	// Runs with no scope in use, so the work frees right away; work it queues through its own scopes (a compose) runs when those end, or
	// here, batch after batch
	TArray<TFunction<void()>>& Queue = GetDeferredWork();
	while (!Queue.IsEmpty())
	{
		TArray<TFunction<void()>> Batch = MoveTemp(Queue);
		Queue.Reset();
		for (TFunction<void()>& Work : Batch)
		{
			Work();
		}
	}
}

bool Generated::Private::IsMetaDataUseScopeOpen()
{
	check(IsInGameThread());
	return Generated::GMetaDataUseDepth > 0;
}

bool Generated::IsMetaDataInUse()
{
	check(IsInGameThread());
#if WITH_DEV_AUTOMATION_TESTS
	// A test simulating a free that no scope covers (Tests::Hooks::FMetaDataUseScopeBypass)
	if (Tests::Hooks::IsMetaDataUseScopeBypassed())
	{
		return false;
	}
#endif
	return Generated::GMetaDataUseDepth > 0;
}

void Generated::DeferWhileMetaDataInUse(TFunction<void()> InWork)
{
	check(IsInGameThread());
	if (!IsMetaDataInUse())
	{
		InWork();
		return;
	}
	GetDeferredWork().Add(MoveTemp(InWork));
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
