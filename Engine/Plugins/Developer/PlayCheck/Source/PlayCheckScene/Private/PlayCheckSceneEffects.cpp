// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneEffects.h"
#include "Engine/World.h"
#include "FXSystemAsset.h"
#include "FXSystemComponent.h"
#include "GameFramework/WorldSettings.h"
#include "UObject/UObjectIterator.h"

namespace UE::PlayCheckScene::Private
{
namespace
{
	// Niagara's cull proxy stands in for culled effects: registered, activated and paused at the world origin, it plays
	// nothing of its own. Matched by class name so this needs no Niagara dependency.
	bool IsCullProxy(const UFXSystemComponent& Effect)
	{
		static const FName CullProxyClass(TEXT("NiagaraCullProxyComponent"));
		for (const UClass* Class = Effect.GetClass(); Class != nullptr; Class = Class->GetSuperClass())
		{
			if (Class->GetFName() == CullProxyClass)
			{
				return true;
			}
		}
		return false;
	}
}

void ForEachPlayingEffect(const UWorld& World, const TFunctionRef<void(const UFXSystemComponent&)> Visit)
{
	// Every effect component in the process, whatever its outer: an actor's for one attached or placed, the world's for
	// one spawned at a location, WorldSettings' for a pooled one. Idle pooled components are inactive, and templates
	// have no world, so both drop out.
	for (TObjectIterator<UFXSystemComponent> It(EObjectIteratorFlags::None); It; ++It)
	{
		const UFXSystemComponent* const Effect = *It;
		if (IsValid(Effect) && Effect->IsRegistered() && Effect->IsActive() && Effect->GetWorld() == &World && !IsCullProxy(*Effect))
		{
			Visit(*Effect);
		}
	}
}

FString EffectAssetName(const UFXSystemComponent& Effect)
{
	const UObject* const Asset = Effect.GetFXSystemAsset();
	return Asset != nullptr ? Asset->GetName() : FString(TEXT("None"));
}

FString EffectAssetPath(const UFXSystemComponent& Effect)
{
	const UObject* const Asset = Effect.GetFXSystemAsset();
	return Asset != nullptr ? Asset->GetPathName() : FString();
}

FString AssetNameOfPath(const FString& Path)
{
	if (Path.IsEmpty())
	{
		return FString(TEXT("None"));
	}
	int32 Dot = INDEX_NONE;
	int32 Colon = INDEX_NONE;
	Path.FindLastChar(TEXT('.'), Dot);
	Path.FindLastChar(TEXT(':'), Colon);
	const int32 At = FMath::Max(Dot, Colon);
	return At == INDEX_NONE ? Path : Path.Mid(At + 1);
}

TMap<FString, int32> CountsByAsset(const TMap<FString, int32>& CountsByPath, const TSet<FString>& AllPaths)
{
	TMap<FString, int32> PathsPerName;
	for (const FString& Path : AllPaths)
	{
		++PathsPerName.FindOrAdd(AssetNameOfPath(Path));
	}
	TMap<FString, int32> Counts;
	for (const TPair<FString, int32>& Pair : CountsByPath)
	{
		const FString Name = AssetNameOfPath(Pair.Key);
		Counts.FindOrAdd(PathsPerName.FindRef(Name) > 1 ? Pair.Key : Name) += Pair.Value;
	}
	Counts.KeySort(TLess<FString>());
	return Counts;
}

TMap<FString, int32> CountPlayingEffectsByPath(const UWorld& World, const FNamePattern& Pattern)
{
	TMap<FString, int32> Counts;
	ForEachPlayingEffect(World, [&](const UFXSystemComponent& Effect)
	{
		if (Pattern.IsEmpty() || Pattern.Matches(EffectAssetName(Effect)))
		{
			++Counts.FindOrAdd(EffectAssetPath(Effect));
		}
	});
	return Counts;
}

const AActor* EffectOwner(const UFXSystemComponent& Effect)
{
	// A pooled component is outered to WorldSettings for its whole life, attached or not, so its owner says nothing.
	const AActor* Owner = Effect.GetOwner();
	if ((Owner == nullptr || Owner->IsA<AWorldSettings>()) && Effect.GetAttachParent() != nullptr)
	{
		Owner = Effect.GetAttachParent()->GetOwner();
	}
	return Owner != nullptr && !Owner->IsA<AWorldSettings>() ? Owner : nullptr;
}

FPlayCheckSceneEffects DescribeEffects(const UWorld& World, const FNamePattern& Pattern, const FSubject& Subject, const int32 MaxListed)
{
	FPlayCheckSceneEffects Effects;
	struct FFound
	{
		const UFXSystemComponent* Effect = nullptr;
		FString AssetName;
		double Distance = 0.0;
	};
	TArray<FFound> Found;
	TMap<FString, int32> CountsByPath;
	ForEachPlayingEffect(World, [&](const UFXSystemComponent& Effect)
	{
		FString AssetName = EffectAssetName(Effect);
		if (!Pattern.IsEmpty() && !Pattern.Matches(AssetName))
		{
			return;
		}
		++CountsByPath.FindOrAdd(EffectAssetPath(Effect));
		const double Distance = Subject.bResolved ? FVector::Dist(Effect.GetComponentLocation(), Subject.Location) : 0.0;
		Found.Add({ &Effect, MoveTemp(AssetName), Distance });
	});
	Effects.Playing = Found.Num();
	TSet<FString> Paths;
	CountsByPath.GetKeys(Paths);
	Effects.CountsByAsset = CountsByAsset(CountsByPath, Paths);
	const int32 Listed = FMath::Min(Found.Num(), MaxListed);
	Effects.bTruncated = Found.Num() > Listed;
	if (Listed == 0)
	{
		return Effects;
	}
	Found.Sort([&Subject](const FFound& A, const FFound& B)
	{
		if (Subject.bResolved && A.Distance != B.Distance)
		{
			return A.Distance < B.Distance;
		}
		if (A.AssetName != B.AssetName)
		{
			return A.AssetName < B.AssetName;
		}
		return A.Effect->GetName() < B.Effect->GetName();
	});
	Effects.List.Reserve(Listed);
	for (int32 Index = 0; Index < Listed; ++Index)
	{
		const UFXSystemComponent& Effect = *Found[Index].Effect;
		FPlayCheckSceneEffect& Described = Effects.List.AddDefaulted_GetRef();
		Described.AssetName = Found[Index].AssetName;
		Described.Asset = EffectAssetPath(Effect);
		Described.Component = Effect.GetName();
		if (const AActor* const Owner = EffectOwner(Effect))
		{
			Described.Owner = Owner->GetActorNameOrLabel();
		}
		const FVector Location = Effect.GetComponentLocation();
		Described.Location = Whole(Location);
		if (Subject.bResolved)
		{
			const double Bearing = BearingDegrees(Location - Subject.Location, Subject.FacingYaw);
			Described.Distance = Whole(Found[Index].Distance);
			Described.Bearing = Whole(Bearing);
			Described.Direction = ToDirection(Bearing);
		}
	}
	return Effects;
}
}
