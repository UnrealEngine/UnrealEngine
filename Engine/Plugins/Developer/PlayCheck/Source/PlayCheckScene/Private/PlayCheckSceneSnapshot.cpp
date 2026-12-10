// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneSnapshot.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "JsonObjectConverter.h"
#include "Misc/DefaultValueHelper.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PlayCheckSceneEffects.h"
#include "PlayCheckSceneShared.h"

namespace UE::PlayCheckScene
{
using namespace UE::PlayCheckScene::Private;

namespace
{
	// Most classes the counts name; the rest are folded into "other".
	constexpr int32 MaxCountedClasses = 20;
	// Most components a Full entry lists per actor.
	constexpr int32 MaxListedComponents = 32;
	// A bounds centre this close to the actor's location is not worth reporting separately.
	constexpr double BoundsCenterToleranceUu = 1.0;

	struct FActorRecord
	{
		const AActor* Actor = nullptr;
		EPlayCheckSceneKind Kind = EPlayCheckSceneKind::Actor;
		FString Label;
		FVector Location = FVector::ZeroVector;
		FVector BoundsOrigin = FVector::ZeroVector;
		FVector BoundsExtent = FVector::ZeroVector;
		double Distance = 0.0;
		double BoundsDistance = 0.0;
		double Bearing = 0.0;
		double HeightDelta = 0.0;
	};

	FActorRecord MakeRecord(const AActor& Actor, const EPlayCheckSceneKind Kind, const FSubject& Subject)
	{
		FActorRecord Record;
		Record.Actor = &Actor;
		Record.Kind = Kind;
		Record.Label = Actor.GetActorNameOrLabel();
		Record.Location = Actor.GetActorLocation();
		const FBox Bounds = GameplayBounds(Actor);
		if (Bounds.IsValid)
		{
			Bounds.GetCenterAndExtents(Record.BoundsOrigin, Record.BoundsExtent);
		}
		else
		{
			// Nothing to see or touch: measure from the actor itself.
			Record.BoundsOrigin = Record.Location;
		}
		if (Subject.bResolved)
		{
			const FVector Delta = Record.Location - Subject.Location;
			Record.Distance = Delta.Size();
			const FBox Box(Record.BoundsOrigin - Record.BoundsExtent, Record.BoundsOrigin + Record.BoundsExtent);
			Record.BoundsDistance = FMath::Sqrt(Box.ComputeSquaredDistanceToPoint(Subject.Location));
			Record.Bearing = BearingDegrees(Delta, Subject.FacingYaw);
			Record.HeightDelta = Delta.Z;
		}
		return Record;
	}

	FPlayCheckScenePawnInfo DescribePawn(const APawn& Pawn)
	{
		FPlayCheckScenePawnInfo Info;
		if (const AController* const Controller = Pawn.GetController())
		{
			Info.Controller = Controller->GetName();
		}
		Info.bPlayerControlled = IsPlayerPawn(Pawn);
		if (const APlayerState* const PlayerState = Pawn.GetPlayerState())
		{
			Info.PlayerName = PlayerState->GetPlayerName();
		}
		if (const ACharacter* const Character = Cast<ACharacter>(&Pawn))
		{
			if (const UCharacterMovementComponent* const Movement = Character->GetCharacterMovement())
			{
				FString Mode = StaticEnum<EMovementMode>()->GetNameStringByValue(Movement->MovementMode);
				Mode.RemoveFromStart(TEXT("MOVE_"));
				Info.MovementMode = Mode;
				Info.bGrounded = Movement->IsMovingOnGround();
			}
		}
		return Info;
	}

