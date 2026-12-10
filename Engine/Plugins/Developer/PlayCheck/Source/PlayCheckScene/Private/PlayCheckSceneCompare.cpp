// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneCompare.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameStateBase.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "PlayCheckSceneEffects.h"
#include "PlayCheckSceneShared.h"
#include "PlayCheckSceneSnapshot.h"

namespace UE::PlayCheckScene
{
using namespace UE::PlayCheckScene::Private;

namespace
{
	// Most classes a world's counts name.
	constexpr int32 MaxComparedClasses = 50;

	FPlayCheckSceneTime TimeOf(const UWorld& World)
	{
		FPlayCheckSceneTime Time;
		Time.Frame = static_cast<int64>(GFrameCounter);
		Time.WorldTimeMs = FMath::RoundToInt64(World.GetTimeSeconds() * 1000.0);
		if (const AGameStateBase* const GameState = World.GetGameState())
		{
			Time.ServerWorldTimeMs = FMath::RoundToInt64(GameState->GetServerWorldTimeSeconds() * 1000.0);
		}
		return Time;
	}

	// Text with every UEDPIE_<N>_ taken out: an object path names its own world's copy of a level or asset, so two
	// worlds' references to the same placed actor differ only there.
	FString WithoutPIEPrefixes(const FString& Text)
	{
		static const FString Prefix = FString(PLAYWORLD_PACKAGE_PREFIX) + TEXT("_");
		if (!Text.Contains(Prefix, ESearchCase::CaseSensitive))
		{
			return Text;
		}
		FString Out;
		Out.Reserve(Text.Len());
		for (int32 At = 0; At < Text.Len();)
		{
			if (FCString::Strncmp(*Text + At, *Prefix, Prefix.Len()) == 0)
			{
				int32 End = At + Prefix.Len();
				while (End < Text.Len() && FChar::IsDigit(Text[End]))
				{
					++End;
				}
				if (End > At + Prefix.Len() && End < Text.Len() && Text[End] == TEXT('_'))
				{
					At = End + 1;
					continue;
				}
			}
			Out.AppendChar(Text[At++]);
		}
		return Out;
	}

	/**
	 * What ties one actor's copies in several worlds together. A level-placed actor keeps its name in every world's
	 * copy of the level; a spawned replicated one has the id the server gave it; anything else is its own world's.
	 */
	FString CompareKey(const UWorld& World, const FString& WorldSpec, const AActor& Actor)
	{
		if (Actor.IsNetStartupActor())
		{
			return FString::Printf(TEXT("level:%s.%s"), *PackageNameWithoutPIEPrefix(Actor), *Actor.GetName());
		}
		const FString NetId = NetGuidString(World, Actor);
		if (!NetId.IsEmpty())
		{
			return TEXT("net:") + NetId;
		}
		// Names are unique within a level, not a world: the level keeps two of one name in different levels apart.
		return FString::Printf(TEXT("local:%s/%s.%s"), *WorldSpec, *PackageNameWithoutPIEPrefix(Actor), *Actor.GetName());
	}

	TArray<UWorld*> PlayWorlds()
	{
		TArray<UWorld*> Worlds;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* const World = Context.World();
			if (World != nullptr && (Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game))
			{
				Worlds.Add(World);
			}
		}
		return Worlds;
	}

	struct FCollected
	{
		FPlayCheckSceneCompareActor Actor;
		FString SortName;
	};
}

