// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/CookedScriptPathAliases.h"

#include "Containers/Map.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/StringBuilder.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/Package.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectHash.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogCookedScriptPathAliases, Log, All);

namespace UE::CookedScriptPathAliases::Private
{
	static const FStringView CDOPrefix = TEXTVIEW("Default__");

	struct FCookedPath
	{
		FName PackageName;
		FName ObjectName;
	};

	struct FState
	{
		FRWLock Lock;
		std::atomic<bool> bInitialized = false;
		/** Not changed after initialization, read without the lock. */
		TArray<FName> Packages;
		/** Cached lookups, NAME_None package for objects that keep their path. */
		TMap<TPair<FName, FName>, FCookedPath> Paths;
	};

	static FState& GetState()
	{
		static FState State;
		return State;
	}

	/** Reads the ini list once the config and the redirects it relies on are loaded. */
	static bool TryInitialize(FState& State)
	{
		if (State.bInitialized.load(std::memory_order_acquire))
		{
			return true;
		}
		if (!GConfig || !GConfig->IsReadyForUse() || !FCoreRedirects::IsInitialized())
		{
			return false;
		}

		TArray<FString> PackageStrings;
		GConfig->GetArray(TEXT("CookedScriptPathAliases"), TEXT("Package"), PackageStrings, GEngineIni);

		FWriteScopeLock WriteLock(State.Lock);
		if (!State.bInitialized.load(std::memory_order_relaxed))
		{
			for (const FString& PackageString : PackageStrings)
			{
				State.Packages.AddUnique(FName(PackageString));
			}
			State.bInitialized.store(true, std::memory_order_release);
		}
		return true;
	}

	static FCookedPath FindPreviousPath(FName PackageName, FName ObjectName)
	{
		TStringBuilder<FName::StringBufferSize> NameString;
		ObjectName.ToString(NameString);
		const bool bIsCDO = NameString.ToView().StartsWith(CDOPrefix);
		const FName TypeName = bIsCDO ? FName(NameString.ToView().RightChop(CDOPrefix.Len())) : ObjectName;

		TArray<FCoreRedirectObjectName> PreviousNames;
		const ECoreRedirectFlags Types = ECoreRedirectFlags::Type_Class | ECoreRedirectFlags::Type_Struct | ECoreRedirectFlags::Type_Enum;
		FCoreRedirects::FindPreviousNames(Types, FCoreRedirectObjectName(TypeName, NAME_None, PackageName), PreviousNames);
		if (PreviousNames.IsEmpty())
		{
			return {};
		}

		FCoreRedirectObjectName Found;
		TArray<const FCoreRedirect*> Redirects;
		for (const FCoreRedirectObjectName& PreviousName : PreviousNames)
		{
			if (PreviousName.PackageName == PackageName ||
				!PreviousName.OuterName.IsNone() ||
				PreviousName.ObjectName.IsNone() ||
				!FPackageName::IsScriptPackage(PreviousName.PackageName.ToString()))
			{
				continue;
			}
			// The search includes package redirects, which map every type of the package, also the ones never in the old
			// one; keep the names that a redirect of this type gives
			Redirects.Reset();
			FCoreRedirects::GetMatchingRedirects(Types, PreviousName, Redirects);
			const bool bTypeRedirect = Redirects.ContainsByPredicate([PackageName](const FCoreRedirect* Redirect)
				{
					return !Redirect->OldName.ObjectName.IsNone() && Redirect->NewName.PackageName == PackageName;
				});
			if (!bTypeRedirect)
			{
				continue;
			}
			if (Found.PackageName.IsNone())
			{
				Found = PreviousName;
			}
			else
			{
				UE_LOGF(LogCookedScriptPathAliases, Warning, "%ls.%ls cooks as %ls.%ls, it also has the previous path %ls.%ls; keep one redirect per moved type.",
					*PackageName.ToString(), *TypeName.ToString(), *Found.PackageName.ToString(), *Found.ObjectName.ToString(),
					*PreviousName.PackageName.ToString(), *PreviousName.ObjectName.ToString());
			}
		}
		if (Found.PackageName.IsNone())
		{
			return {};
		}

		FName CookedName = Found.ObjectName;
		if (bIsCDO)
		{
			TStringBuilder<FName::StringBufferSize> CDOName;
			CDOName << CDOPrefix << Found.ObjectName;
			CookedName = FName(CDOName);
		}
		return { Found.PackageName, CookedName };
	}
}

namespace UE::CookedScriptPathAliases
{
	bool FindCookedPath(FName PackageName, FName ObjectName, FName& OutPackageName, FName& OutObjectName)
	{
		using namespace Private;
		FState& State = GetState();
		if (!TryInitialize(State) || !State.Packages.Contains(PackageName))
		{
			return false;
		}

		const TPair<FName, FName> Key(PackageName, ObjectName);
		FCookedPath CookedPath;
		bool bFound = false;
		{
			FReadScopeLock ReadLock(State.Lock);
			if (const FCookedPath* Cached = State.Paths.Find(Key))
			{
				CookedPath = *Cached;
				bFound = true;
			}
		}
		if (!bFound)
		{
			CookedPath = FindPreviousPath(PackageName, ObjectName);
			FWriteScopeLock WriteLock(State.Lock);
			State.Paths.Add(Key, CookedPath);
		}

		if (CookedPath.PackageName.IsNone())
		{
			return false;
		}
		OutPackageName = CookedPath.PackageName;
		OutObjectName = CookedPath.ObjectName;
		return true;
	}

