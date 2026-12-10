// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneTrace.h"
#include "CollisionQueryParams.h"
#include "Components/CapsuleComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/BodySetup.h"
#include "PlayCheckSceneShared.h"
#include "PlayCheckSceneSnapshot.h"
#include "WorldCollision.h"

namespace UE::PlayCheckScene
{
using namespace UE::PlayCheckScene::Private;

namespace
{
	// UCharacterMovementComponent's default, for actors that are not characters.
	constexpr double DefaultWalkableFloorAngle = 44.765;
	// How far towards a sight target's bounds edge the side, top and bottom rays aim: inside the box, so a ray to the
	// edge of a wall-hugging actor does not graze the wall.
	constexpr double SightEdgeFraction = 0.8;
	constexpr int32 MaxTraceHits = 100;
	// A ground probe's starting contact whose push-out normal is no more upward than this is beside the body, not under it.
	constexpr double SideContactNormalZ = 0.1;
	constexpr int32 MaxSideContacts = 4;
	// How much further than its depth a ground probe pushes a body out of a side contact, so it no longer touches.
	constexpr double SidePushMargin = 0.5;

	FVector Hundredths(const FVector& Value)
	{
		return FVector(FMath::RoundToDouble(Value.X * 100.0) / 100.0 + 0.0, FMath::RoundToDouble(Value.Y * 100.0) / 100.0 + 0.0,
			FMath::RoundToDouble(Value.Z * 100.0) / 100.0 + 0.0);
	}

	int32 MicrosecondsSince(const double StartSeconds)
	{
		return FMath::RoundToInt32((FPlatformTime::Seconds() - StartSeconds) * 1.0e6);
	}

	FPlayCheckSceneTime MakeTime(const UWorld& World)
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

	/** Whether Hit is Target, or attached to it, or one of its child actors: hitting any of them reaches the target. */
	bool IsPartOf(const AActor* Hit, const AActor* Target)
	{
		for (const AActor* Actor = Hit; Actor != nullptr; Actor = Actor->GetAttachParentActor() != nullptr ? Actor->GetAttachParentActor() : Actor->GetParentActor())
		{
			if (Actor == Target)
			{
				return true;
			}
		}
		return false;
	}

	// Plain Add: FCollisionQueryParams removes repeats itself, and AddUnique over every matched target would be quadratic.
	void AddWithAttached(const AActor& Actor, TArray<const AActor*>& OutActors)
	{
		OutActors.Add(&Actor);
		TArray<AActor*> Attached;
		Actor.GetAttachedActors(Attached, /*bResetArray=*/true, /*bRecursivelyIncludeAttachedActors=*/true);
		OutActors.Append(Attached);
	}

	FVector BoundsCenterOrLocation(const AActor& Actor)
	{
		const FBox Bounds = GameplayBounds(Actor);
		return Bounds.IsValid ? Bounds.GetCenter() : Actor.GetActorLocation();
	}

	/** Which point of a subject a query starts from. */
	enum class EOriginPoint : uint8
	{
		/** A pawn's eyes, a player's view point, an actor's bounds centre: where a trace or a look starts. */
		Eyes,
		/** The pawn's or actor's location: where a shape is centred. */
		Location,
	};

	struct FOrigin
	{
		FPlayCheckSceneTracePoint Point;
		FVector Location = FVector::ZeroVector;
		FRotator Facing = FRotator::ZeroRotator;
		// The subject's actor and what is attached to it, and the viewing pawn of a camera subject: never hit by its own traces.
		TArray<const AActor*> Ignored;
	};

	void SetPointActor(FPlayCheckSceneTracePoint& Point, const AActor& Actor)
	{
		Point.Actor = const_cast<AActor*>(&Actor);
		Point.Name = Actor.GetActorNameOrLabel();
		Point.Id = ObjectIdIfDifferent(Actor, Point.Name);
	}

	TValueOrError<FOrigin, FString> ResolveOrigin(UWorld& World, const FString& Spec, const TCHAR* ArgumentName, const EOriginPoint Which)
	{
		TValueOrError<FSubject, FString> SubjectOrError = ResolveSubject(World, Spec, /*bBearingFromView=*/true);
		if (SubjectOrError.HasError())
		{
			return MakeError(FString::Printf(TEXT("%s: %s"), ArgumentName, *SubjectOrError.GetError()));
		}
		const FSubject Subject = SubjectOrError.StealValue();
		if (!Subject.bResolved)
		{
			return MakeError(FString::Printf(TEXT("%s needs a place to start from; 'none' is not one. Use player, camera, point:X,Y,Z or an actor's name."), ArgumentName));
		}
		FOrigin Origin;
		Origin.Point.Spec = Spec;
		Origin.Point.Kind = Subject.Kind;
		Origin.Location = Subject.Location;
		Origin.Facing = FRotator(0.0, Subject.FacingYaw, 0.0);
		if (Subject.Actor != nullptr)
		{
			SetPointActor(Origin.Point, *Subject.Actor);
			AddWithAttached(*Subject.Actor, Origin.Ignored);
		}
		const APawn* const ViewingPawn = Subject.PlayerController != nullptr ? Subject.PlayerController->GetPawn<APawn>() : nullptr;
		if (ViewingPawn != nullptr)
		{
			AddWithAttached(*ViewingPawn, Origin.Ignored);
		}

		switch (Subject.Kind)
		{
		case EPlayCheckSceneSubjectKind::Camera:
		{
			if (Subject.PlayerController == nullptr)
			{
				return MakeError(FString::Printf(TEXT("%s: camera needs a local player, and this world has none."), ArgumentName));
			}
			FVector ViewLocation;
			FRotator ViewRotation;
			Subject.PlayerController->GetPlayerViewPoint(ViewLocation, ViewRotation);
			Origin.Location = ViewLocation;
			Origin.Facing = ViewRotation;
			Origin.Point.Note = TEXT("the player's view point, facing the view");
			break;
		}
		case EPlayCheckSceneSubjectKind::Point:
			Origin.Point.Note = TEXT("the point, facing its yaw");
			break;
		default:
		{
			if (Subject.Actor == nullptr)
			{
				// A resolved subject that is neither the camera nor a point has an actor; keep its location if not.
				Origin.Point.Note = TEXT("the subject's location");
				break;
			}
			const APawn* const Pawn = Cast<APawn>(Subject.Actor);
			if (Which == EOriginPoint::Location)
			{
				Origin.Location = Subject.Actor->GetActorLocation();
				Origin.Facing = Subject.Actor->GetActorRotation();
				Origin.Point.Note = TEXT("the actor's location");
			}
			else if (Pawn != nullptr)
			{
				FVector EyeLocation;
				FRotator EyeRotation;
				Pawn->GetActorEyesViewPoint(EyeLocation, EyeRotation);
				Origin.Location = EyeLocation;
				const AController* const Controller = Pawn->GetController();
				Origin.Facing = Controller != nullptr ? Controller->GetControlRotation() : EyeRotation;
				Origin.Point.Note = Controller != nullptr ? TEXT("the pawn's eye point, facing its aim") : TEXT("the pawn's eye point");
			}
			else
			{
				Origin.Location = BoundsCenterOrLocation(*Subject.Actor);
				Origin.Facing = Subject.Actor->GetActorRotation();
				Origin.Point.Note = TEXT("the actor's bounds centre, facing its forward vector");
			}
			break;
		}
		}
		Origin.Point.Location = Whole(Origin.Location);
		return MakeValue(MoveTemp(Origin));
	}