TValueOrError<FPlayCheckSceneCollectionValues, FString> ReadMaterialCollection(UWorld& World, const FString& CollectionPath)
{
	const FString Path = CollectionPath.TrimStartAndEnd();
	const UMaterialParameterCollection* const Collection = Path.IsEmpty() ? nullptr : LoadObject<UMaterialParameterCollection>(nullptr, *Path);
	if (Collection == nullptr)
	{
		return MakeError(FString::Printf(TEXT("No material parameter collection at '%s'; give its asset path, such as /Game/UI/MPC_TeamColours."), *Path));
	}
	// Every world makes an instance of each loaded collection as it starts; this makes one only for a collection the
	// world has never loaded, which then reads its defaults.
	const UMaterialParameterCollectionInstance* const Instance = World.GetParameterCollectionInstance(Collection);
	FPlayCheckSceneCollectionValues Values;
	Values.Collection = Collection->GetPathName();
	Values.World = MakeWorldInfo(World);
	Values.Time = TimeOf(World);
	// Its own parameters and those it inherits from its base collections, each with its default here: a derived
	// collection can override a base one's. The instance answers with a value set on it, else the parameter's own
	// default, which for an overridden base parameter is not this collection's: that is taken as unset.
	TArray<FName> Names;
	Collection->GetParameterNames(Names, /*bVectorParameters=*/false);
	for (const FName Name : Names)
	{
		const FCollectionScalarParameter* const Parameter = Collection->GetScalarParameterByName(Name);
		bool bFound = false;
		const float Default = Collection->GetScalarParameterDefaultValue(Name, bFound);
		float Value = Default;
		if (Instance != nullptr && Parameter != nullptr && Instance->GetScalarParameterValue(*Parameter, Value) && Value == Parameter->DefaultValue)
		{
			Value = Default;
		}
		FPlayCheckSceneCollectionParameter& Out = Values.Parameters.AddDefaulted_GetRef();
		Out.Name = Name.ToString();
		Out.Type = TEXT("Scalar");
		Out.Value = FString::SanitizeFloat(Value);
		Out.Default = FString::SanitizeFloat(Default);
		Out.bChanged = Value != Default;
	}
	Names.Reset();
	Collection->GetParameterNames(Names, /*bVectorParameters=*/true);
	for (const FName Name : Names)
	{
		const FCollectionVectorParameter* const Parameter = Collection->GetVectorParameterByName(Name);
		bool bFound = false;
		const FLinearColor Default = Collection->GetVectorParameterDefaultValue(Name, bFound);
		FLinearColor Value = Default;
		if (Instance != nullptr && Parameter != nullptr && Instance->GetVectorParameterValue(*Parameter, Value) && Value == Parameter->DefaultValue)
		{
			Value = Default;
		}
		FPlayCheckSceneCollectionParameter& Out = Values.Parameters.AddDefaulted_GetRef();
		Out.Name = Name.ToString();
		Out.Type = TEXT("Vector");
		Out.Value = Value.ToString();
		Out.Default = Default.ToString();
		Out.bChanged = Value != Default;
	}
	return MakeValue(MoveTemp(Values));
}

