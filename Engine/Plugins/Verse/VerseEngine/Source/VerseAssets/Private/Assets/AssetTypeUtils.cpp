// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Assets/AssetTypes.h"

#if !UE_BUILD_SHIPPING

#include "Assets/VerseMaterialInstanceDynamic.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/OutputDevice.h"
#include "UObject/Package.h"
#include "UObject/PropertyOptional.h"
#include "UObject/ReferenceValueType.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace verse::AssetTypeUtils
{
	struct FAssetRefKey
	{
		UClass* Class = nullptr;
		FSoftObjectPath AssetPath;

		bool operator==(const FAssetRefKey& Other) const
		{
			return Class == Other.Class && AssetPath == Other.AssetPath;
		}

		friend uint32 GetTypeHash(const FAssetRefKey& Key)
		{
			return HashCombine(GetTypeHash(Key.Class), GetTypeHash(Key.AssetPath));
		}
	};

	static void GetLiveInstances(UClass* Class, TArray<UObject*>& OutInstances)
	{
		GetObjectsOfClass(Class, OutInstances, /*bIncludeDerivedClasses*/ true, RF_ClassDefaultObject, EInternalObjectFlags::Garbage);
	}

	static bool IsOwnedByClassDefaultObject(const UObject* Object)
	{
		const UObject* Outer = Object->GetOuter();
		return Outer && Outer->IsTemplate(RF_ClassDefaultObject);
	}

	static bool IsInWorld(const UObject* Object, const UWorld* World)
	{
		return World && Object->GetTypedOuter<UWorld>() == World;
	}

	// The world a console command is given can be a hosting world while the instances live in a separately
	// mounted island world, so scope to the world holding the most instances.
	static UWorld* ResolveDominantWorld(const TArray<UObject*>& Instances, UWorld* FallbackWorld, FOutputDevice& Ar)
	{
		TMap<UWorld*, int32> CountsByWorld;
		for (const UObject* Object : Instances)
		{
			if (UWorld* OwningWorld = Object->GetTypedOuter<UWorld>())
			{
				++CountsByWorld.FindOrAdd(OwningWorld);
			}
		}

		UWorld* DominantWorld = FallbackWorld;
		int32 DominantCount = 0;
		for (const TPair<UWorld*, int32>& Pair : CountsByWorld)
		{
			if (Pair.Value > DominantCount)
			{
				DominantCount = Pair.Value;
				DominantWorld = Pair.Key;
			}
		}

		if (DominantWorld != FallbackWorld)
		{
			Ar.Logf(TEXT("  Command world '%s' replaced by '%s', which holds %d instances (%d worlds hold instances)."),
				FallbackWorld ? *FallbackWorld->GetName() : TEXT("<none>"),
				DominantWorld ? *DominantWorld->GetName() : TEXT("<none>"),
				DominantCount,
				CountsByWorld.Num());
		}
		return DominantWorld;
	}

	static FString GetWorldName(const UWorld* World)
	{
		return World ? World->GetName() : FString(TEXT("<none>"));
	}

	static int32 GetInheritanceDepth(const UStruct* Struct, const UStruct* BaseStruct)
	{
		int32 Depth = 0;
		for (; Struct && Struct != BaseStruct; Struct = Struct->GetSuperStruct())
		{
			++Depth;
		}
		return Depth;
	}

	static void DumpTypeSizes(const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
	{
		UClass* BaseClass = UVerseAssetPtr::StaticClass();

		TArray<UClass*> Classes;
		GetDerivedClasses(BaseClass, Classes, /*bRecursive*/ true);
		Classes.Add(BaseClass);

		struct FRow
		{
			UClass* Class;
			int32 Size;
			int32 Depth;
		};
		TArray<FRow> Rows;
		Rows.Reserve(Classes.Num());
		for (UClass* Class : Classes)
		{
			Rows.Add({ Class, Class->GetPropertiesSize(), GetInheritanceDepth(Class, BaseClass) });
		}
		Rows.Sort([](const FRow& A, const FRow& B)
		{
			if (A.Depth != B.Depth)
			{
				return A.Depth > B.Depth;
			}
			if (A.Size != B.Size)
			{
				return A.Size > B.Size;
			}
			return A.Class->GetName() < B.Class->GetName();
		});

		const int32 BaseSize = BaseClass->GetPropertiesSize();
		Ar.Logf(TEXT("Verse asset type sizes: %d types, UVerseAssetPtr = %d B (sizeof %llu B), verse::asset sizeof = %llu B."),
			Rows.Num(), BaseSize, (uint64)sizeof(UVerseAssetPtr), (uint64)sizeof(verse::asset));
		Ar.Logf(TEXT("%-48s %10s %14s %6s"), TEXT("Type"), TEXT("Bytes"), TEXT("Delta vs base"), TEXT("Depth"));
		for (const FRow& Row : Rows)
		{
			Ar.Logf(TEXT("%-48s %10d %14d %6d"), *Row.Class->GetName(), Row.Size, Row.Size - BaseSize, Row.Depth);
		}

		Ar.Logf(TEXT("--- UVerseAssetPtr reflected layout (unreflected members, vtables and padding are not listed) ---"));
		Ar.Logf(TEXT("  %-40s %8s %8s %-32s %s"), TEXT("Property"), TEXT("Offset"), TEXT("Size"), TEXT("CPPType"), TEXT("Owner"));
		int32 ReflectedBytes = 0;
		for (TFieldIterator<FProperty> It(BaseClass); It; ++It)
		{
			const FProperty* Property = *It;
			ReflectedBytes += Property->GetSize();
			Ar.Logf(TEXT("  %-40s %8d %8d %-32s %s"),
				*Property->GetName(),
				Property->GetOffset_ForInternal(),
				Property->GetSize(),
				*Property->GetCPPType(),
				*Property->GetOwnerVariant().GetName());
		}

		Ar.Logf(TEXT("  Reflected bytes %d."), ReflectedBytes);
	}

	static void DumpLiveInstanceCounts(const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
	{
		TArray<UObject*> Instances;
		GetLiveInstances(UVerseAssetPtr::StaticClass(), Instances);
		World = ResolveDominantWorld(Instances, World, Ar);

		struct FClassStats
		{
			int64 Count = 0;
			int64 InWorldCount = 0;
		};
		TMap<UClass*, FClassStats> StatsByClass;
		int64 TotalInWorldCount = 0;
		for (const UObject* Object : Instances)
		{
			FClassStats& Stats = StatsByClass.FindOrAdd(Object->GetClass());
			++Stats.Count;
			if (IsInWorld(Object, World))
			{
				++Stats.InWorldCount;
				++TotalInWorldCount;
			}
		}

		StatsByClass.ValueStableSort([](const FClassStats& A, const FClassStats& B) { return A.Count > B.Count; });

		Ar.Logf(TEXT("Verse asset live instances (CDOs excluded). World=%s. %d types with live instances."),
			*GetWorldName(World), StatsByClass.Num());
		Ar.Logf(TEXT("%-48s %10s %8s %14s %10s %14s"),
			TEXT("Type"), TEXT("Count"), TEXT("InWorld"), TEXT("Bytes/inst"), TEXT("TotalKB"), TEXT("InWorldKB"));

		int64 TotalBytes = 0;
		int64 TotalInWorldBytes = 0;
		for (const TPair<UClass*, FClassStats>& Pair : StatsByClass)
		{
			const int32 InstanceSize = Pair.Key->GetPropertiesSize();
			const int64 Bytes = (int64)InstanceSize * Pair.Value.Count;
			const int64 InWorldBytes = (int64)InstanceSize * Pair.Value.InWorldCount;
			TotalBytes += Bytes;
			TotalInWorldBytes += InWorldBytes;
			Ar.Logf(TEXT("%-48s %10lld %8lld %14d %10.1f %14.1f"),
				*Pair.Key->GetName(), Pair.Value.Count, Pair.Value.InWorldCount, InstanceSize, Bytes / 1024.0, InWorldBytes / 1024.0);
		}

		Ar.Logf(TEXT("--- TOTAL: %d live UVerseAssetPtr instances, %.2f MB. In world '%s': %lld instances, %.2f MB. ---"),
			Instances.Num(), TotalBytes / (1024.0 * 1024.0), *GetWorldName(World), TotalInWorldCount, TotalInWorldBytes / (1024.0 * 1024.0));
	}

	static void DumpRedundantReferences(const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
	{
		TArray<UObject*> Instances;
		GetLiveInstances(UVerseAssetPtr::StaticClass(), Instances);
		World = ResolveDominantWorld(Instances, World, Ar);

		struct FGroupStats
		{
			TMap<FName, int32> CountsByPackage;
			TMap<FName, int32> InWorldArchetypePackageCounts;
			int64 Count = 0;
			int64 InWorldCount = 0;
			int64 InWorldArchetypeCrossPackageCount = 0;
		};
		TMap<FAssetRefKey, FGroupStats> Groups;

		int64 TotalWithPath = 0;
		int64 TotalUnset = 0;
		int64 TotalOwnedByDefaultObject = 0;
		for (UObject* Object : Instances)
		{
			if (IsOwnedByClassDefaultObject(Object))
			{
				++TotalOwnedByDefaultObject;
				continue;
			}

			const FSoftObjectPath& AssetPath = CastChecked<UVerseAssetPtr>(Object)->GetSoftObjectPath();
			if (AssetPath.IsNull())
			{
				++TotalUnset;
				continue;
			}

			FGroupStats& Stats = Groups.FindOrAdd(FAssetRefKey{ Object->GetClass(), AssetPath });
			++Stats.Count;
			++TotalWithPath;
			const UPackage* Package = Object->GetPackage();
			++Stats.CountsByPackage.FindOrAdd(Package->GetFName());
			if (IsInWorld(Object, World))
			{
				++Stats.InWorldCount;
				if (const UObject* Archetype = Object->GetArchetype())
				{
					const UPackage* ArchetypePackage = Archetype->GetPackage();
					if (ArchetypePackage != Package)
					{
						++Stats.InWorldArchetypeCrossPackageCount;
						++Stats.InWorldArchetypePackageCounts.FindOrAdd(ArchetypePackage->GetFName());
					}
				}
			}
		}

		const FName WorldPackageName = World ? World->GetPackage()->GetFName() : NAME_None;

		auto FindTopEntry = [](const TMap<FName, int32>& Counts, FName ExcludedName, FName& OutName, int32& OutCount)
		{
			OutName = NAME_None;
			OutCount = 0;
			for (const TPair<FName, int32>& Pair : Counts)
			{
				if (Pair.Key != ExcludedName && Pair.Value > OutCount)
				{
					OutName = Pair.Key;
					OutCount = Pair.Value;
				}
			}
		};

		int64 RedundantCount = 0;
		int64 RedundantInWorldCount = 0;
		int64 RedundantBytes = 0;
		int64 RedundantInWorldBytes = 0;
		for (const TPair<FAssetRefKey, FGroupStats>& Pair : Groups)
		{
			const int32 InstanceSize = Pair.Key.Class->GetPropertiesSize();
			if (Pair.Value.Count > 1)
			{
				RedundantCount += Pair.Value.Count - 1;
				RedundantBytes += (Pair.Value.Count - 1) * InstanceSize;
			}
			if (Pair.Value.InWorldCount > 1)
			{
				RedundantInWorldCount += Pair.Value.InWorldCount - 1;
				RedundantInWorldBytes += (Pair.Value.InWorldCount - 1) * InstanceSize;
			}
		}

		Groups.ValueStableSort([](const FGroupStats& A, const FGroupStats& B) { return A.Count > B.Count; });

		Ar.Logf(TEXT("Verse asset redundant references. World=%s."), *GetWorldName(World));
		Ar.Logf(TEXT("  %lld instances with an asset path in %d (class, path) groups; %lld without a path and %lld owned by a CDO excluded."),
			TotalWithPath, Groups.Num(), TotalUnset, TotalOwnedByDefaultObject);
		Ar.Logf(TEXT("  ArchetypeLinked: in-world instances whose archetype is in another package; ArchetypeSrcPkg: the most common such package."));
		Ar.Logf(TEXT("%-48s %-64s %10s %8s %14s %10s %-40s %10s %14s %-40s %10s"),
			TEXT("Type"), TEXT("AssetPath"), TEXT("Count"), TEXT("InWorld"), TEXT("Bytes/inst"),
			TEXT("Packages"), TEXT("TopOtherPackage"), TEXT("TopOtherCt"),
			TEXT("ArchetypeLinked"), TEXT("ArchetypeSrcPkg"), TEXT("ArchetypeSrcCt"));

		constexpr int32 MaxRows = 40;
		int32 NumRows = 0;
		for (const TPair<FAssetRefKey, FGroupStats>& Pair : Groups)
		{
			if (Pair.Value.Count <= 1 || ++NumRows > MaxRows)
			{
				break;
			}

			FName TopOtherPackage;
			int32 TopOtherPackageCount;
			FindTopEntry(Pair.Value.CountsByPackage, WorldPackageName, TopOtherPackage, TopOtherPackageCount);
			FName ArchetypePackage;
			int32 ArchetypePackageCount;
			FindTopEntry(Pair.Value.InWorldArchetypePackageCounts, NAME_None, ArchetypePackage, ArchetypePackageCount);

			Ar.Logf(TEXT("%-48s %-64s %10lld %8lld %14d %10d %-40s %10d %14lld %-40s %10d"),
				*Pair.Key.Class->GetName(), *Pair.Key.AssetPath.ToString(), Pair.Value.Count, Pair.Value.InWorldCount,
				Pair.Key.Class->GetPropertiesSize(), Pair.Value.CountsByPackage.Num(),
				TopOtherPackageCount > 0 ? *TopOtherPackage.ToString() : TEXT("-"), TopOtherPackageCount,
				Pair.Value.InWorldArchetypeCrossPackageCount,
				ArchetypePackageCount > 0 ? *ArchetypePackage.ToString() : TEXT("-"), ArchetypePackageCount);
		}

		Ar.Logf(TEXT("--- TOTAL: %lld redundant instances (beyond one per group), %.2f MB. In world '%s': %lld redundant instances, %.2f MB. ---"),
			RedundantCount, RedundantBytes / (1024.0 * 1024.0), *GetWorldName(World), RedundantInWorldCount, RedundantInWorldBytes / (1024.0 * 1024.0));
	}

	static void DumpMaterialCustomization(const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
	{
		TArray<UObject*> Instances;
		GetLiveInstances(verse::material::StaticClass(), Instances);
		World = ResolveDominantWorld(Instances, World, Ar);

		struct FGroupStats
		{
			int64 Total = 0;
			int64 Passive = 0;
			int64 Customized = 0;
			int64 InWorldTotal = 0;
			int64 InWorldPassive = 0;
		};
		TMap<FAssetRefKey, FGroupStats> Groups;

		int64 TotalOwnedByDefaultObject = 0;
		int64 TotalUnset = 0;
		int64 PassiveCount = 0;
		int64 CustomizedCount = 0;
		int64 InWorldPassiveCount = 0;
		int64 InWorldCustomizedCount = 0;
		for (UObject* Object : Instances)
		{
			if (IsOwnedByClassDefaultObject(Object))
			{
				++TotalOwnedByDefaultObject;
				continue;
			}

			const FSoftObjectPath& AssetPath = CastChecked<verse::material>(Object)->GetSoftObjectPath();
			if (AssetPath.IsNull())
			{
				++TotalUnset;
				continue;
			}

			// verse::material only ever creates its MID as a subobject of itself and never clears it, and asking the
			// material for its MID would initialize it.
			const bool bPassive = FindObjectWithOuter(Object, UVerseMaterialInstanceDynamic::StaticClass()) == nullptr;
			const bool bInWorld = IsInWorld(Object, World);
			if (bPassive)
			{
				++PassiveCount;
				InWorldPassiveCount += bInWorld;
			}
			else
			{
				++CustomizedCount;
				InWorldCustomizedCount += bInWorld;
			}

			FGroupStats& Stats = Groups.FindOrAdd(FAssetRefKey{ Object->GetClass(), AssetPath });
			++Stats.Total;
			Stats.Passive += bPassive;
			Stats.Customized += !bPassive;
			Stats.InWorldTotal += bInWorld;
			Stats.InWorldPassive += bInWorld && bPassive;
		}

		int64 PassiveDuplicates = 0;
		int64 CustomizedDuplicates = 0;
		int64 InWorldPassiveDuplicates = 0;
		for (const TPair<FAssetRefKey, FGroupStats>& Pair : Groups)
		{
			if (Pair.Value.Total > 1)
			{
				const int64 Surplus = Pair.Value.Total - 1;
				const int64 PassiveSurplus = FMath::Min(Surplus, Pair.Value.Passive);
				PassiveDuplicates += PassiveSurplus;
				CustomizedDuplicates += Surplus - PassiveSurplus;
			}
			if (Pair.Value.InWorldTotal > 1)
			{
				InWorldPassiveDuplicates += FMath::Min(Pair.Value.InWorldTotal - 1, Pair.Value.InWorldPassive);
			}
		}

		Groups.ValueStableSort([](const FGroupStats& A, const FGroupStats& B) { return A.Total > B.Total; });

		Ar.Logf(TEXT("Verse material customization. World=%s. %lld owned by a CDO and %lld without a path excluded."),
			*GetWorldName(World), TotalOwnedByDefaultObject, TotalUnset);
		Ar.Logf(TEXT("--- Duplicated material targets: passive (no MID, collapsible) vs customized (has a MID) ---"));
		Ar.Logf(TEXT("%-48s %-64s %8s %10s %12s %10s"),
			TEXT("Type"), TEXT("AssetPath"), TEXT("Total"), TEXT("Passive"), TEXT("Customized"), TEXT("InWorld"));

		constexpr int32 MaxRows = 40;
		int32 NumRows = 0;
		for (const TPair<FAssetRefKey, FGroupStats>& Pair : Groups)
		{
			if (Pair.Value.Total <= 1 || ++NumRows > MaxRows)
			{
				break;
			}
			Ar.Logf(TEXT("%-48s %-64s %8lld %10lld %12lld %10lld"),
				*Pair.Key.Class->GetName(), *Pair.Key.AssetPath.ToString(),
				Pair.Value.Total, Pair.Value.Passive, Pair.Value.Customized, Pair.Value.InWorldTotal);
		}

		Ar.Logf(TEXT("--- TOTAL duplicates: %lld passive (collapsible), %lld customized. In world '%s': %lld passive. ---"),
			PassiveDuplicates, CustomizedDuplicates, *GetWorldName(World), InWorldPassiveDuplicates);
		Ar.Logf(TEXT("--- ALL %lld materials: %lld with a MID, %lld without. In world '%s': %lld with a MID, %lld without. ---"),
			PassiveCount + CustomizedCount, CustomizedCount, PassiveCount, *GetWorldName(World), InWorldCustomizedCount, InWorldPassiveCount);
	}

	static void DumpArchetypeChain(const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
	{
		if (Args.IsEmpty() || Args[0].IsEmpty())
		{
			Ar.Logf(TEXT("Usage: Verse.Assets.DumpArchetypeChain <substring of the asset path>"));
			return;
		}
		const FString& Filter = Args[0];

		TArray<UObject*> Instances;
		GetLiveInstances(UVerseAssetPtr::StaticClass(), Instances);
		World = ResolveDominantWorld(Instances, World, Ar);

		struct FChainStats
		{
			int64 Count = 0;
			int64 InWorldCount = 0;
		};
		TMap<FString, FChainStats> ChainStats;

		constexpr int32 MaxHops = 12;
		int64 NumMatched = 0;
		for (UObject* Object : Instances)
		{
			if (IsOwnedByClassDefaultObject(Object))
			{
				continue;
			}

			const FSoftObjectPath& AssetPath = CastChecked<UVerseAssetPtr>(Object)->GetSoftObjectPath();
			if (AssetPath.IsNull() || !AssetPath.ToString().Contains(Filter))
			{
				continue;
			}
			++NumMatched;

			TStringBuilder<512> Chain;
			Chain << Object->GetPackage()->GetFName();
			TSet<const UObject*> Visited;
			Visited.Add(Object);
			const UObject* Current = Object;
			for (int32 Hop = 0; Hop < MaxHops; ++Hop)
			{
				const UObject* Archetype = Current->GetArchetype();
				bool bAlreadyVisited = false;
				if (!Archetype || Archetype->HasAnyFlags(RF_ClassDefaultObject))
				{
					break;
				}
				Visited.Add(Archetype, &bAlreadyVisited);
				if (bAlreadyVisited)
				{
					break;
				}
				Chain << TEXT("  <-  ") << Archetype->GetPackage()->GetFName();
				Current = Archetype;
			}

			FChainStats& Stats = ChainStats.FindOrAdd(FString(Chain.ToView()));
			++Stats.Count;
			Stats.InWorldCount += IsInWorld(Object, World);
		}

		ChainStats.ValueStableSort([](const FChainStats& A, const FChainStats& B) { return A.Count > B.Count; });

		Ar.Logf(TEXT("Archetype chains for asset paths containing '%s'. World=%s."), *Filter, *GetWorldName(World));
		Ar.Logf(TEXT("  %lld matching instances (CDO-owned excluded), %d distinct package chains."), NumMatched, ChainStats.Num());
		for (const TPair<FString, FChainStats>& Pair : ChainStats)
		{
			Ar.Logf(TEXT("  x%-5lld (InWorld x%-5lld)  %s"), Pair.Value.Count, Pair.Value.InWorldCount, *Pair.Key);
		}
	}

	enum class EPackageKind : uint8
	{
		Script,
		VerseNativeInterface,
		VerseAssets,
		Verse,
		Transient,
		Content,
		None,
	};

	static const TCHAR* LexToString(EPackageKind Kind)
	{
		switch (Kind)
		{
		case EPackageKind::Script:					return TEXT("/Script");
		case EPackageKind::VerseNativeInterface:	return TEXT("_Verse/VNI");
		case EPackageKind::VerseAssets:				return TEXT("_Verse/Assets");
		case EPackageKind::Verse:					return TEXT("_Verse");
		case EPackageKind::Transient:				return TEXT("transient");
		case EPackageKind::Content:					return TEXT("content");
		default:									return TEXT("<none>");
		}
	}

	static EPackageKind GetPackageKind(const UObject* Object)
	{
		if (!Object)
		{
			return EPackageKind::None;
		}
		const UPackage* Package = Object->GetPackage();
		if (Package == GetTransientPackage())
		{
			return EPackageKind::Transient;
		}

		TStringBuilder<256> PackageName;
		Package->GetFName().AppendString(PackageName);
		const FStringView Name = PackageName.ToView();
		if (Name.StartsWith(TEXT("/Script/")))
		{
			return EPackageKind::Script;
		}
		if (Name.StartsWith(TEXT("/Temp/")) || Name.StartsWith(TEXT("/Engine/Transient")))
		{
			return EPackageKind::Transient;
		}
		if (Name.Contains(TEXT("/_Verse/VNI/")))
		{
			return EPackageKind::VerseNativeInterface;
		}
		if (Name.EndsWith(TEXT("/_Verse/Assets")) || Name.Contains(TEXT("/_Verse/Assets/")))
		{
			return EPackageKind::VerseAssets;
		}
		if (Name.EndsWith(TEXT("/_Verse")) || Name.Contains(TEXT("/_Verse/")))
		{
			return EPackageKind::Verse;
		}
		return EPackageKind::Content;
	}

	enum class EOwnerKind : uint8
	{
		ClassDefaultObject,
		Archetype,
		Instance,
	};

	static const TCHAR* LexToString(EOwnerKind Kind)
	{
		switch (Kind)
		{
		case EOwnerKind::ClassDefaultObject:	return TEXT("CDO");
		case EOwnerKind::Archetype:				return TEXT("archetype");
		default:								return TEXT("instance");
		}
	}

	static EOwnerKind GetOwnerKind(const UObject* Object)
	{
		const UObject* Outer = Object->GetOuter();
		if (Outer && Outer->IsTemplate(RF_ClassDefaultObject))
		{
			return EOwnerKind::ClassDefaultObject;
		}
		if (Outer && Outer->IsTemplate(RF_ArchetypeObject))
		{
			return EOwnerKind::Archetype;
		}
		return EOwnerKind::Instance;
	}

	struct FCensusKey
	{
		EPackageKind PackageKind = EPackageKind::None;
		EOwnerKind OwnerKind = EOwnerKind::Instance;
		EPackageKind ArchetypePackageKind = EPackageKind::None;
		bool bArchetypeIsClassDefault = false;

		bool operator==(const FCensusKey& Other) const
		{
			return PackageKind == Other.PackageKind
				&& OwnerKind == Other.OwnerKind
				&& ArchetypePackageKind == Other.ArchetypePackageKind
				&& bArchetypeIsClassDefault == Other.bArchetypeIsClassDefault;
		}

		friend uint32 GetTypeHash(const FCensusKey& Key)
		{
			return (uint32)Key.PackageKind | ((uint32)Key.OwnerKind << 8) | ((uint32)Key.ArchetypePackageKind << 16) | ((uint32)Key.bArchetypeIsClassDefault << 24);
		}
	};

	struct FCensusStats
	{
		int64 Count = 0;
		int64 Bytes = 0;
	};

	static void DumpPackageCensus(const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
	{
		const int32 MaxPackages = Args.IsEmpty() ? 20 : FCString::Atoi(*Args[0]);

		TArray<UObject*> Instances;
		GetLiveInstances(UVerseAssetPtr::StaticClass(), Instances);

		TMap<FCensusKey, FCensusStats> StatsByKey;
		TMap<const UPackage*, FCensusStats> StatsByPackage;
		FCensusStats Total;
		for (const UObject* Object : Instances)
		{
			const UObject* Archetype = Object->GetArchetype();

			FCensusKey Key;
			Key.PackageKind = GetPackageKind(Object);
			Key.OwnerKind = GetOwnerKind(Object);
			Key.ArchetypePackageKind = GetPackageKind(Archetype);
			Key.bArchetypeIsClassDefault = Archetype && Archetype->HasAnyFlags(RF_ClassDefaultObject);

			const int64 InstanceSize = Object->GetClass()->GetPropertiesSize();
			FCensusStats& KeyStats = StatsByKey.FindOrAdd(Key);
			++KeyStats.Count;
			KeyStats.Bytes += InstanceSize;
			FCensusStats& PackageStats = StatsByPackage.FindOrAdd(Object->GetPackage());
			++PackageStats.Count;
			PackageStats.Bytes += InstanceSize;
			++Total.Count;
			Total.Bytes += InstanceSize;
		}

		StatsByKey.ValueStableSort([](const FCensusStats& A, const FCensusStats& B) { return A.Bytes > B.Bytes; });
		StatsByPackage.ValueStableSort([](const FCensusStats& A, const FCensusStats& B) { return A.Bytes > B.Bytes; });

		Ar.Logf(TEXT("Verse asset package census (wrapper class defaults excluded): %lld live UVerseAssetPtr instances, %.2f MB, sizeof(UVerseAssetPtr) = %llu B."),
			Total.Count, Total.Bytes / (1024.0 * 1024.0), (uint64)sizeof(UVerseAssetPtr));
		Ar.Logf(TEXT("%-16s %-10s %-16s %-14s %10s %10s"), TEXT("Package"), TEXT("Owner"), TEXT("ArchetypePkg"), TEXT("Archetype"), TEXT("Count"), TEXT("KB"));
		for (const TPair<FCensusKey, FCensusStats>& Pair : StatsByKey)
		{
			Ar.Logf(TEXT("%-16s %-10s %-16s %-14s %10lld %10.1f"),
				LexToString(Pair.Key.PackageKind),
				LexToString(Pair.Key.OwnerKind),
				LexToString(Pair.Key.ArchetypePackageKind),
				Pair.Key.bArchetypeIsClassDefault ? TEXT("class default") : TEXT("other"),
				Pair.Value.Count,
				Pair.Value.Bytes / 1024.0);
		}

		Ar.Logf(TEXT("--- Top %d of %d packages by bytes ---"), FMath::Min(MaxPackages, StatsByPackage.Num()), StatsByPackage.Num());
		int32 NumListed = 0;
		for (const TPair<const UPackage*, FCensusStats>& Pair : StatsByPackage)
		{
			if (NumListed++ >= MaxPackages)
			{
				break;
			}
			Ar.Logf(TEXT("  %-16s %10lld %10.1f  %s"), LexToString(GetPackageKind(Pair.Key)), Pair.Value.Count, Pair.Value.Bytes / 1024.0, *Pair.Key->GetName());
		}
	}

	static bool CanPropertyHoldVerseAsset(const FProperty* Property, TMap<const UStruct*, bool>& CanHoldByStruct);

	static bool CanStructHoldVerseAsset(const UStruct* Struct, TMap<const UStruct*, bool>& CanHoldByStruct)
	{
		if (const bool* bCached = CanHoldByStruct.Find(Struct))
		{
			return *bCached;
		}
		CanHoldByStruct.Add(Struct, false);
		bool bCanHold = false;
		for (TFieldIterator<FProperty> It(Struct); It && !bCanHold; ++It)
		{
			bCanHold = CanPropertyHoldVerseAsset(*It, CanHoldByStruct);
		}
		CanHoldByStruct.Add(Struct, bCanHold);
		return bCanHold;
	}

	static bool CanPropertyHoldVerseAsset(const FProperty* Property, TMap<const UStruct*, bool>& CanHoldByStruct)
	{
		if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
		{
			const UClass* AssetClass = UVerseAssetPtr::StaticClass();
			const UClass* PropertyClass = ObjectProperty->PropertyClass;
			return PropertyClass && (PropertyClass->IsChildOf(AssetClass) || AssetClass->IsChildOf(PropertyClass));
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
		{
			return CanStructHoldVerseAsset(StructProperty->Struct, CanHoldByStruct);
		}
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Property))
		{
			return CanPropertyHoldVerseAsset(ArrayProperty->Inner, CanHoldByStruct);
		}
		if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
		{
			return CanPropertyHoldVerseAsset(SetProperty->ElementProp, CanHoldByStruct);
		}
		if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
		{
			return CanPropertyHoldVerseAsset(MapProperty->KeyProp, CanHoldByStruct) || CanPropertyHoldVerseAsset(MapProperty->ValueProp, CanHoldByStruct);
		}
		if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
		{
			return CanPropertyHoldVerseAsset(OptionalProperty->GetValueProperty(), CanHoldByStruct);
		}
		return false;
	}

	static EOwnerKind GetHolderKind(const UObject* Holder)
	{
		if (Holder->IsTemplate(RF_ClassDefaultObject))
		{
			return EOwnerKind::ClassDefaultObject;
		}
		if (Holder->IsTemplate(RF_ArchetypeObject))
		{
			return EOwnerKind::Archetype;
		}
		return EOwnerKind::Instance;
	}

	static const TCHAR* LexToString(UE::EReferenceValueType Type)
	{
		switch (Type)
		{
		case UE::EReferenceValueType::Owned:	return TEXT("Owned");
		case UE::EReferenceValueType::Internal:	return TEXT("Internal");
		default:								return TEXT("External");
		}
	}

	static int64 GetWrapperBytes(const TSet<const UObject*>& Wrappers)
	{
		int64 Bytes = 0;
		for (const UObject* Wrapper : Wrappers)
		{
			Bytes += Wrapper->GetClass()->GetPropertiesSize();
		}
		return Bytes;
	}

	struct FReferenceKey
	{
		EOwnerKind HolderKind = EOwnerKind::Instance;
		UE::EReferenceValueType ReferenceType = UE::EReferenceValueType::Owned;
		bool bInstanced = false;

		bool operator==(const FReferenceKey& Other) const
		{
			return HolderKind == Other.HolderKind && ReferenceType == Other.ReferenceType && bInstanced == Other.bInstanced;
		}

		friend uint32 GetTypeHash(const FReferenceKey& Key)
		{
			return (uint32)Key.HolderKind | ((uint32)Key.ReferenceType << 8) | ((uint32)Key.bInstanced << 16);
		}
	};

	static void DumpReferenceCensus(const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
	{
		FString ClassFilter;
		int32 MaxClasses = 20;
		for (const FString& Arg : Args)
		{
			if (Arg.IsNumeric())
			{
				MaxClasses = FCString::Atoi(*Arg);
			}
			else
			{
				ClassFilter = Arg;
			}
		}

		struct FReferenceStats
		{
			TSet<const UObject*> Wrappers;
			int64 Count = 0;
			int64 VerseAssetsArchetypeCount = 0;
		};
		struct FHolderClassStats
		{
			TSet<const UObject*> Wrappers;
			int64 Holders = 0;
			int64 Count = 0;
			int64 CountsByType[3] = {};
		};
		struct FAliasCandidate
		{
			const UObject* Holder;
			const UObject* Wrapper;
			FString PropertyPath;
			UE::EReferenceValueType ReferenceType;
		};

		TMap<const UStruct*, bool> CanHoldByStruct;
		TMap<const UClass*, bool> VisitByClass;
		TMap<FReferenceKey, FReferenceStats> StatsByKey;
		TMap<const UClass*, FHolderClassStats> StatsByClass;
		TArray<FAliasCandidate> AliasCandidates;
		TSet<const UObject*> AllWrappers;
		int64 NumHolders = 0;
		int64 NumReferences = 0;
		int64 NumUnresolved = 0;
		int64 NumAliasCandidates = 0;
		constexpr int32 MaxAliasRows = 40;

		for (TObjectIterator<UObject> It(RF_NoFlags, EInternalObjectFlags::Garbage); It; ++It)
		{
			const UObject* Holder = *It;
			const UClass* HolderClass = Holder->GetClass();
			bool* bVisit = VisitByClass.Find(HolderClass);
			if (!bVisit)
			{
				const bool bMatchesFilter = ClassFilter.IsEmpty() || HolderClass->GetName().Contains(ClassFilter);
				bVisit = &VisitByClass.Add(HolderClass, bMatchesFilter && CanStructHoldVerseAsset(HolderClass, CanHoldByStruct));
			}
			if (!*bVisit)
			{
				continue;
			}

			const EOwnerKind HolderKind = GetHolderKind(Holder);
			FHolderClassStats* ClassStats = nullptr;
			for (TPropertyValueIterator<FProperty> ValueIt(HolderClass, Holder); ValueIt; ++ValueIt)
			{
				const FProperty* Property = ValueIt.Key();
				if (!CanPropertyHoldVerseAsset(Property, CanHoldByStruct))
				{
					ValueIt.SkipRecursiveProperty();
					continue;
				}
				const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
				if (!ObjectProperty)
				{
					continue;
				}
				const TObjectPtr<UObject>& Value = ObjectProperty->GetObjectPtrPropertyValueRef(ValueIt.Value());
				if (!Value.IsResolved())
				{
					++NumUnresolved;
					continue;
				}
				const UVerseAssetPtr* Wrapper = Cast<UVerseAssetPtr>(Value.Get());
				if (!Wrapper)
				{
					continue;
				}

				FReferenceKey Key;
				Key.HolderKind = HolderKind;
				Key.ReferenceType = UE::GetReferenceValueType(Holder, Wrapper);
				Key.bInstanced = Property->HasAnyPropertyFlags(CPF_InstancedReference);

				FReferenceStats& Stats = StatsByKey.FindOrAdd(Key);
				++Stats.Count;
				Stats.Wrappers.Add(Wrapper);
				Stats.VerseAssetsArchetypeCount += GetPackageKind(Wrapper->GetArchetype()) == EPackageKind::VerseAssets;

				if (!ClassStats)
				{
					ClassStats = &StatsByClass.FindOrAdd(HolderClass);
					++ClassStats->Holders;
					++NumHolders;
				}
				++ClassStats->Count;
				++ClassStats->CountsByType[(int32)Key.ReferenceType];
				ClassStats->Wrappers.Add(Wrapper);

				AllWrappers.Add(Wrapper);
				++NumReferences;

				if (Key.bInstanced && Key.ReferenceType != UE::EReferenceValueType::Owned && NumAliasCandidates++ < MaxAliasRows)
				{
					AliasCandidates.Add({ Holder, Wrapper, ValueIt.GetPropertyPathDebugString(), Key.ReferenceType });
				}
			}
		}

		TArray<UObject*> LiveWrappers;
		GetLiveInstances(UVerseAssetPtr::StaticClass(), LiveWrappers);
		int32 NumLiveWrappersReferenced = 0;
		for (const UObject* Wrapper : LiveWrappers)
		{
			NumLiveWrappersReferenced += AllWrappers.Contains(Wrapper);
		}

		int32 NumCandidateClasses = 0;
		for (const TPair<const UClass*, bool>& Pair : VisitByClass)
		{
			NumCandidateClasses += Pair.Value;
		}

		StatsByKey.KeyStableSort([](const FReferenceKey& A, const FReferenceKey& B)
		{
			if (A.HolderKind != B.HolderKind)
			{
				return A.HolderKind < B.HolderKind;
			}
			if (A.ReferenceType != B.ReferenceType)
			{
				return A.ReferenceType < B.ReferenceType;
			}
			return A.bInstanced < B.bInstanced;
		});
		StatsByClass.ValueStableSort([](const FHolderClassStats& A, const FHolderClassStats& B) { return A.Count > B.Count; });

		Ar.Logf(TEXT("Verse asset reference census. Holder class filter '%s'. %d of %d live classes can hold a UVerseAssetPtr in a strong object property; %lld holders with references."),
			*ClassFilter, NumCandidateClasses, VisitByClass.Num(), NumHolders);
		Ar.Logf(TEXT("  %lld references to %d distinct wrappers; %d of %d live wrappers (CDOs excluded) are referenced; %lld unresolved object handles skipped."),
			NumReferences, AllWrappers.Num(), NumLiveWrappersReferenced, LiveWrappers.Num(), NumUnresolved);
		Ar.Logf(TEXT("  Not covered: references held only in VerseVM cells, not in UObject properties."));
		Ar.Logf(TEXT("%-10s %-9s %-9s %10s %10s %10s %14s"), TEXT("Holder"), TEXT("RefType"), TEXT("Instanced"), TEXT("Refs"), TEXT("Wrappers"), TEXT("KB"), TEXT("ArchetypeInVA"));
		for (const TPair<FReferenceKey, FReferenceStats>& Pair : StatsByKey)
		{
			Ar.Logf(TEXT("%-10s %-9s %-9s %10lld %10d %10.1f %14lld"),
				LexToString(Pair.Key.HolderKind),
				LexToString(Pair.Key.ReferenceType),
				Pair.Key.bInstanced ? TEXT("yes") : TEXT("no"),
				Pair.Value.Count,
				Pair.Value.Wrappers.Num(),
				GetWrapperBytes(Pair.Value.Wrappers) / 1024.0,
				Pair.Value.VerseAssetsArchetypeCount);
		}

		// Generated asset class names can be long, so the column fits the longest listed name.
		int32 ClassColumnWidth = 48;
		int32 NumListed = 0;
		for (const TPair<const UClass*, FHolderClassStats>& Pair : StatsByClass)
		{
			if (NumListed++ >= MaxClasses)
			{
				break;
			}
			ClassColumnWidth = FMath::Max(ClassColumnWidth, Pair.Key->GetName().Len());
		}

		Ar.Logf(TEXT("--- Top %d of %d holder classes by references ---"), FMath::Min(MaxClasses, StatsByClass.Num()), StatsByClass.Num());
		Ar.Logf(TEXT("%s %10s %10s %10s %10s %10s %10s %10s"),
			*FString(TEXT("HolderClass")).RightPad(ClassColumnWidth), TEXT("Holders"), TEXT("Refs"), TEXT("Owned"), TEXT("Internal"), TEXT("External"), TEXT("Wrappers"), TEXT("KB"));
		NumListed = 0;
		for (const TPair<const UClass*, FHolderClassStats>& Pair : StatsByClass)
		{
			if (NumListed++ >= MaxClasses)
			{
				break;
			}
			Ar.Logf(TEXT("%s %10lld %10lld %10lld %10lld %10lld %10d %10.1f"),
				*Pair.Key->GetName().RightPad(ClassColumnWidth), Pair.Value.Holders, Pair.Value.Count,
				Pair.Value.CountsByType[(int32)UE::EReferenceValueType::Owned],
				Pair.Value.CountsByType[(int32)UE::EReferenceValueType::Internal],
				Pair.Value.CountsByType[(int32)UE::EReferenceValueType::External],
				Pair.Value.Wrappers.Num(), GetWrapperBytes(Pair.Value.Wrappers) / 1024.0);
		}

		Ar.Logf(TEXT("--- %lld instanced references that are not Owned (alias candidates), first %d ---"), NumAliasCandidates, AliasCandidates.Num());
		for (const FAliasCandidate& Candidate : AliasCandidates)
		{
			Ar.Logf(TEXT("  %-8s %-9s %s : %s -> %s"),
				LexToString(Candidate.ReferenceType), LexToString(GetHolderKind(Candidate.Holder)),
				*Candidate.Holder->GetPathName(), *Candidate.PropertyPath, *Candidate.Wrapper->GetPathName());
		}
	}

	static float AutoDumpSeconds = 0.0f;

	struct FAutoDumpState
	{
		FTSTicker::FDelegateHandle TickerHandle;
		double LastDumpTime = 0.0;
		bool bDumpedTypeSizes = false;
	};
	static FAutoDumpState AutoDumpState;

	static UWorld* FindGameWorld()
	{
		UWorld* GameWorld = nullptr;
		if (GEngine)
		{
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (UWorld* World = Context.World(); World && World->IsGameWorld())
				{
					GameWorld = World;
				}
			}
		}
		return GameWorld;
	}

	static bool TickAutoDump(float DeltaTime)
	{
		const double Now = FPlatformTime::Seconds();
		if (AutoDumpState.LastDumpTime > 0.0 && Now - AutoDumpState.LastDumpTime < AutoDumpSeconds)
		{
			return true;
		}
		AutoDumpState.LastDumpTime = Now;

		UWorld* World = FindGameWorld();
		const TArray<FString> NoArgs;
		if (!AutoDumpState.bDumpedTypeSizes)
		{
			AutoDumpState.bDumpedTypeSizes = true;
			DumpTypeSizes(NoArgs, World, *GLog);
		}
		GLog->Logf(TEXT("Verse.Assets.AutoDumpSeconds: dump at %.1f s, world=%s"), Now, World ? *World->GetPathName() : TEXT("<none>"));
		DumpLiveInstanceCounts(NoArgs, World, *GLog);
		DumpPackageCensus(NoArgs, World, *GLog);
		return true;
	}

	static void UpdateAutoDumpTicker()
	{
		if (AutoDumpSeconds > 0.0f)
		{
			if (!AutoDumpState.TickerHandle.IsValid())
			{
				AutoDumpState.TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickAutoDump));
			}
		}
		else if (AutoDumpState.TickerHandle.IsValid())
		{
			FTSTicker::RemoveTicker(AutoDumpState.TickerHandle);
			AutoDumpState.TickerHandle.Reset();
			AutoDumpState.LastDumpTime = 0.0;
		}
	}

	static FAutoConsoleCommandWithWorldArgsAndOutputDevice VerseAssetsDumpTypeSizesCommand(
		TEXT("Verse.Assets.DumpTypeSizes"),
		TEXT("Logs the size of UVerseAssetPtr and of each of its subclasses, and the reflected layout of UVerseAssetPtr."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DumpTypeSizes));

	static FAutoConsoleCommandWithWorldArgsAndOutputDevice VerseAssetsDumpLiveInstanceCountsCommand(
		TEXT("Verse.Assets.DumpLiveInstanceCounts"),
		TEXT("Logs the number and total size of live UVerseAssetPtr instances per class, overall and in the world holding most of them."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DumpLiveInstanceCounts));

	static FAutoConsoleCommandWithWorldArgsAndOutputDevice VerseAssetsDumpRedundantReferencesCommand(
		TEXT("Verse.Assets.DumpRedundantReferences"),
		TEXT("Groups live UVerseAssetPtr instances by class and asset path and logs the groups with more than one instance."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DumpRedundantReferences));

	static FAutoConsoleCommandWithWorldArgsAndOutputDevice VerseAssetsDumpMaterialCustomizationCommand(
		TEXT("Verse.Assets.DumpMaterialCustomization"),
		TEXT("Like Verse.Assets.DumpRedundantReferences for verse::material, split by whether each instance has its own MID."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DumpMaterialCustomization));

	static FAutoConsoleCommandWithWorldArgsAndOutputDevice VerseAssetsDumpArchetypeChainCommand(
		TEXT("Verse.Assets.DumpArchetypeChain"),
		TEXT("<substring>: for live UVerseAssetPtr instances whose asset path contains the substring, logs the packages of their archetype chains."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DumpArchetypeChain));

	static FAutoConsoleCommandWithWorldArgsAndOutputDevice VerseAssetsDumpPackageCensusCommand(
		TEXT("Verse.Assets.DumpPackageCensus"),
		TEXT("[MaxPackages=20]: groups live UVerseAssetPtr instances by package kind, owner kind (CDO, archetype, instance) and archetype package kind, and logs the packages holding the most bytes."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DumpPackageCensus));

	static FAutoConsoleCommandWithWorldArgsAndOutputDevice VerseAssetsDumpReferenceCensusCommand(
		TEXT("Verse.Assets.DumpReferenceCensus"),
		TEXT("[HolderClassSubstring] [MaxClasses=20]: counts strong object property references from live objects to UVerseAssetPtr instances by holder kind, reference type (Owned, Internal, External) and instanced, and lists instanced references that are not Owned."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&DumpReferenceCensus));

	static FAutoConsoleVariableRef CVarVerseAssetsAutoDumpSeconds(
		TEXT("Verse.Assets.AutoDumpSeconds"),
		AutoDumpSeconds,
		TEXT("When > 0, runs Verse.Assets.DumpTypeSizes once, and Verse.Assets.DumpLiveInstanceCounts and Verse.Assets.DumpPackageCensus every N seconds. 0 = off."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable*) { UpdateAutoDumpTicker(); }));

	static FDelayedAutoRegisterHelper VerseAssetsAutoDumpRegistration(EDelayedRegisterRunPhase::EndOfEngineInit, &UpdateAutoDumpTicker);
}

#endif // !UE_BUILD_SHIPPING