	FCollisionQueryParams MakeParams(const TArray<const AActor*>& Ignored, const bool bTraceComplex)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(PlayCheckSceneTrace), bTraceComplex);
		Params.bReturnPhysicalMaterial = true;
		Params.AddIgnoredActors(Ignored);
		return Params;
	}

	/**
	 * Params for one sight target's rays: Ignored, and the other targets and what is attached to them (OtherTargets),
	 * but never Target or what is attached to it, so a ray stopped by its own collision reaches it, even with something
	 * inside its bounds behind that.
	 */
	FCollisionQueryParams MakeSightParams(const TArray<const AActor*>& Ignored, const TArray<const AActor*>& OtherTargets, const AActor& Target, const bool bTraceComplex)
	{
		TArray<const AActor*> Own;
		AddWithAttached(Target, Own);
		TArray<const AActor*> All = Ignored;
		All.Reserve(Ignored.Num() + OtherTargets.Num());
		for (const AActor* const Other : OtherTargets)
		{
			if (!Own.Contains(Other))
			{
				All.Add(Other);
			}
		}
		return MakeParams(All, bTraceComplex);
	}

	FPlayCheckSceneHit DescribeHit(const FHitResult& Hit)
	{
		FPlayCheckSceneHit Entry;
		if (AActor* const Actor = Hit.GetActor())
		{
			Entry.Actor = Actor;
			Entry.Name = Actor->GetActorNameOrLabel();
			Entry.Id = ObjectIdIfDifferent(*Actor, Entry.Name);
			Entry.Class = ClassDisplayName(*Actor->GetClass());
			Entry.Kind = ClassifyKind(*Actor);
		}
		const UPrimitiveComponent* const Component = Hit.GetComponent();
		if (Component != nullptr)
		{
			Entry.Component = Component->GetName();
		}
		Entry.Location = Whole(Hit.ImpactPoint);
		Entry.Normal = Hundredths(Hit.ImpactNormal);
		Entry.Distance = Whole(Hit.Distance);
		Entry.SlopeDegrees = Whole(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(Hit.ImpactNormal.Z, -1.0, 1.0))));
		// From a channel query, as the physics filtered it, shape by shape. An object-type query (TraceScene's AllHits)
		// reports everything as a touch and sets this itself.
		Entry.bBlocking = Hit.bBlockingHit;
		Entry.bStartedInside = Hit.bStartPenetrating;
		const UPhysicalMaterial* const Material = Hit.PhysMaterial.Get();
		if (Material != nullptr && (GEngine == nullptr || !GEngine->IsDefaultPhysMaterial(Material)))
		{
			Entry.PhysicalMaterial = Material->GetName();
		}
		return Entry;
	}

	/** Rays from Origin to the centre, top, bottom and both sides of Target's bounds, as Origin sees them. */
	FPlayCheckSceneSightCheck TestSight(const UWorld& World, const FVector& Origin, const AActor& Target, const FCollisionQueryParams& Params,
		const ECollisionChannel Channel, int32& InOutQueries)
	{
		const FBox Bounds = GameplayBounds(Target);
		const FVector Center = Bounds.IsValid ? Bounds.GetCenter() : Target.GetActorLocation();
		const FVector Extent = Bounds.IsValid ? Bounds.GetExtent() : FVector::ZeroVector;
		TArray<FVector, TInlineAllocator<5>> Points;
		Points.Add(Center);
		if (!Extent.IsNearlyZero())
		{
			Points.Add(Center + FVector(0.0, 0.0, Extent.Z * SightEdgeFraction));
			Points.Add(Center - FVector(0.0, 0.0, Extent.Z * SightEdgeFraction));
			const FVector Toward = Center - Origin;
			FVector Side = FVector(-Toward.Y, Toward.X, 0.0).GetSafeNormal();
			if (Side.IsNearlyZero())
			{
				// Looking straight down or up: any horizontal axis is a side.
				Side = FVector(0.0, 1.0, 0.0);
			}
			// How far the box reaches along Side from its centre, to the first face it meets: a point further out would
			// be beside a narrow target seen at an angle, not on it.
			double Reach = TNumericLimits<double>::Max();
			if (FMath::Abs(Side.X) > UE_KINDA_SMALL_NUMBER)
			{
				Reach = FMath::Min(Reach, Extent.X / FMath::Abs(Side.X));
			}
			if (FMath::Abs(Side.Y) > UE_KINDA_SMALL_NUMBER)
			{
				Reach = FMath::Min(Reach, Extent.Y / FMath::Abs(Side.Y));
			}
			const double HalfWidth = Reach * SightEdgeFraction;
			if (HalfWidth > 0.5)
			{
				Points.Add(Center - Side * HalfWidth);
				Points.Add(Center + Side * HalfWidth);
			}
		}

		FPlayCheckSceneSightCheck Check;
		Check.RaysTested = Points.Num();
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			FHitResult Hit;
			++InOutQueries;
			const bool bHit = World.LineTraceSingleByChannel(Hit, Origin, Points[Index], Channel, Params);
			const bool bReaches = !bHit || IsPartOf(Hit.GetActor(), &Target);
			Check.RaysVisible += bReaches ? 1 : 0;
			if (Index == 0)
			{
				Check.bCenterVisible = bReaches;
			}
			if (!bReaches && !Check.BlockedAtDistance.IsSet())
			{
				// The centre ray is first, so its blocker wins when it has one.
				if (AActor* const Blocker = Hit.GetActor())
				{
					Check.BlockedBy = Blocker;
					Check.BlockedByName = Blocker->GetActorNameOrLabel();
					const FString Id = ObjectIdIfDifferent(*Blocker, *Check.BlockedByName);
					if (!Id.IsEmpty())
					{
						Check.BlockedById = Id;
					}
				}
				Check.BlockedAtDistance = Whole(Hit.Distance);
			}
		}
		Check.bVisible = Check.RaysVisible > 0;
		Check.VisibleFraction = FMath::RoundToDouble(100.0 * Check.RaysVisible / FMath::Max(1, Check.RaysTested)) / 100.0;
		return Check;
	}

	TValueOrError<void, FString> CheckCount(const TCHAR* Name, const int32 Value, const int32 Ceiling)
	{
		if (Value < 1 || Value > Ceiling)
		{
			return MakeError(FString::Printf(TEXT("%s must be in 1..%d, got %d."), Name, Ceiling, Value));
		}
		return MakeValue();
	}

	TValueOrError<void, FString> CheckLength(const TCHAR* Name, const double Value, const bool bAllowZero)
	{
		if (!FMath::IsFinite(Value) || Value < 0.0 || (!bAllowZero && Value == 0.0))
		{
			return MakeError(FString::Printf(TEXT("%s must be a %s number of centimetres, got %g."), Name, bAllowZero ? TEXT("non-negative") : TEXT("positive"), Value));
		}
		return MakeValue();
	}

	/** Actors that pass a filter, as candidates for sight, ground or overlap lists. */
	bool IsCandidate(const AActor& Actor, const FActorFilter& Filter, const TArray<const AActor*>& Excluded)
	{
		if (Actor.IsEditorOnly() || Actor.GetRootComponent() == nullptr || Excluded.Contains(&Actor))
		{
			return false;
		}
		bool bSkippedAsEnvironment = false;
		return Filter.Matches(Actor, ClassifyKind(Actor), bSkippedAsEnvironment);
	}

	/**
	 * The actor's root body when its own collision can be swept down: a physics prop's sphere, box or convex hull. Its
	 * render bounds are a box turned with the mesh, so a rolled sphere's bounds reach below the floor it rests on.
	 * Component sweeps skip shapes that are not convex, so a body with any (complex collision used as simple, level
	 * sets), or with no simple shapes at all, is not swept: a sweep of it finds nothing, wherever it is.
	 */
	UPrimitiveComponent* SweepableRoot(const AActor& Actor)
	{
		UPrimitiveComponent* const Root = Cast<UPrimitiveComponent>(Actor.GetRootComponent());
		if (Root == nullptr || !CollisionEnabledHasQuery(Root->GetCollisionEnabled()) || Root->IsZeroExtent())
		{
			return nullptr;
		}
		const FBodyInstance* const Body = Root->GetBodyInstance();
		const UBodySetup* const Setup = Root->GetBodySetup();
		if (Body == nullptr || !Body->IsValidBodyInstance() || Setup == nullptr || Setup->GetCollisionTraceFlag() == CTF_UseComplexAsSimple)
		{
			return nullptr;
		}
		const FKAggregateGeom& Shapes = Setup->AggGeom;
		const int32 Convex = Shapes.SphereElems.Num() + Shapes.BoxElems.Num() + Shapes.SphylElems.Num() + Shapes.ConvexElems.Num() + Shapes.TaperedCapsuleElems.Num();
		return Convex > 0 && Convex == Shapes.GetElementCount() ? Root : nullptr;
	}

	// AlsoIgnored: actors never ground besides Actor itself, such as the viewing pawn under a camera.
	FPlayCheckSceneGroundEntry ProbeOne(const UWorld& World, const AActor* Actor, const FVector& PointLocation, const FPlayCheckSceneGroundQuery& Query,
		const TArray<const AActor*>& AlsoIgnored, int32& InOutQueries)
	{
		FPlayCheckSceneGroundEntry Entry;
		FVector Start = PointLocation;
		double Bottom = PointLocation.Z;
		double WalkableAngle = DefaultWalkableFloorAngle;
		TArray<const AActor*> Ignored = AlsoIgnored;
		UPrimitiveComponent* SweptBody = nullptr;
		const UCharacterMovementComponent* Movement = nullptr;
		if (Actor != nullptr)
		{
			Entry.Actor = const_cast<AActor*>(Actor);
			Entry.Name = Actor->GetActorNameOrLabel();
			Entry.Id = ObjectIdIfDifferent(*Actor, Entry.Name);
			AddWithAttached(*Actor, Ignored);
			Start = Actor->GetActorLocation();
			Bottom = Start.Z;
			const ACharacter* const Character = Cast<ACharacter>(Actor);
			const UCapsuleComponent* const Capsule = Character != nullptr ? Character->GetCapsuleComponent() : nullptr;
			if (Capsule != nullptr)
			{
				Start = Capsule->GetComponentLocation();
				Bottom = Start.Z - Capsule->GetScaledCapsuleHalfHeight();
			}
			else if (const FBox Bounds = GameplayBounds(*Actor); Bounds.IsValid)
			{
				Start = Bounds.GetCenter();
				Bottom = Bounds.Min.Z;
			}
			// A character's capsule too, as its movement sweeps it: at a ledge the capsule's rim still stands on the edge
			// when a line down from its centre finds nothing.
			SweptBody = SweepableRoot(*Actor);
			Movement = Character != nullptr ? Character->GetCharacterMovement() : nullptr;
			if (Movement != nullptr)
			{
				WalkableAngle = Movement->GetWalkableFloorAngle();
				FString Mode = StaticEnum<EMovementMode>()->GetNameStringByValue(Movement->MovementMode);
				Mode.RemoveFromStart(TEXT("MOVE_"));
				Entry.MovementMode = Mode;
				Entry.bMovementOnGround = Movement->IsMovingOnGround();
			}
		}
		Entry.Location = Whole(Actor != nullptr ? Actor->GetActorLocation() : PointLocation);
		Entry.BottomZ = Whole(Bottom);

		FHitResult Hit;
		double Height = 0.0;
		bool bFound = false;
		bool bSweptToNothing = false;
		if (SweptBody != nullptr)
		{
			// Drop the body's own shape, as it is turned now: how far it falls before it touches something blocking is
			// its height, exact for any shape and rotation; already overlapping, the depth it is sunk in, as negative.
			const FVector From = SweptBody->GetComponentLocation();
			const FVector To(From.X, From.Y, From.Z - Query.MaxDepth);
			FComponentQueryParams Params(SCENE_QUERY_STAT(PlayCheckSceneProbe));
			Params.bReturnPhysicalMaterial = true;
			Params.AddIgnoredActors(Ignored);
			// Something the body already touches from the side, such as the wall a crate leans on, stops the sweep where
			// it starts but is not under it: push the body out of it sideways, as movement would, and sweep again, a few
			// times at most. Not ignoring it: one mesh's wall and floor are one body, and the sweep reports only its nearest.
			FVector Push = FVector::ZeroVector;
			for (int32 Attempt = 0; Attempt < MaxSideContacts && !bFound; ++Attempt)
			{
				TArray<FHitResult> Hits;
				++InOutQueries;
				World.ComponentSweepMultiByChannel(Hits, SweptBody, From + Push, To + Push, SweptBody->GetComponentQuat(), Query.Channel, Params);
				const FHitResult* const Blocking = Hits.FindByPredicate([](const FHitResult& Each) { return Each.bBlockingHit; });
				if (Blocking == nullptr)
				{
					bSweptToNothing = true;
					break;
				}
				if (Blocking->bStartPenetrating && Blocking->ImpactNormal.Z <= SideContactNormalZ)
				{
					// Normal and PenetrationDepth are the way and distance out; level, so the height stays the same.
					const FVector Across(Blocking->Normal.X, Blocking->Normal.Y, 0.0);
					const double AcrossSize = Across.Size();
					if (AcrossSize < UE_KINDA_SMALL_NUMBER)
					{
						break;
					}
					Push += Across / AcrossSize * (Blocking->PenetrationDepth / AcrossSize + SidePushMargin);
					continue;
				}
				Hit = *Blocking;
				// Already in, the depth is along the surface's normal, so straight down it is that over the normal's Z (above
				// SideContactNormalZ here): exact for a flat surface; on a curved or uneven one, the depth at the contact.
				Height = Hit.bStartPenetrating ? -Hit.PenetrationDepth / Hit.ImpactNormal.Z : Hit.Distance;
				Bottom = Hit.ImpactPoint.Z + Height;
				Entry.BottomZ = Whole(Bottom);
				bFound = true;
			}
		}
		if (bSweptToNothing)
		{
			// Nothing the body blocks is under it: it would fall, even through ground a line down would find.
			return Entry;
		}
		if (!bFound)
		{
			const FVector End(Start.X, Start.Y, Bottom - Query.MaxDepth);
			++InOutQueries;
			if (!World.LineTraceSingleByChannel(Hit, Start, End, Query.Channel, MakeParams(Ignored, /*bTraceComplex=*/false)))
			{
				return Entry;
			}
			Height = Bottom - Hit.ImpactPoint.Z;
		}
		Entry.bHasGround = true;
		Entry.HeightAboveGround = Whole(Height);
		Entry.bGrounded = FMath::Abs(Height) <= Query.GroundedTolerance;
		FPlayCheckSceneHit Ground = DescribeHit(Hit);
		Entry.SlopeDegrees = Ground.SlopeDegrees;
		// The unrounded normal against the floor angle, as the surface's walkable slope override changes it: the test
		// UCharacterMovementComponent::IsWalkable makes, which a character's own movement answers when it can.
		float WalkableZ = FMath::Cos(FMath::DegreesToRadians(static_cast<float>(WalkableAngle)));
		if (const UPrimitiveComponent* const Component = Hit.GetComponent())
		{
			WalkableZ = Component->GetWalkableSlopeOverride().ModifyWalkableFloorZ(WalkableZ);
		}
		Entry.WalkableFloorAngle = Whole(FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<double>(WalkableZ), -1.0, 1.0))));
		if (Movement != nullptr && Hit.bBlockingHit)
		{
			// IsWalkable refuses a hit that starts inside, as movement depenetrates first; the surface is the question here.
			FHitResult AsFloor = Hit;
			AsFloor.bStartPenetrating = false;
			Entry.bWalkable = Movement->IsWalkable(AsFloor);
		}
		else
		{
			Entry.bWalkable = Hit.ImpactNormal.Z >= UE_KINDA_SMALL_NUMBER && Hit.ImpactNormal.Z >= WalkableZ;
		}
		Entry.Ground = MoveTemp(Ground);
		return Entry;
	}
}