TValueOrError<FPlayCheckSceneComparison, FString> CompareWorlds(const FPlayCheckSceneCompareQuery& Query)
{
	const double StartSeconds = FPlatformTime::Seconds();
	check(GEngine);
	if (Query.MaxActors <= 0 || Query.MaxActors > MaxActorsCeiling)
	{
		return MakeError(FString::Printf(TEXT("MaxActors must be in 1..%d, got %d."), MaxActorsCeiling, Query.MaxActors));
	}
	TArray<UWorld*> Worlds;
	if (Query.Worlds.IsEmpty())
	{
		Worlds = PlayWorlds();
		if (Worlds.IsEmpty())
		{
			return MakeError(FString(TEXT("No play world to compare: start Play In Editor (with clients, for per-machine state) or name the Worlds.")));
		}
	}
	for (const FString& Spec : Query.Worlds)
	{
		TValueOrError<UWorld*, FString> World = ResolveWorld(Spec);
		if (World.HasError())
		{
			return MakeError(World.StealError());
		}
		Worlds.AddUnique(World.GetValue());
	}

	FPlayCheckSceneComparison Comparison;
	Comparison.Query = Query;
	Comparison.Time = TimeOf(*Worlds[0]);
	for (const UWorld* const World : Worlds)
	{
		Comparison.Worlds.Add(MakeWorldInfo(*World));
	}

	const FActorFilter Filter(Query.Classes, Query.Tags, Query.NamePattern, Query.bIncludeEnvironment);
	FPropertyReader Properties(Query.Properties);
	TMap<FString, FCollected> ByKey;
	TArray<FString> KeyOrder;
	// Every world's full counts, compared before each is cut to its most common classes for the result.
	TArray<TMap<FString, int32>> FullClassCounts;
	TArray<TMap<FString, int32>> EffectCountsByPath;
	TSet<FString> EffectPaths;
	for (int32 WorldIndex = 0; WorldIndex < Worlds.Num(); ++WorldIndex)
	{
		UWorld& World = *Worlds[WorldIndex];
		const FString& Spec = Comparison.Worlds[WorldIndex].Spec;
		FPlayCheckSceneCompareWorldCounts& Counts = Comparison.Counts.AddDefaulted_GetRef();
		Counts.World = Spec;
		for (TActorIterator<AActor> It(&World); It; ++It)
		{
			const AActor* const Actor = *It;
			if (Actor->IsEditorOnly() || Actor->GetRootComponent() == nullptr)
			{
				continue;
			}
			const EPlayCheckSceneKind Kind = ClassifyKind(*Actor);
			bool bSkippedAsEnvironment = false;
			if (!Filter.Matches(*Actor, Kind, bSkippedAsEnvironment))
			{
				continue;
			}
			const FString ClassName = ClassDisplayName(*Actor->GetClass());
			++Counts.Actors;
			++Counts.ByClass.FindOrAdd(ClassName);

			const FString Key = CompareKey(World, Spec, *Actor);
			FCollected* Collected = ByKey.Find(Key);
			if (Collected == nullptr)
			{
				Collected = &ByKey.Add(Key);
				KeyOrder.Add(Key);
				Collected->Actor.Key = Key;
				Collected->Actor.Class = ClassName;
				Collected->Actor.Kind = Kind;
				Collected->SortName = Actor->GetActorNameOrLabel();
			}
			FPlayCheckSceneCompareEntry& Entry = Collected->Actor.Entries.AddDefaulted_GetRef();
			Entry.World = Spec;
			Entry.Name = Actor->GetActorNameOrLabel();
			Entry.Id = ObjectIdIfDifferent(*Actor, Entry.Name);
			Entry.Location = Whole(Actor->GetActorLocation());
			Entry.Role = Actor->GetLocalRole();
			for (int32 Property = 0; Property < Properties.Num(); ++Property)
			{
				if (TOptional<FString> Value = Properties.Read(*Actor, Property))
				{
					if (!Entry.Properties.IsSet())
					{
						Entry.Properties.Emplace();
					}
					Entry.Properties->Add(Properties.GetPaths()[Property], MoveTemp(Value.GetValue()));
				}
			}
		}
		Counts.ByClass.KeySort(TLess<FString>());
		FullClassCounts.Add(Counts.ByClass);
		if (Counts.ByClass.Num() > MaxComparedClasses)
		{
			Counts.ByClass.ValueSort([](const int32 A, const int32 B) { return A > B; });
			int32 Other = 0;
			int32 Index = 0;
			for (auto CountIt = Counts.ByClass.CreateIterator(); CountIt; ++CountIt, ++Index)
			{
				if (Index >= MaxComparedClasses)
				{
					Other += CountIt.Value();
					CountIt.RemoveCurrent();
				}
			}
			Counts.ByClass.Add(TEXT("other"), Other);
		}
		if (Query.bIncludeEffects)
		{
			const TMap<FString, int32>& ByPath = EffectCountsByPath.Add_GetRef(CountPlayingEffectsByPath(World, FNamePattern(Query.EffectPattern)));
			for (const TPair<FString, int32>& Pair : ByPath)
			{
				EffectPaths.Add(Pair.Key);
			}
		}
	}
	// Keyed by name unless different assets share it, in one world or across them.
	for (int32 WorldIndex = 0; WorldIndex < EffectCountsByPath.Num(); ++WorldIndex)
	{
		Comparison.Counts[WorldIndex].EffectsByAsset = CountsByAsset(EffectCountsByPath[WorldIndex], EffectPaths);
	}

	// What differs: an actor some world lacks, a property whose value is not the same everywhere it is read.
	FPlayCheckSceneCompareStats& Stats = Comparison.Stats;
	TArray<FCollected*> Collected;
	Collected.Reserve(KeyOrder.Num());
	for (const FString& Key : KeyOrder)
	{
		FCollected& Item = ByKey[Key];
		FPlayCheckSceneCompareActor& Actor = Item.Actor;
		for (const FPlayCheckSceneWorldInfo& World : Comparison.Worlds)
		{
			if (!Actor.Entries.ContainsByPredicate([&World](const FPlayCheckSceneCompareEntry& Entry) { return Entry.World == World.Spec; }))
			{
				Actor.MissingFrom.Add(World.Spec);
			}
		}
		for (const FString& Path : Properties.GetPaths())
		{
			const FString* First = nullptr;
			bool bDiffers = false;
			bool bAnyMissing = false;
			for (const FPlayCheckSceneCompareEntry& Entry : Actor.Entries)
			{
				const FString* const Value = Entry.Properties.IsSet() ? Entry.Properties->Find(Path) : nullptr;
				if (Value == nullptr)
				{
					bAnyMissing = true;
				}
				else if (First == nullptr)
				{
					First = Value;
				}
				else if (!Value->Equals(*First, ESearchCase::CaseSensitive) && !WithoutPIEPrefixes(*Value).Equals(WithoutPIEPrefixes(*First), ESearchCase::CaseSensitive))
				{
					bDiffers = true;
				}
			}
			if (bDiffers || (bAnyMissing && First != nullptr))
			{
				Actor.DifferingProperties.Add(Path);
			}
		}
		Actor.bDiffers = !Actor.MissingFrom.IsEmpty() || !Actor.DifferingProperties.IsEmpty();
		Stats.MissingSomewhere += Actor.MissingFrom.IsEmpty() ? 0 : 1;
		Stats.ValuesDiffer += Actor.DifferingProperties.IsEmpty() ? 0 : 1;
		Stats.Same += Actor.bDiffers ? 0 : 1;
		Collected.Add(&Item);
	}
	Stats.Actors = Collected.Num();
	if (Properties.Num() > 0)
	{
		Stats.PropertiesNotFound = Properties.NotFound();
	}
	Collected.Sort([](const FCollected& A, const FCollected& B)
	{
		// Values that differ on a shared actor first: that is a replication or presentation bug. Then actors some world
		// lacks, then the rest, each by class and name.
		const bool bValuesA = !A.Actor.DifferingProperties.IsEmpty();
		const bool bValuesB = !B.Actor.DifferingProperties.IsEmpty();
		if (bValuesA != bValuesB) { return bValuesA; }
		if (A.Actor.bDiffers != B.Actor.bDiffers) { return A.Actor.bDiffers; }
		if (A.Actor.Class != B.Actor.Class) { return A.Actor.Class < B.Actor.Class; }
		return A.SortName < B.SortName;
	});
	for (const FCollected* const Item : Collected)
	{
		if (Query.bOnlyDifferences && !Item->Actor.bDiffers)
		{
			continue;
		}
		if (Comparison.Actors.Num() >= Query.MaxActors)
		{
			Stats.bTruncated = true;
			break;
		}
		Comparison.Actors.Add(Item->Actor);
	}
	Stats.Returned = Comparison.Actors.Num();

	// Counts that differ between worlds, by class and by effect asset; a dedicated server renders nothing, so its
	// effect counts would always differ and are left out.
	TSet<FString> Classes;
	TSet<FString> Assets;
	for (const TMap<FString, int32>& ByClass : FullClassCounts)
	{
		for (const TPair<FString, int32>& Pair : ByClass)
		{
			Classes.Add(Pair.Key);
		}
	}
	for (const FPlayCheckSceneCompareWorldCounts& Counts : Comparison.Counts)
	{
		if (Counts.EffectsByAsset.IsSet())
		{
			for (const TPair<FString, int32>& Pair : Counts.EffectsByAsset.GetValue())
			{
				Assets.Add(Pair.Key);
			}
		}
	}
	for (const FString& Class : Classes)
	{
		TSet<int32> Seen;
		for (const TMap<FString, int32>& ByClass : FullClassCounts)
		{
			const int32* const Count = ByClass.Find(Class);
			Seen.Add(Count != nullptr ? *Count : 0);
		}
		if (Seen.Num() > 1)
		{
			Comparison.ClassCountsDiffer.Add(Class);
		}
	}
	Comparison.ClassCountsDiffer.Sort();
	if (Query.bIncludeEffects)
	{
		TArray<FString>& Differ = Comparison.EffectCountsDiffer.Emplace();
		for (const FString& Asset : Assets)
		{
			TSet<int32> Seen;
			for (int32 WorldIndex = 0; WorldIndex < Worlds.Num(); ++WorldIndex)
			{
				if (Worlds[WorldIndex]->GetNetMode() == NM_DedicatedServer)
				{
					continue;
				}
				const int32* const Count = Comparison.Counts[WorldIndex].EffectsByAsset->Find(Asset);
				Seen.Add(Count != nullptr ? *Count : 0);
			}
			if (Seen.Num() > 1)
			{
				Differ.Add(Asset);
			}
		}
		Differ.Sort();
	}

	if (!Query.Collections.IsEmpty())
	{
		TArray<FPlayCheckSceneCompareCollectionParameter>& Rows = Comparison.Collections.Emplace();
		for (const FString& Path : Query.Collections)
		{
			const int32 FirstRow = Rows.Num();
			for (int32 WorldIndex = 0; WorldIndex < Worlds.Num(); ++WorldIndex)
			{
				TValueOrError<FPlayCheckSceneCollectionValues, FString> Values = ReadMaterialCollection(*Worlds[WorldIndex], Path);
				if (Values.HasError())
				{
					return MakeError(Values.StealError());
				}
				for (const FPlayCheckSceneCollectionParameter& Parameter : Values.GetValue().Parameters)
				{
					FPlayCheckSceneCompareCollectionParameter* Row = nullptr;
					for (int32 RowIndex = FirstRow; RowIndex < Rows.Num(); ++RowIndex)
					{
						if (Rows[RowIndex].Parameter == Parameter.Name && Rows[RowIndex].Type == Parameter.Type)
						{
							Row = &Rows[RowIndex];
							break;
						}
					}
					if (Row == nullptr)
					{
						Row = &Rows.AddDefaulted_GetRef();
						Row->Collection = Values.GetValue().Collection;
						Row->Parameter = Parameter.Name;
						Row->Type = Parameter.Type;
					}
					Row->Values.Add(Comparison.Worlds[WorldIndex].Spec, Parameter.Value);
				}
			}
			for (int32 RowIndex = FirstRow; RowIndex < Rows.Num(); ++RowIndex)
			{
				TSet<FString> Seen;
				for (const TPair<FString, FString>& Pair : Rows[RowIndex].Values)
				{
					Seen.Add(Pair.Value);
				}
				Rows[RowIndex].bDiffers = Seen.Num() > 1;
			}
		}
	}
	Stats.TotalUs = FMath::RoundToInt32((FPlatformTime::Seconds() - StartSeconds) * 1.0e6);
	return MakeValue(MoveTemp(Comparison));
}
}
