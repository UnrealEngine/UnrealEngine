// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Style/StyleClassInfo.h"

#include "AutoRTFM.h"
#include "Containers/Map.h"
#include "Style/StyleScopeComponent.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectKey.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

#include "SceneGraph.has_cascading_style.gen.h"

namespace UE::SceneGraph::Style
{

namespace
{

// Verse names are case-sensitive, and an FName is not.
struct FVersePropertyKeyFuncs : BaseKeyFuncs<TPair<FString, const FProperty*>, FString>
{
	static const FString& GetSetKey(const TPair<FString, const FProperty*>& Element)
	{
		return Element.Key;
	}
	static bool Matches(const FString& A, const FString& B)
	{
		return A.Equals(B, ESearchCase::CaseSensitive);
	}
	static uint32 GetKeyHash(const FString& Key)
	{
		return FCrc::StrCrc32(*Key);
	}
};

using FVersePropertyMap = TMap<FString, const FProperty*, FDefaultSetAllocator, FVersePropertyKeyFuncs>;

TMap<FObjectKey, TUniquePtr<FStyleClassInfo>> GClassInfos;
TMap<FObjectKey, FVersePropertyMap> GVersePropertyCache;
// Keyed by the property name the declaring interface gives the field.
TMap<FObjectKey, TMap<FName, const FProperty*>> GInterfacePropertyCache;

FStyleClassInfo BuildClassInfo(const UClass& Class)
{
	FStyleClassInfo Info;
	Info.bIsScope = Class.IsChildOf(verse::style_scope_component::StaticClass());
	Info.bIsStyleObject = Class.ImplementsInterface(verse::has_cascading_style::StaticClass());
	return Info;
}

} // namespace

const FStyleClassInfo& GetStyleClassInfo(const UClass& Class)
{
	// The resolver runs in the transactions of <decides> calls, which often abort: filling the cache in the open keeps
	// the entry instead of discarding and rebuilding it on every failed call. The entry depends only on the class.
	const FStyleClassInfo* Info = nullptr;
	UE_AUTORTFM_OPEN
	{
		TUniquePtr<FStyleClassInfo>& Entry = GClassInfos.FindOrAdd(&Class);
		if (!Entry)
		{
			Entry = MakeUnique<FStyleClassInfo>(BuildClassInfo(Class));
		}
		Info = Entry.Get();
	};
	return *Info;
}

void ResetStyleClassInfoCache()
{
	GClassInfos.Reset();
	GVersePropertyCache.Reset();
	GInterfacePropertyCache.Reset();
}

const FProperty* FindVerseProperty(const UClass& Class, const TCHAR* VerseName)
{
	const FProperty* Result = nullptr;
	UE_AUTORTFM_OPEN
	{
		FVersePropertyMap& ClassProperties = GVersePropertyCache.FindOrAdd(&Class);
		if (const FProperty* const* Found = ClassProperties.Find(VerseName))
		{
			Result = *Found;
		}
		else
		{
			for (TFieldIterator<FProperty> It(&Class); It; ++It)
			{
				if (FCString::Strcmp(*::Verse::Names::Private::UnmangleCasedName(It->GetFName()), VerseName) == 0)
				{
					Result = *It;
					break;
				}
			}
			ClassProperties.Add(VerseName, Result);
		}
	};
	return Result;
}

const FProperty* FindVerseProperty(const UClass& Class, const UClass& Interface, const TCHAR* VerseName)
{
	// The implementing class's property has the name of the interface's, on the BPVM and on the Verse VM.
	const FProperty* Declared = FindVerseProperty(Interface, VerseName);
	if (!Declared || &Class == &Interface)
	{
		return Declared;
	}
	const FProperty* Result = nullptr;
	UE_AUTORTFM_OPEN
	{
		TMap<FName, const FProperty*>& ClassProperties = GInterfacePropertyCache.FindOrAdd(&Class);
		if (const FProperty* const* Found = ClassProperties.Find(Declared->GetFName()))
		{
			Result = *Found;
		}
		else
		{
			Result = FindFProperty<FProperty>(&Class, Declared->GetFName());
			ClassProperties.Add(Declared->GetFName(), Result);
		}
	};
	return Result;
}

#if WITH_DEV_AUTOMATION_TESTS
bool IsStyleClassInfoCached(const UClass& Class)
{
	const TUniquePtr<FStyleClassInfo>* Entry = GClassInfos.Find(&Class);
	return Entry && Entry->IsValid();
}
#endif

} // namespace UE::SceneGraph::Style