TValueOrError<FPlayCheckSceneTrace, FString> TraceScene(UWorld& World, const FPlayCheckSceneTraceQuery& Query)
{
	const double StartSeconds = FPlatformTime::Seconds();
	const bool bToTarget = !Query.To.TrimStartAndEnd().IsEmpty();
	if (TValueOrError<void, FString> Valid = CheckLength(TEXT("Radius"), Query.Radius, /*bAllowZero=*/true); Valid.HasError())
	{
		return MakeError(Valid.StealError());
	}
	if (!bToTarget)
	{
		if (TValueOrError<void, FString> Valid = CheckLength(TEXT("Distance"), Query.Distance, /*bAllowZero=*/false); Valid.HasError())
		{
			return MakeError(Valid.StealError());
		}
	}
	if (TValueOrError<void, FString> Valid = CheckCount(TEXT("MaxHits"), Query.MaxHits, MaxTraceHits); Valid.HasError())
	{
		return MakeError(Valid.StealError());
	}
	if (Query.Direction.ContainsNaN())
	{
		return MakeError(FString(TEXT("Direction must be finite.")));
	}
	TValueOrError<FOrigin, FString> OriginOrError = ResolveOrigin(World, Query.From, TEXT("From"), EOriginPoint::Eyes);
	if (OriginOrError.HasError())
	{
		return MakeError(OriginOrError.StealError());
	}
	const FOrigin Origin = OriginOrError.StealValue();

	FPlayCheckSceneTrace Result;
	Result.Query = Query;
	Result.From = Origin.Point;
	const FVector Start = Origin.Location;
	FVector End;
	const AActor* Target = nullptr;
	if (bToTarget)
	{
		TValueOrError<FSubject, FString> ToOrError = ResolveSubject(World, Query.To, /*bBearingFromView=*/false);
		if (ToOrError.HasError())
		{
			return MakeError(FString::Printf(TEXT("To: %s"), *ToOrError.GetError()));
		}
		const FSubject To = ToOrError.StealValue();
		if (!To.bResolved)
		{
			return MakeError(FString(TEXT("To takes point:X,Y,Z or an actor's name; leave it empty to trace along Direction.")));
		}
		Result.To.Spec = Query.To;
		Result.To.Kind = To.Kind;
		Target = To.Actor;
		if (Target != nullptr)
		{
			SetPointActor(Result.To, *Target);
			End = BoundsCenterOrLocation(*Target);
			Result.To.Note = TEXT("the actor's bounds centre");
		}
		else
		{
			End = To.Location;
			Result.To.Note = To.Kind == EPlayCheckSceneSubjectKind::Camera ? TEXT("the player's view point") : TEXT("the point");
		}
	}
	else
	{
		const FVector Direction = Query.Direction.IsNearlyZero() ? Origin.Facing.Vector() : Query.Direction.GetSafeNormal();
		End = Start + Direction * Query.Distance;
		Result.To.Spec = FString();
		Result.To.Kind = EPlayCheckSceneSubjectKind::Point;
		Result.To.Note = Query.Direction.IsNearlyZero() ? TEXT("Distance along where From faces") : TEXT("Distance along Direction");
	}
	if ((End - Start).IsNearlyZero())
	{
		return MakeError(FString(TEXT("The trace starts and ends at the same place: give a To away from From, or a Direction.")));
	}
	Result.To.Location = Whole(End);
	Result.Direction = Hundredths((End - Start).GetSafeNormal());
	Result.Length = Whole((End - Start).Size());

	const FCollisionQueryParams Params = MakeParams(Origin.Ignored, Query.bTraceComplex);
	const FCollisionShape Shape = Query.Radius > 0.0 ? FCollisionShape::MakeSphere(Query.Radius) : FCollisionShape();
	TArray<FHitResult> Hits;
	TOptional<FHitResult> FirstBlocking;
	if (Query.bAllHits)
	{
		World.SweepMultiByObjectType(Hits, Start, End, FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), Shape, Params);
		// An object-type sweep reports every hit as a touch, and a component's response to the channel can differ from
		// one of its shapes': the channel's own sweep, filtered shape by shape, says what stops it.
		FHitResult ChannelHit;
		if (World.SweepSingleByChannel(ChannelHit, Start, End, FQuat::Identity, Query.Channel, Shape, Params))
		{
			FirstBlocking = ChannelHit;
		}
	}
	else
	{
		World.SweepMultiByChannel(Hits, Start, End, FQuat::Identity, Query.Channel, Shape, Params);
	}
	Hits.StableSort([](const FHitResult& A, const FHitResult& B) { return A.Distance < B.Distance; });
	if (!Query.bAllHits)
	{
		if (const FHitResult* const Blocking = Hits.FindByPredicate([](const FHitResult& Each) { return Each.bBlockingHit; }))
		{
			FirstBlocking = *Blocking;
		}
	}

	for (const FHitResult& Hit : Hits)
	{
		if (Result.Hits.Num() >= Query.MaxHits)
		{
			Result.bTruncated = true;
			break;
		}
		FPlayCheckSceneHit& Described = Result.Hits.Add_GetRef(DescribeHit(Hit));
		if (!Query.bAllHits)
		{
			continue;
		}
		if (!FirstBlocking.IsSet() || Hit.Distance < FirstBlocking->Distance - UE_KINDA_SMALL_NUMBER)
		{
			// The channel passes everything before what stops it, and everything when nothing does.
			Described.bBlocking = false;
		}
		else if (Hit.GetComponent() == FirstBlocking->GetComponent() && FMath::IsNearlyEqual(Hit.Distance, FirstBlocking->Distance, UE_KINDA_SMALL_NUMBER))
		{
			Described.bBlocking = true;
		}
		else
		{
			// Past what stops the channel, no sweep reached it: the component's own response.
			const UPrimitiveComponent* const Component = Hit.GetComponent();
			Described.bBlocking = Component != nullptr && Component->GetCollisionResponseToChannel(Query.Channel) == ECR_Block;
		}
	}
	if (FirstBlocking.IsSet())
	{
		Result.bBlocked = true;
		if (Target != nullptr)
		{
			Result.bReachedTarget = IsPartOf(FirstBlocking->GetActor(), Target);
		}
	}
	if (Target != nullptr && !Result.bReachedTarget.IsSet())
	{
		Result.bReachedTarget = true;
	}
	Result.World = MakeWorldInfo(World);
	Result.Time = MakeTime(World);
	Result.TraceUs = MicrosecondsSince(StartSeconds);
	return MakeValue(MoveTemp(Result));
}