	FPlayCheckSceneActor DescribeActor(const UWorld& World, const FActorRecord& Record, const FSubject& Subject, const EPlayCheckSceneDetail Detail)
	{
		const AActor& Actor = *Record.Actor;
		FPlayCheckSceneActor Entry;
		Entry.Actor = const_cast<AActor*>(&Actor);
		Entry.Name = Record.Label;
		Entry.Id = ObjectIdIfDifferent(Actor, Record.Label);
		Entry.Class = ClassDisplayName(*Actor.GetClass());
		Entry.Kind = Record.Kind;
		Entry.Location = Whole(Record.Location);
		if (Subject.bResolved)
		{
			Entry.Distance = Whole(Record.Distance);
			Entry.Bearing = Whole(Record.Bearing);
			Entry.Direction = ToDirection(Record.Bearing);
			Entry.HeightDelta = Whole(Record.HeightDelta);
		}
		if (Detail == EPlayCheckSceneDetail::Summary)
		{
			return Entry;
		}

		FPlayCheckSceneActorStandard& Standard = Entry.Standard.Emplace();
		const UClass* const NativeClass = FirstNativeClass(Actor.GetClass());
		if (NativeClass != nullptr && NativeClass != Actor.GetClass())
		{
			Standard.NativeClass = NativeClass->GetName();
		}
		const ULevel* const Level = Actor.GetLevel();
		if (Level != nullptr && Level != World.PersistentLevel)
		{
			Standard.Level = PackageNameWithoutPIEPrefix(*Level);
		}
		Standard.Rotation = Whole(Actor.GetActorRotation());
		const FVector Scale = Actor.GetActorScale3D();
		if (!Scale.Equals(FVector::OneVector, 0.005))
		{
			Standard.Scale = Scale;
		}
		Standard.Size = Whole(Record.BoundsExtent * 2.0);
		if (!Record.BoundsOrigin.Equals(Record.Location, BoundsCenterToleranceUu))
		{
			Standard.BoundsCenter = Whole(Record.BoundsOrigin);
		}
		if (Subject.bResolved)
		{
			Standard.BoundsDistance = Whole(Record.BoundsDistance);
		}
		const FVector Velocity = Actor.GetVelocity();
		if (Velocity.Size() >= 1.0)
		{
			Standard.Velocity = Whole(Velocity);
			Standard.Speed = Whole(Velocity.Size());
		}
		Standard.Tags = Actor.Tags;
		if (const AActor* const Owner = Actor.GetOwner())
		{
			Standard.Owner = Owner->GetActorNameOrLabel();
		}
		if (AActor* const Parent = Actor.GetAttachParentActor())
		{
			FPlayCheckSceneAttachment& Attachment = Standard.AttachedTo.Emplace();
			Attachment.Actor = Parent;
			Attachment.Name = Parent->GetActorNameOrLabel();
			Attachment.Socket = Actor.GetAttachParentSocketName();
		}
		Standard.bHidden = Actor.IsHidden();
		Standard.bCollisionEnabled = Actor.GetActorEnableCollision();
		if (const APawn* const Pawn = Cast<APawn>(&Actor))
		{
			Standard.Pawn = DescribePawn(*Pawn);
		}
		if (World.GetNetMode() != NM_Standalone)
		{
			FPlayCheckSceneNetInfo& Net = Standard.Net.Emplace();
			Net.NetGuid = NetGuidString(World, Actor);
			Net.bReplicates = Actor.GetIsReplicated();
			Net.Role = Actor.GetLocalRole();
			Net.RemoteRole = Actor.GetRemoteRole();
		}
		if (Detail == EPlayCheckSceneDetail::Standard)
		{
			return Entry;
		}

		FPlayCheckSceneActorFull& Full = Entry.Full.Emplace();
		if (const USceneComponent* const Root = Actor.GetRootComponent())
		{
			Full.Mobility = Root->Mobility;
			if (const UPrimitiveComponent* const RootPrimitive = Cast<UPrimitiveComponent>(Root))
			{
				Full.bSimulatingPhysics = RootPrimitive->IsSimulatingPhysics();
			}
		}
		TInlineComponentArray<USceneComponent*> Components;
		Actor.GetComponents(Components);
		for (const USceneComponent* const Component : Components)
		{
			if (Component->IsEditorOnly())
			{
				continue;
			}
			if (Full.Components.Num() >= MaxListedComponents)
			{
				Full.bComponentsTruncated = true;
				break;
			}
			FPlayCheckSceneComponentInfo& Info = Full.Components.AddDefaulted_GetRef();
			Info.Name = Component->GetName();
			Info.Class = ClassDisplayName(*Component->GetClass());
			Info.bVisible = Component->IsVisible();
			if (const UPrimitiveComponent* const Primitive = Cast<UPrimitiveComponent>(Component))
			{
				Info.Collision = Primitive->IsCollisionEnabled() ? Primitive->GetCollisionProfileName().ToString() : FString(TEXT("none"));
			}
			if (Component != Actor.GetRootComponent() && !Component->GetRelativeLocation().IsNearlyZero(0.5))
			{
				Info.RelativeLocation = Whole(Component->GetRelativeLocation());
			}
		}
		TArray<AActor*> Children;
		Actor.GetAttachedActors(Children);
		for (const AActor* const Child : Children)
		{
			Full.Children.Add(Child->GetActorNameOrLabel());
		}
		return Entry;
	}