	FTopLevelAssetPath GetCookedPath(const FTopLevelAssetPath& Path)
	{
		FName PackageName, ObjectName;
		return FindCookedPath(Path.GetPackageName(), Path.GetAssetName(), PackageName, ObjectName) ? FTopLevelAssetPath(PackageName, ObjectName) : Path;
	}

	UPackage* FindCookedOuter(const UObject* Object, FName& OutObjectName)
	{
		const UPackage* Package = Cast<UPackage>(Object->GetOuter());
		if (!Package)
		{
			return nullptr;
		}

		FName CookedPackageName;
		FName CookedObjectName;
		if (!FindCookedPath(Package->GetFName(), Object->GetFName(), CookedPackageName, CookedObjectName))
		{
			return nullptr;
		}

		// Called while saving, where StaticFindObjectFast is not allowed; script packages are never collected
		UPackage* CookedPackage = static_cast<UPackage*>(StaticFindObjectFastInternal(UPackage::StaticClass(), nullptr, CookedPackageName));
		if (!CookedPackage)
		{
			// Other references to it already use the old path, so the cooked data would not agree
			UE_LOGF(LogCookedScriptPathAliases, Error, "%ls keeps its own cooked path; its old package %ls is not loaded.",
				*Object->GetPathName(), *CookedPackageName.ToString());
			return nullptr;
		}
		OutObjectName = CookedObjectName;
		return CookedPackage;
	}

	void AppendCookedFullName(const UObject* Object, FStringBuilderBase& Out)
	{
		const UClass* Class = Object->GetClass();
		FName CookedPackageName;
		FName CookedClassName;
		if (FindCookedPath(Class->GetOuter()->GetFName(), Class->GetFName(), CookedPackageName, CookedClassName))
		{
			Out << CookedClassName;
		}
		else
		{
			Out << Class->GetFName();
		}
		Out << TEXT(' ');

		const UObject* TopLevelObject = Object;
		while (TopLevelObject->GetOuter() && TopLevelObject->GetOuter()->GetOuter())
		{
			TopLevelObject = TopLevelObject->GetOuter();
		}

		FName CookedObjectName;
		if (TopLevelObject->GetOuter() && FindCookedPath(TopLevelObject->GetOuter()->GetFName(), TopLevelObject->GetFName(), CookedPackageName, CookedObjectName))
		{
			TStringBuilder<FName::StringBufferSize> TopLevelPath;
			TopLevelObject->GetPathName(nullptr, TopLevelPath);
			TStringBuilder<FName::StringBufferSize> Path;
			Object->GetPathName(nullptr, Path);
			Out << CookedPackageName << TEXT('.') << CookedObjectName << Path.ToView().RightChop(TopLevelPath.Len());
		}
		else
		{
			Object->GetPathName(nullptr, Out);
		}
	}

	void ForEachCookedPath(UObject* Object, TFunctionRef<void(FStringView CookedPath, UObject* PathObject)> Callback)
	{
		const UPackage* Package = Cast<UPackage>(Object->GetOuter());
		FName CookedPackageName;
		FName CookedObjectName;
		if (!Package || !FindCookedPath(Package->GetFName(), Object->GetFName(), CookedPackageName, CookedObjectName))
		{
			return;
		}

		TStringBuilder<FName::StringBufferSize> Path;
		Path << CookedPackageName << TEXT('.') << CookedObjectName;
		const int32 PrefixLen = Path.Len();
		Callback(Path, Object);

		TStringBuilder<FName::StringBufferSize> TopLevelPath;
		Object->GetPathName(nullptr, TopLevelPath);
		TStringBuilder<FName::StringBufferSize> SubObjectPath;
		ForEachObjectWithOuter(Object, [&](UObject* SubObject)
			{
				if (SubObject->HasAnyFlags(RF_Public))
				{
					SubObjectPath.Reset();
					SubObject->GetPathName(nullptr, SubObjectPath);
					Path.RemoveSuffix(Path.Len() - PrefixLen);
					Path << SubObjectPath.ToView().RightChop(TopLevelPath.Len());
					Callback(Path, SubObject);
				}
			}, EGetObjectsFlags::IncludeNestedObjects);
	}

	TConstArrayView<FName> GetAliasedPackages()
	{
		Private::FState& State = Private::GetState();
		if (!Private::TryInitialize(State))
		{
			return {};
		}
		return State.Packages;
	}

#if WITH_EDITOR
	FString GetAliasesString()
	{
		TArray<FString> Entries;
		for (FName PackageName : GetAliasedPackages())
		{
			Entries.Add(PackageName.ToString());
			const UPackage* Package = static_cast<UPackage*>(StaticFindObjectFastInternal(UPackage::StaticClass(), nullptr, PackageName));
			if (!Package)
			{
				continue;
			}
			ForEachObjectWithPackage(Package, [PackageName, &Entries](UObject* Object)
				{
					FName CookedPackageName;
					FName CookedObjectName;
					if ((Object->IsA<UStruct>() || Object->IsA<UEnum>()) &&
						FindCookedPath(PackageName, Object->GetFName(), CookedPackageName, CookedObjectName))
					{
						Entries.Add(FString(WriteToString<256>(PackageName, TEXT('.'), Object->GetFName(), TEXT('='), CookedPackageName, TEXT('.'), CookedObjectName)));
					}
					return true;
				}, EGetObjectsFlags::None);
		}
		Entries.Sort();
		return FString::Join(Entries, TEXT(";"));
	}

	void ResetForTest()
	{
		Private::FState& State = Private::GetState();
		FWriteScopeLock WriteLock(State.Lock);
		State.Packages.Empty();
		State.Paths.Empty();
		State.bInitialized.store(false, std::memory_order_release);
	}
#endif
}