TValueOrError<FPlayCheckSceneSight, FString> CheckLineOfSight(UWorld& World, const FPlayCheckSceneSightQuery& Query)
{
	const double StartSeconds = FPlatformTime::Seconds();
	if (TValueOrError<void, FString> Valid = CheckLength(TEXT("Radius"), Query.Radius, /*bAllowZero=*/true); Valid.HasError())
	{
		return MakeError(Valid.StealError());
	}
	if (TValueOrError<void, FString> Valid = CheckCount(TEXT("MaxTargets"), Query.MaxTargets, MaxTraceResultsCeiling); Valid.HasError())
	{
		return MakeError(Valid.StealError());
	}
	TValueOrError<FOrigin, FString> OriginOrError = ResolveOrigin(World, Query.From, TEXT("From"), EOriginPoint::Eyes);
	if (OriginOrError.HasError())
	{
		return MakeError(OriginOrError.StealError());
	}
	const FOrigin Origin = OriginOrError.StealValue();

	struct FCandidate
	{
		const AActor* Actor = nullptr;
		FVector Center = FVector::ZeroVector;
		double Distance = 0.0;
	};
	const FActorFilter Filter(Query.Classes, Query.Tags, Query.NamePattern.TrimStartAndEnd(), Query.bIncludeEnvironment);
	TArray<FCandidate> Candidates;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		const AActor* const Actor = *It;
		if (!IsCandidate(*Actor, Filter, Origin.Ignored))
		{
			continue;
		}
		const FBox Bounds = GameplayBounds(*Actor);
		const double BoundsDistance = Bounds.IsValid ? FMath::Sqrt(Bounds.ComputeSquaredDistanceToPoint(Origin.Location)) : FVector::Dist(Actor->GetActorLocation(), Origin.Location);
		if (Query.Radius > 0.0 && BoundsDistance > Query.Radius)
		{
			continue;
		}
		const FVector Center = Bounds.IsValid ? Bounds.GetCenter() : Actor->GetActorLocation();
		Candidates.Add({ Actor, Center, FVector::Dist(Center, Origin.Location) });
	}
	Candidates.Sort([](const FCandidate& A, const FCandidate& B)
	{
		return A.Distance != B.Distance ? A.Distance < B.Distance : A.Actor->GetActorNameOrLabel() < B.Actor->GetActorNameOrLabel();
	});

	FPlayCheckSceneSight Result;
	Result.Query = Query;
	Result.From = Origin.Point;
	Result.Stats.Matched = Candidates.Num();
	// Every target, even past MaxTargets: one not listed can still stand in front of one that is.
	TArray<const AActor*> Targets;
	if (Query.bIgnoreOtherTargets)
	{
		for (const FCandidate& Candidate : Candidates)
		{
			AddWithAttached(*Candidate.Actor, Targets);
		}
	}
	const FCollisionQueryParams Params = MakeParams(Origin.Ignored, Query.bTraceComplex);
	for (const FCandidate& Candidate : Candidates)
	{
		if (Result.Targets.Num() >= Query.MaxTargets)
		{
			Result.Stats.bTruncated = true;
			break;
		}
		FPlayCheckSceneSightTarget& Target = Result.Targets.AddDefaulted_GetRef();
		Target.Actor = const_cast<AActor*>(Candidate.Actor);
		Target.Name = Candidate.Actor->GetActorNameOrLabel();
		Target.Id = ObjectIdIfDifferent(*Candidate.Actor, Target.Name);
		Target.Class = ClassDisplayName(*Candidate.Actor->GetClass());
		Target.Kind = ClassifyKind(*Candidate.Actor);
		Target.Location = Whole(Candidate.Actor->GetActorLocation());
		Target.Distance = Whole(Candidate.Distance);
		const double Bearing = BearingDegrees(Candidate.Center - Origin.Location, Origin.Facing.Yaw);
		Target.Bearing = Whole(Bearing);
		Target.Direction = ToDirection(Bearing);
		Target.Sight = TestSight(World, Origin.Location, *Candidate.Actor,
			Query.bIgnoreOtherTargets ? MakeSightParams(Origin.Ignored, Targets, *Candidate.Actor, Query.bTraceComplex) : Params, Query.Channel, Result.Stats.Queries);
	}
	Result.Stats.Returned = Result.Targets.Num();
	Result.World = MakeWorldInfo(World);
	Result.Time = MakeTime(World);
	Result.Stats.TraceUs = MicrosecondsSince(StartSeconds);
	return MakeValue(MoveTemp(Result));
}