	FPlayCheckSceneSubjectInfo DescribeSubject(const FSubject& Subject, const FPlayCheckSceneQuery& Query)
	{
		FPlayCheckSceneSubjectInfo Info;
		Info.Spec = Query.Subject;
		Info.Kind = Subject.Kind;
		if (!Subject.bResolved)
		{
			return Info;
		}
		if (Subject.Actor != nullptr)
		{
			Info.Actor = const_cast<AActor*>(Subject.Actor);
			Info.Name = Subject.Actor->GetActorNameOrLabel();
			Info.Id = ObjectIdIfDifferent(*Subject.Actor, Info.Name);
			Info.Class = ClassDisplayName(*Subject.Actor->GetClass());
			const FVector Velocity = Subject.Actor->GetVelocity();
			Info.Velocity = Whole(Velocity);
			Info.Speed = Whole(Velocity.Size());
			if (const APawn* const Pawn = Cast<APawn>(Subject.Actor))
			{
				Info.Pawn = DescribePawn(*Pawn);
			}
		}
		Info.Location = Whole(Subject.Location);
		Info.FacingYaw = Whole(Subject.FacingYaw);
		Info.bFacingFromView = Subject.bFacingFromView;
		if (Subject.PlayerController != nullptr)
		{
			Info.ViewYaw = Whole(Subject.PlayerController->GetControlRotation().Yaw);
		}
		Info.Note = Subject.Note;
		return Info;
	}

	int32 DefaultMaxActors(const EPlayCheckSceneDetail Detail)
	{
		switch (Detail)
		{
		case EPlayCheckSceneDetail::Standard: return 50;
		case EPlayCheckSceneDetail::Full: return 20;
		default: return 10;
		}
	}

	int32 MicrosecondsBetween(const double Start, const double End)
	{
		return FMath::RoundToInt32((End - Start) * 1.0e6);
	}
}

UWorld* GetPlayWorld()
{
	check(GEngine);
	// A PIE context can exist before its world does, and under multi-client PIE the first context can be a
	// dedicated-server instance with no local player to take a view from. Skip the former outright, and prefer a
	// world with a local player over one without. A client that has left a networked session plays on its own in the
	// default map: while a networked world with a local player remains, it is the play world. PlayCheck's player
	// resolver keeps the same rule (UE::PlayCheck::ResolveDefaultPlayWorld).
	UWorld* FirstNetworkedWorldWithLocalPlayer = nullptr;
	UWorld* FirstPlayWorldWithLocalPlayer = nullptr;
	UWorld* FirstPlayWorld = nullptr;
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if (WorldContext.WorldType != EWorldType::PIE && WorldContext.WorldType != EWorldType::Game)
		{
			continue;
		}
		UWorld* const ContextWorld = WorldContext.World();
		if (ContextWorld == nullptr)
		{
			continue;
		}
		if (FirstPlayWorld == nullptr)
		{
			FirstPlayWorld = ContextWorld;
		}
		if (WorldContext.OwningGameInstance == nullptr || WorldContext.OwningGameInstance->GetFirstLocalPlayerController(ContextWorld) == nullptr)
		{
			continue;
		}
		if (FirstPlayWorldWithLocalPlayer == nullptr)
		{
			FirstPlayWorldWithLocalPlayer = ContextWorld;
		}
		if (ContextWorld->GetNetMode() != NM_Standalone)
		{
			FirstNetworkedWorldWithLocalPlayer = ContextWorld;
			break;
		}
	}
	return FirstNetworkedWorldWithLocalPlayer != nullptr ? FirstNetworkedWorldWithLocalPlayer
		: FirstPlayWorldWithLocalPlayer != nullptr ? FirstPlayWorldWithLocalPlayer : FirstPlayWorld;
}