TValueOrError<FPlayCheckSceneGround, FString> ProbeGround(UWorld& World, const FPlayCheckSceneGroundQuery& Query)
{
	const double StartSeconds = FPlatformTime::Seconds();
	if (TValueOrError<void, FString> Valid = CheckLength(TEXT("MaxDepth"), Query.MaxDepth, /*bAllowZero=*/false); Valid.HasError())
	{
		return MakeError(Valid.StealError());
	}
	if (TValueOrError<void, FString> Valid = CheckLength(TEXT("GroundedTolerance"), Query.GroundedTolerance, /*bAllowZero=*/true); Valid.HasError())
	{
		return MakeError(Valid.StealError());
	}
	if (TValueOrError<void, FString> Valid = CheckCount(TEXT("MaxActors"), Query.MaxActors, MaxTraceResultsCeiling); Valid.HasError())
	{
		return MakeError(Valid.StealError());
	}

	FPlayCheckSceneGround Result;
	Result.Query = Query;
	const FString NamePattern = Query.NamePattern.TrimStartAndEnd();
	const bool bFiltered = !Query.Classes.IsEmpty() || !Query.Tags.IsEmpty() || !NamePattern.IsEmpty();
	if (!bFiltered)
	{
		TValueOrError<FSubject, FString> SubjectOrError = ResolveSubject(World, Query.Subject, /*bBearingFromView=*/false);
		if (SubjectOrError.HasError())
		{
			return MakeError(FString::Printf(TEXT("Subject: %s"), *SubjectOrError.GetError()));
		}
		const FSubject Subject = SubjectOrError.StealValue();
		if (!Subject.bResolved)
		{
			return MakeError(FString(TEXT("Subject 'none' has nothing to probe under; name a subject, or set Classes, Tags or NamePattern.")));
		}
		// A camera subject has no actor: probe under its view point, past the pawn it views, as traces from it do.
		const bool bCamera = Subject.Kind == EPlayCheckSceneSubjectKind::Camera;
		const AActor* const Actor = bCamera ? nullptr : Subject.Actor;
		TArray<const AActor*> AlsoIgnored;
		if (const APawn* const ViewingPawn = bCamera && Subject.PlayerController != nullptr ? Subject.PlayerController->GetPawn<APawn>() : nullptr)
		{
			AddWithAttached(*ViewingPawn, AlsoIgnored);
		}
		Result.Entries.Add(ProbeOne(World, Actor, Subject.Location, Query, AlsoIgnored, Result.Stats.Queries));
		Result.Stats.Matched = 1;
	}
	else
	{
		// Nearest the viewing player first, so the list stays about what the player is near; by name without one.
		const APlayerController* const Viewer = FindViewingPlayerController(World);
		const APawn* const ViewerPawn = Viewer != nullptr ? Viewer->GetPawn<APawn>() : nullptr;
		const TOptional<FVector> From = ViewerPawn != nullptr ? TOptional<FVector>(ViewerPawn->GetActorLocation()) : TOptional<FVector>();
		const FActorFilter Filter(Query.Classes, Query.Tags, NamePattern, /*bInIncludeEnvironment=*/false);
		TArray<const AActor*> Candidates;
		for (TActorIterator<AActor> It(&World); It; ++It)
		{
			if (IsCandidate(**It, Filter, {}))
			{
				Candidates.Add(*It);
			}
		}
		Candidates.Sort([&From](const AActor& A, const AActor& B)
		{
			if (From.IsSet())
			{
				const double DistanceA = FVector::DistSquared(A.GetActorLocation(), *From);
				const double DistanceB = FVector::DistSquared(B.GetActorLocation(), *From);
				if (DistanceA != DistanceB)
				{
					return DistanceA < DistanceB;
				}
			}
			return A.GetActorNameOrLabel() < B.GetActorNameOrLabel();
		});
		Result.Stats.Matched = Candidates.Num();
		for (const AActor* const Actor : Candidates)
		{
			if (Result.Entries.Num() >= Query.MaxActors)
			{
				Result.Stats.bTruncated = true;
				break;
			}
			Result.Entries.Add(ProbeOne(World, Actor, Actor->GetActorLocation(), Query, {}, Result.Stats.Queries));
		}
	}
	Result.Stats.Returned = Result.Entries.Num();
	Result.World = MakeWorldInfo(World);
	Result.Time = MakeTime(World);
	Result.Stats.TraceUs = MicrosecondsSince(StartSeconds);
	return MakeValue(MoveTemp(Result));
}

TValueOrError<FPlayCheckSceneOverlap, FString> OverlapScene(UWorld& World, const FPlayCheckSceneOverlapQuery& Query)
{
	const double StartSeconds = FPlatformTime::Seconds();
	if (TValueOrError<void, FString> Valid = CheckCount(TEXT("MaxActors"), Query.MaxActors, MaxTraceResultsCeiling); Valid.HasError())
	{
		return MakeError(Valid.StealError());
	}
	FCollisionShape Shape;
	switch (Query.Shape)
	{
	case EPlayCheckSceneOverlapShape::Box:
		if (Query.Extent.ContainsNaN() || Query.Extent.GetMin() <= 0.0)
		{
			return MakeError(FString::Printf(TEXT("Extent must be positive on every axis, got %s."), *Query.Extent.ToString()));
		}
		Shape = FCollisionShape::MakeBox(Query.Extent);
		break;
	case EPlayCheckSceneOverlapShape::Capsule:
		if (TValueOrError<void, FString> Valid = CheckLength(TEXT("Radius"), Query.Radius, /*bAllowZero=*/false); Valid.HasError())
		{
			return MakeError(Valid.StealError());
		}
		if (Query.HalfHeight != 0.0 && (!FMath::IsFinite(Query.HalfHeight) || Query.HalfHeight < Query.Radius))
		{
			return MakeError(FString::Printf(TEXT("HalfHeight must be at least Radius (%g) for a capsule, or 0 for Radius, got %g."), Query.Radius, Query.HalfHeight));
		}
		Shape = FCollisionShape::MakeCapsule(Query.Radius, Query.HalfHeight == 0.0 ? Query.Radius : Query.HalfHeight);
		break;
	default:
		if (TValueOrError<void, FString> Valid = CheckLength(TEXT("Radius"), Query.Radius, /*bAllowZero=*/false); Valid.HasError())
		{
			return MakeError(Valid.StealError());
		}
		Shape = FCollisionShape::MakeSphere(Query.Radius);
		break;
	}
	TValueOrError<FOrigin, FString> CenterOrError = ResolveOrigin(World, Query.Center, TEXT("Center"), EOriginPoint::Location);
	if (CenterOrError.HasError())
	{
		return MakeError(CenterOrError.StealError());
	}
	const FOrigin Center = CenterOrError.StealValue();

	FPlayCheckSceneOverlap Result;
	Result.Query = Query;
	Result.Center = Center.Point;
	const TArray<const AActor*> Excluded = Query.bIncludeCenterActor ? TArray<const AActor*>() : Center.Ignored;
	TArray<FOverlapResult> Overlaps;
	++Result.Stats.Queries;
	World.OverlapMultiByObjectType(Overlaps, Center.Location, FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), Shape,
		MakeParams(Excluded, /*bTraceComplex=*/false));

	struct FCandidate
	{
		const AActor* Actor = nullptr;
		TArray<FString> Components;
		double Distance = 0.0;
		double BoundsDistance = 0.0;
	};
	const FActorFilter Filter(Query.Classes, Query.Tags, Query.NamePattern.TrimStartAndEnd(), Query.bIncludeEnvironment);
	TArray<FCandidate> Candidates;
	TMap<const AActor*, int32> IndexByActor;
	for (const FOverlapResult& Overlap : Overlaps)
	{
		const AActor* const Actor = Overlap.GetActor();
		if (Actor == nullptr)
		{
			continue;
		}
		int32* const Existing = IndexByActor.Find(Actor);
		int32 Index = Existing != nullptr ? *Existing : INDEX_NONE;
		if (Index == INDEX_NONE)
		{
			if (!IsCandidate(*Actor, Filter, Excluded))
			{
				continue;
			}
			FCandidate& Candidate = Candidates.AddDefaulted_GetRef();
			Candidate.Actor = Actor;
			Candidate.Distance = FVector::Dist(Actor->GetActorLocation(), Center.Location);
			const FBox Bounds = GameplayBounds(*Actor);
			Candidate.BoundsDistance = Bounds.IsValid ? FMath::Sqrt(Bounds.ComputeSquaredDistanceToPoint(Center.Location)) : Candidate.Distance;
			Index = Candidates.Num() - 1;
			IndexByActor.Add(Actor, Index);
		}
		if (const UPrimitiveComponent* const Component = Overlap.GetComponent())
		{
			Candidates[Index].Components.AddUnique(Component->GetName());
		}
	}
	Candidates.Sort([](const FCandidate& A, const FCandidate& B)
	{
		if (A.BoundsDistance != B.BoundsDistance) { return A.BoundsDistance < B.BoundsDistance; }
		if (A.Distance != B.Distance) { return A.Distance < B.Distance; }
		return A.Actor->GetActorNameOrLabel() < B.Actor->GetActorNameOrLabel();
	});

	Result.Stats.Matched = Candidates.Num();
	TArray<const AActor*> SightTargets;
	if (Query.bIgnoreOtherTargets)
	{
		for (const FCandidate& Candidate : Candidates)
		{
			AddWithAttached(*Candidate.Actor, SightTargets);
		}
	}
	const FCollisionQueryParams SightParams = MakeParams(Center.Ignored, /*bTraceComplex=*/false);
	for (FCandidate& Candidate : Candidates)
	{
		if (Result.Actors.Num() >= Query.MaxActors)
		{
			Result.Stats.bTruncated = true;
			break;
		}
		const AActor& Actor = *Candidate.Actor;
		FPlayCheckSceneOverlapEntry& Entry = Result.Actors.AddDefaulted_GetRef();
		Entry.Actor = const_cast<AActor*>(&Actor);
		Entry.Name = Actor.GetActorNameOrLabel();
		Entry.Id = ObjectIdIfDifferent(Actor, Entry.Name);
		Entry.Class = ClassDisplayName(*Actor.GetClass());
		Entry.Kind = ClassifyKind(Actor);
		Entry.Location = Whole(Actor.GetActorLocation());
		Entry.Distance = Whole(Candidate.Distance);
		Entry.BoundsDistance = Whole(Candidate.BoundsDistance);
		const FVector Delta = Actor.GetActorLocation() - Center.Location;
		Entry.HeightDelta = Whole(Delta.Z);
		const double Bearing = BearingDegrees(Delta, Center.Facing.Yaw);
		Entry.Bearing = Whole(Bearing);
		Entry.Direction = ToDirection(Bearing);
		Entry.Components = MoveTemp(Candidate.Components);
		// The centre's own actor cannot be seen from inside itself, so it gets no sight check when listed.
		if (Query.bCheckLineOfSight && !Center.Ignored.Contains(&Actor))
		{
			Entry.Sight = TestSight(World, Center.Location, Actor,
				Query.bIgnoreOtherTargets ? MakeSightParams(Center.Ignored, SightTargets, Actor, /*bTraceComplex=*/false) : SightParams, Query.SightChannel, Result.Stats.Queries);
		}
	}
	Result.Stats.Returned = Result.Actors.Num();
	Result.World = MakeWorldInfo(World);
	Result.Time = MakeTime(World);
	Result.Stats.TraceUs = MicrosecondsSince(StartSeconds);
	return MakeValue(MoveTemp(Result));
}
}