APlayerController* FindViewingPlayerController(const UWorld& World)
{
	// Never a remote client's controller, which GetFirstPlayerController can return: once a client connects, a
	// server's world holds one per client, and taking that client's view from the server would describe what no
	// one local sees. A bare controller with no Player (an automation world's) is only the fallback, so a
	// project's player-less bot controllers never win over the host.
	if (World.GetNetMode() == NM_DedicatedServer)
	{
		return nullptr;
	}
	APlayerController* FirstControllerWithoutPlayer = nullptr;
	for (FConstPlayerControllerIterator Iterator = World.GetPlayerControllerIterator(); Iterator; ++Iterator)
	{
		APlayerController* const Candidate = Iterator->Get();
		if (Candidate == nullptr)
		{
			continue;
		}
		if (Candidate->IsLocalController())
		{
			return Candidate;
		}
		if (FirstControllerWithoutPlayer == nullptr && Candidate->Player == nullptr)
		{
			FirstControllerWithoutPlayer = Candidate;
		}
	}
	return FirstControllerWithoutPlayer;
}

TValueOrError<UWorld*, FString> ResolveWorld(const FString& WorldSpec)
{
	check(GEngine);
	const FString Spec = WorldSpec.TrimStartAndEnd();
	const bool bAuto = Spec.IsEmpty() || Spec.Equals(TEXT("auto"), ESearchCase::IgnoreCase);
	if (bAuto)
	{
		if (UWorld* const PlayWorld = GetPlayWorld())
		{
			return MakeValue(PlayWorld);
		}
	}
	if (Spec.StartsWith(TEXT("pie:"), ESearchCase::IgnoreCase))
	{
		int32 PIEInstance = 0;
		if (!FDefaultValueHelper::ParseInt(Spec.RightChop(4), PIEInstance))
		{
			return MakeError(FString::Printf(TEXT("World '%s': the number after pie: must be a whole number."), *Spec));
		}
		if (const FWorldContext* const Context = GEngine->GetWorldContextFromPIEInstance(PIEInstance); Context != nullptr && Context->World() != nullptr)
		{
			return MakeValue(Context->World());
		}
	}

	const bool bEditor = bAuto || Spec.Equals(TEXT("editor"), ESearchCase::IgnoreCase);
	const bool bServer = Spec.Equals(TEXT("server"), ESearchCase::IgnoreCase);
	const bool bClient = Spec.Equals(TEXT("client"), ESearchCase::IgnoreCase);
	const FWorldContext* FirstClient = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		UWorld* const World = Context.World();
		if (World == nullptr)
		{
			continue;
		}
		const bool bPlay = Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game;
		if (bEditor && Context.WorldType == EWorldType::Editor)
		{
			return MakeValue(World);
		}
		if (bServer && bPlay && (World->GetNetMode() == NM_DedicatedServer || World->GetNetMode() == NM_ListenServer))
		{
			return MakeValue(World);
		}
		if (bClient && bPlay && World->GetNetMode() == NM_Client && (FirstClient == nullptr || Context.PIEInstance < FirstClient->PIEInstance))
		{
			FirstClient = &Context;
		}
		if (!bAuto && World->GetName().Equals(Spec, ESearchCase::IgnoreCase))
		{
			return MakeValue(World);
		}
	}
	if (FirstClient != nullptr)
	{
		return MakeValue(FirstClient->World());
	}
	if (bAuto)
	{
		return MakeError(FString(TEXT("There is no world to describe yet.")));
	}

	TArray<FString> Available;
	for (const FPlayCheckSceneWorldInfo& Info : DescribeWorlds())
	{
		Available.Add(FString::Printf(TEXT("%s (%s)"), *Info.Spec, *Info.Name));
	}
	return MakeError(FString::Printf(TEXT("No world matches '%s'. Worlds: %s."), *Spec, Available.IsEmpty() ? TEXT("none") : *FString::Join(Available, TEXT(", "))));
}

TArray<FPlayCheckSceneWorldInfo> DescribeWorlds()
{
	check(GEngine);
	TArray<FPlayCheckSceneWorldInfo> Worlds;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (const UWorld* const World = Context.World())
		{
			Worlds.Add(MakeWorldInfo(*World));
		}
	}
	return Worlds;
}

TValueOrError<FPlayCheckSceneSnapshot, FString> TakeSnapshot(UWorld& World, const FPlayCheckSceneQuery& Query)
{
	const double StartSeconds = FPlatformTime::Seconds();
	if (!FMath::IsFinite(Query.Radius) || Query.Radius < 0.0)
	{
		return MakeError(FString::Printf(TEXT("Radius must be 0 (no limit) or a positive number of centimetres, got %g."), Query.Radius));
	}
	if (Query.MaxActors < 0 || Query.MaxActors > MaxActorsCeiling)
	{
		return MakeError(FString::Printf(TEXT("MaxActors must be in 0..%d (0 for the detail's default), got %d."), MaxActorsCeiling, Query.MaxActors));
	}
	TValueOrError<FSubject, FString> SubjectOrError = ResolveSubject(World, Query.Subject, Query.bBearingFromView);
	if (SubjectOrError.HasError())
	{
		return MakeError(SubjectOrError.StealError());
	}
	const FSubject Subject = SubjectOrError.StealValue();
	if (Query.Radius > 0.0 && !Subject.bResolved)
	{
		return MakeError(FString(TEXT("Radius needs a subject to measure from; Subject is 'none'.")));
	}

	FPlayCheckSceneSnapshot Snapshot;
	Snapshot.Detail = Query.Detail;
	Snapshot.Query = Query;
	Snapshot.Query.MaxActors = Query.MaxActors > 0 ? Query.MaxActors : DefaultMaxActors(Query.Detail);
	FPlayCheckSceneStats& Stats = Snapshot.Stats;

	const FActorFilter Filter(Query.Classes, Query.Tags, Query.NamePattern, Query.bIncludeEnvironment);
	TArray<FActorRecord> Matched;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		const AActor* const Actor = *It;
		++Stats.ActorsInWorld;
		if (Actor->IsEditorOnly() || Actor == Subject.Actor)
		{
			continue;
		}
		if (Actor->GetRootComponent() == nullptr)
		{
			++Stats.SkippedNonSpatial;
			continue;
		}
		const EPlayCheckSceneKind Kind = ClassifyKind(*Actor);
		bool bSkippedAsEnvironment = false;
		if (!Filter.Matches(*Actor, Kind, bSkippedAsEnvironment))
		{
			Stats.SkippedEnvironment += bSkippedAsEnvironment ? 1 : 0;
			continue;
		}
		FActorRecord Record = MakeRecord(*Actor, Kind, Subject);
		if (Query.Radius > 0.0 && Record.BoundsDistance > Query.Radius)
		{
			continue;
		}
		Matched.Add(MoveTemp(Record));
	}
	const double CollectedSeconds = FPlatformTime::Seconds();

	if (Subject.bResolved)
	{
		// Nearest surface first, so the floor under the subject and a wall beside it are not lost behind small
		// props whose pivots happen to be closer.
		Matched.Sort([](const FActorRecord& A, const FActorRecord& B)
		{
			if (A.BoundsDistance != B.BoundsDistance) { return A.BoundsDistance < B.BoundsDistance; }
			if (A.Distance != B.Distance) { return A.Distance < B.Distance; }
			return A.Label < B.Label;
		});
	}
	else
	{
		Matched.Sort([](const FActorRecord& A, const FActorRecord& B) { return A.Label < B.Label; });
	}
	const double SortedSeconds = FPlatformTime::Seconds();

	FPlayCheckSceneCounts& Counts = Snapshot.Counts;
	for (const FActorRecord& Record : Matched)
	{
		++Counts.ByKind.FindOrAdd(KindName(Record.Kind));
		++Counts.ByClass.FindOrAdd(ClassDisplayName(*Record.Actor->GetClass()));
		if (Subject.bResolved)
		{
			++Counts.ByDirection.FindOrAdd(DirectionName(ToDirection(Record.Bearing)));
			++Counts.ByDistance.FindOrAdd(DistanceBand(Record.BoundsDistance));
		}
	}
	Counts.ByClass.ValueSort([](const int32 A, const int32 B) { return A > B; });
	if (Counts.ByClass.Num() > MaxCountedClasses)
	{
		int32 Other = 0;
		int32 Index = 0;
		for (auto It = Counts.ByClass.CreateIterator(); It; ++It, ++Index)
		{
			if (Index >= MaxCountedClasses)
			{
				Other += It.Value();
				It.RemoveCurrent();
			}
		}
		Counts.ByClass.Add(TEXT("other"), Other);
	}
	const double CountedSeconds = FPlatformTime::Seconds();

	Snapshot.World = MakeWorldInfo(World);
	Snapshot.Time.Frame = static_cast<int64>(GFrameCounter);
	Snapshot.Time.WorldTimeMs = FMath::RoundToInt64(World.GetTimeSeconds() * 1000.0);
	if (const AGameStateBase* const GameState = World.GetGameState())
	{
		Snapshot.Time.ServerWorldTimeMs = FMath::RoundToInt64(GameState->GetServerWorldTimeSeconds() * 1000.0);
	}
	FPropertyReader Properties(Query.Properties);
	const auto ReadProperties = [&Properties](const AActor& Actor, TOptional<TMap<FString, FString>>& Out)
	{
		for (int32 Property = 0; Property < Properties.Num(); ++Property)
		{
			if (TOptional<FString> Value = Properties.Read(Actor, Property))
			{
				if (!Out.IsSet())
				{
					Out.Emplace();
				}
				Out->Add(Properties.GetPaths()[Property], MoveTemp(Value.GetValue()));
			}
		}
	};
	Snapshot.Subject = DescribeSubject(Subject, Snapshot.Query);
	if (Subject.Actor != nullptr)
	{
		// The subject is never in the list, so its own properties go on the subject.
		ReadProperties(*Subject.Actor, Snapshot.Subject.Properties);
	}
	const int32 Returned = FMath::Min(Matched.Num(), Snapshot.Query.MaxActors);
	Snapshot.Actors.Reserve(Returned);
	for (int32 Index = 0; Index < Returned; ++Index)
	{
		FPlayCheckSceneActor& Described = Snapshot.Actors.Add_GetRef(DescribeActor(World, Matched[Index], Subject, Query.Detail));
		ReadProperties(*Matched[Index].Actor, Described.Properties);
	}
	if (Properties.Num() > 0)
	{
		// Always set when asked, so a reader can tell "all found" from "not asked".
		Stats.PropertiesNotFound = Properties.NotFound();
	}
	if (Query.bIncludeEffects)
	{
		Snapshot.Effects = DescribeEffects(World, FNamePattern(Query.EffectPattern), Subject, Snapshot.Query.MaxActors);
	}
	const double DescribedSeconds = FPlatformTime::Seconds();

	Stats.Matched = Matched.Num();
	Stats.Returned = Returned;
	Stats.bTruncated = Matched.Num() > Returned;
	Stats.Timing.CollectUs = MicrosecondsBetween(StartSeconds, CollectedSeconds);
	Stats.Timing.SortUs = MicrosecondsBetween(CollectedSeconds, SortedSeconds);
	Stats.Timing.CountUs = MicrosecondsBetween(SortedSeconds, CountedSeconds);
	Stats.Timing.DescribeUs = MicrosecondsBetween(CountedSeconds, DescribedSeconds);
	return MakeValue(MoveTemp(Snapshot));
}

FString SnapshotFileBaseName(const UWorld& World)
{
	FString NetMode = ToString(World.GetNetMode());
	NetMode.ReplaceInline(TEXT(" "), TEXT(""));
	FString BaseName = FString::Printf(TEXT("%s_%s"), *FPaths::GetBaseFilename(PackageNameWithoutPIEPrefix(World)), *NetMode);
	if (const FWorldContext* const Context = GEngine != nullptr ? GEngine->GetWorldContextFromWorld(&World) : nullptr)
	{
		if (Context->WorldType == EWorldType::PIE)
		{
			BaseName += FString::Printf(TEXT("_pie%d"), Context->PIEInstance);
		}
	}
	return BaseName + FString::Printf(TEXT("_f%llu"), static_cast<uint64>(GFrameCounter));
}

TValueOrError<FString, FString> WriteSceneFile(const FString& BaseName, const FString& Text)
{
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("PlayCheck"), TEXT("Scene"));
	const FString Stem = FPaths::ConvertRelativePathToFull(FPaths::Combine(Directory, FPaths::MakeValidFileName(BaseName, TEXT('_'))));
	// Names carry the frame number, so two commands in one frame, or a later run reaching the same frame, would share
	// one: number the later file instead of overwriting the earlier one.
	FString Path = Stem + TEXT(".json");
	for (int32 Suffix = 2; IFileManager::Get().FileExists(*Path); ++Suffix)
	{
		Path = FString::Printf(TEXT("%s_%d.json"), *Stem, Suffix);
	}
	if (!FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return MakeError(FString::Printf(TEXT("Could not write '%s'."), *Path));
	}
	return MakeValue(Path);
}

FString StructToJson(const UScriptStruct& Struct, const void* const Value)
{
	FString Text;
	FJsonObjectConverter::UStructToJsonObjectString(&Struct, Value, Text, 0, 0, 0, nullptr, /*bPrettyPrint=*/false);
	return Text;
}
}
