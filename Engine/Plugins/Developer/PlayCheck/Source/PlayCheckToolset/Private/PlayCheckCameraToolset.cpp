// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckCameraToolset.h"
#include "PlayCheckToolsetErrors.h"
#include "Camera/CameraActor.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlayCheckCameraToolset)

namespace UE::PlayCheckToolset
{
// File-local. A unity build compiles several toolset files as one translation unit, where an anonymous
// namespace no longer keeps them apart: a name here must not repeat one in another toolset file, and a
// helper two files need lives in PlayCheckToolsetErrors.
namespace
{
	// One targeted player and the camera director of its own world.
	struct FPlayerDirector
	{
		FPlayCheckPlayer Player;
		UPlayCheckCameraDirectorSubsystem* Director = nullptr;
	};

	UPlayCheckCameraDirectorSubsystem* RequireDirector(const FPlayCheckPlayer& Player)
	{
		UWorld& World = GetPlayerWorld(Player);
		UPlayCheckCameraDirectorSubsystem* const Director = World.GetSubsystem<UPlayCheckCameraDirectorSubsystem>();
		if (Director == nullptr)
		{
			RaiseToolError(FString::Printf(TEXT("Player %d's world '%s' is being torn down and has no camera director any more -- call again once play has started."),
				Player.Number, *World.GetName()));
		}
		return Director;
	}

	// Every named player's own director, resolved before any of them is touched. Directors of players not
	// named are never called.
	bool RequireDirectors(const TOptional<TArray<int32>>& Players, TArray<FPlayerDirector>& OutDirectors)
	{
		TArray<FPlayCheckPlayer> Targets;
		if (!RequirePlayers(Players, Targets))
		{
			return false;
		}
		for (const FPlayCheckPlayer& Player : Targets)
		{
			UPlayCheckCameraDirectorSubsystem* const Director = RequireDirector(Player);
			if (Director == nullptr)
			{
				return false;
			}
			OutDirectors.Add({ Player, Director });
		}
		return true;
	}

	// RequireDirectors for a tool that amends a shot: every targeted player must have one armed, with its
	// camera still alive. The director would otherwise end a later player's shot after earlier players were
	// already amended.
	bool RequireArmedDirectors(const TOptional<TArray<int32>>& Players, const TCHAR* const ToolName, TArray<FPlayerDirector>& OutDirectors)
	{
		if (!RequireDirectors(Players, OutDirectors))
		{
			return false;
		}
		for (const FPlayerDirector& Target : OutDirectors)
		{
			if (!Target.Director->IsShotArmed())
			{
				RaiseToolError(FString::Printf(TEXT("%s: player %d has no armed shot -- StageCamera for it first."), ToolName, Target.Player.Number));
				return false;
			}
			if (!IsValid(Target.Director->GetStagedCamera()))
			{
				RaiseToolError(FString::Printf(TEXT("%s: player %d's staged camera no longer exists, so its shot is ending -- StageCamera for it again; no player was changed."),
					ToolName, Target.Player.Number));
				return false;
			}
		}
		return true;
	}

	bool RequireFinite(const TCHAR* const What, const double Value)
	{
		if (!FMath::IsFinite(Value))
		{
			RaiseToolError(FString::Printf(TEXT("%s must be a finite number, got %g."), What, Value));
			return false;
		}
		return true;
	}

	bool RequireFiniteVector(const TCHAR* const What, const FVector& Value)
	{
		if (Value.ContainsNaN())
		{
			RaiseToolError(FString::Printf(TEXT("%s must be finite, got %s."), What, *Value.ToString()));
			return false;
		}
		return true;
	}

	bool RequireFiniteRotator(const TCHAR* const What, const FRotator& Value)
	{
		if (Value.ContainsNaN())
		{
			RaiseToolError(FString::Printf(TEXT("%s must be finite, got %s."), What, *Value.ToString()));
			return false;
		}
		return true;
	}

	// The director clamps a budget beyond its ceiling and logs it, which a tool caller never sees, so
	// the ceiling is refused here by name instead.
	bool RequireShotBudget(const TCHAR* const What, const int32 Frames, const float Seconds)
	{
		if (Frames < 0 || Frames > UPlayCheckCameraDirectorSubsystem::MaxShotFrames)
		{
			RaiseToolError(FString::Printf(TEXT("%s frames must be in 0..%d, got %d."), What, UPlayCheckCameraDirectorSubsystem::MaxShotFrames, Frames));
			return false;
		}
		if (!FMath::IsFinite(Seconds) || Seconds < 0.0f || Seconds > UPlayCheckCameraDirectorSubsystem::MaxShotSeconds)
		{
			RaiseToolError(FString::Printf(TEXT("%s seconds must be in 0..%g, got %g."), What, UPlayCheckCameraDirectorSubsystem::MaxShotSeconds, Seconds));
			return false;
		}
		return true;
	}

	bool RequireLensValue(const TCHAR* const What, const double Value)
	{
		if (!RequireFinite(What, Value))
		{
			return false;
		}
		if (Value == 0.0)
		{
			RaiseToolError(FString::Printf(TEXT("%s must not be 0 -- pass a negative value to leave it unchanged."), What));
			return false;
		}
		return true;
	}

	bool RequireSubjectPlayer(const int32 SubjectPlayer)
	{
		if (SubjectPlayer < -1)
		{
			RaiseToolError(FString::Printf(TEXT("SubjectPlayer must be a player number (0 or more), or -1 to match by class and name; got %d."), SubjectPlayer));
			return false;
		}
		return true;
	}

	bool ReportRefusal(const bool bAccepted, const TCHAR* const What, const int32 PlayerNumber)
	{
		if (!bAccepted)
		{
			RaiseToolError(FString::Printf(TEXT("The camera director refused %s for player %d; the PlayCheck log says why."), What, PlayerNumber));
		}
		return bAccepted;
	}

	// SubjectPlayer N's pawn as the filming player's own world replicates it, filtered by ActorClass. Null,
	// with the tool error raised, when it cannot be found or is not of that class.
	USceneComponent* ResolvePlayerSubject(const FPlayCheckPlayer& FilmingPlayer, const UPlayCheckCameraDirectorSubsystem& Director,
		const TSubclassOf<AActor> ActorClass, const int32 SubjectPlayer, const FName SocketName)
	{
		FString Error;
		APawn* const Pawn = UE::PlayCheck::FindPlayerPawnInWorld(SubjectPlayer, GetPlayerWorld(FilmingPlayer), Error);
		if (Pawn == nullptr)
		{
			RaiseToolError(FString::Printf(TEXT("SubjectPlayer %d, filmed from player %d: %s."), SubjectPlayer, FilmingPlayer.Number, *Error));
			return nullptr;
		}
		if (!Pawn->IsA(ActorClass))
		{
			RaiseToolError(FString::Printf(TEXT("Player %d's pawn %s is a %s, not a %s -- pass /Script/Engine.Pawn to accept any pawn."),
				SubjectPlayer, *Pawn->GetName(), *Pawn->GetClass()->GetName(), *ActorClass->GetName()));
			return nullptr;
		}
		USceneComponent* const Component = Director.ResolveSubjectComponentOnActor(*Pawn, SocketName);
		if (Component == nullptr)
		{
			RaiseToolError(FString::Printf(TEXT("Player %d's pawn %s has no scene root to frame."), SubjectPlayer, *Pawn->GetName()));
		}
		UE_LOGF(LogPlayCheckToolset, Log, "subject player %d resolved in player %d's world to %ls (%ls)", SubjectPlayer, FilmingPlayer.Number,
			*Pawn->GetName(), *GetNameSafe(Component));
		return Component;
	}

	// ResolveSubject's record of what one player's world resolved; Component is null when nothing matched there.
	FPlayCheckSubjectInfo DescribeResolvedSubject(const FPlayCheckPlayer& Player, const USceneComponent* const Component)
	{
		FPlayCheckSubjectInfo Info;
		Info.Player = UE::PlayCheck::MakePlayerRef(Player);
		Info.bResolved = Component != nullptr;
		if (Info.bResolved)
		{
			const AActor* const Owner = Component->GetOwner();
			check(Owner);
			const APawn* const Pawn = Cast<APawn>(Owner);
			Info.Component = Component->GetName();
			Info.ComponentClass = Component->GetClass()->GetName();
			Info.Actor = Owner->GetName();
			Info.ActorClass = Owner->GetClass()->GetName();
			Info.PawnOfPlayer = Pawn != nullptr ? UE::PlayCheck::FindPlayerNumberForPawn(*Pawn) : INDEX_NONE;
		}
		return Info;
	}

	// The first targeted player's JSON object with its "player" number, and with several players a "players"
	// array holding every player's object, each with its own "player" key.
	FString CombineShotJson(const TArray<FPlayerDirector>& Directors, const TFunctionRef<FString(const UPlayCheckCameraDirectorSubsystem&)> ReadJson)
	{
		check(!Directors.IsEmpty());
		TArray<TSharedPtr<FJsonObject>> PlayerObjects;
		for (const FPlayerDirector& Target : Directors)
		{
			TSharedPtr<FJsonObject> PlayerObject;
			const FString DirectorJson = ReadJson(*Target.Director);
			const bool bParsed = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(DirectorJson), PlayerObject) && PlayerObject.IsValid();
			if (!ensureMsgf(bParsed, TEXT("the camera director of player %d wrote JSON that does not parse: %s"), Target.Player.Number, *DirectorJson))
			{
				PlayerObject = MakeShared<FJsonObject>();
			}
			PlayerObject->SetNumberField(TEXT("player"), Target.Player.Number);
			PlayerObjects.Add(PlayerObject);
		}
		const TSharedRef<FJsonObject> Combined = MakeShared<FJsonObject>(*PlayerObjects[0]);
		if (PlayerObjects.Num() > 1)
		{
			TArray<TSharedPtr<FJsonValue>> PlayerValues;
			for (const TSharedPtr<FJsonObject>& PlayerObject : PlayerObjects)
			{
				PlayerValues.Add(MakeShared<FJsonValueObject>(PlayerObject));
			}
			Combined->SetArrayField(TEXT("players"), PlayerValues);
		}
		FString Text;
		FJsonSerializer::Serialize(Combined, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
		return Text;
	}
}
}

FPlayCheckResolvedSubjects UPlayCheckCameraToolset::ResolveSubject(const TSubclassOf<AActor> ActorClass, const FString& NameFilter, const FString& SocketName,
	const int32 SubjectPlayer, const TOptional<TArray<int32>>& Players)
{
	FPlayCheckResolvedSubjects Result;
	if (ActorClass == nullptr)
	{
		UE::PlayCheckToolset::RaiseToolError(TEXT("ActorClass must name an actor class, e.g. /Script/Engine.Character."));
		return Result;
	}
	if (!UE::PlayCheckToolset::RequireSubjectPlayer(SubjectPlayer))
	{
		return Result;
	}
	if (SubjectPlayer >= 0 && !NameFilter.IsEmpty())
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("NameFilter must be empty with SubjectPlayer %d: the subject is that player's own pawn."), SubjectPlayer));
		return Result;
	}
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireDirectors(Players, Targets))
	{
		return Result;
	}

	// Each player's subject is resolved in its own world, the way StageCamera resolves it for that player's shot.
	const FName Socket(*SocketName);
	TArray<FPlayCheckSubjectInfo> Subjects;
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		const USceneComponent* Component = nullptr;
		if (SubjectPlayer >= 0)
		{
			Component = UE::PlayCheckToolset::ResolvePlayerSubject(Target.Player, *Target.Director, ActorClass, SubjectPlayer, Socket);
			if (Component == nullptr)
			{
				return Result;
			}
		}
		else
		{
			Component = Target.Director->ResolveSubjectComponent(ActorClass, NameFilter, Socket);
		}
		const FPlayCheckSubjectInfo& Subject = Subjects.Add_GetRef(UE::PlayCheckToolset::DescribeResolvedSubject(Target.Player, Component));
		const FString WhosePawn = Subject.PawnOfPlayer != INDEX_NONE ? FString::Printf(TEXT("player %d's pawn"), Subject.PawnOfPlayer) : FString(TEXT("no live player's pawn"));
		const FString Outcome = Subject.bResolved ? FString::Printf(TEXT("%s.%s, %s"), *Subject.Actor, *Subject.Component, *WhosePawn) : FString(TEXT("nothing matched"));
		UE_LOGF(LogPlayCheckToolset, Log, "ResolveSubject: class %ls, name filter '%ls', subject player %d, socket '%ls' in player %d's world: %ls",
			*ActorClass->GetName(), *NameFilter, SubjectPlayer, *SocketName, Target.Player.Number, *Outcome);
	}
	Result.bResolved = !Subjects.ContainsByPredicate([](const FPlayCheckSubjectInfo& Subject) { return !Subject.bResolved; });
	Result.Subjects = MoveTemp(Subjects);
	return Result;
}

FPlayCheckStagedShots UPlayCheckCameraToolset::StageCamera(const TSubclassOf<AActor> ActorClass, const FVector Offset, const FString& NameFilter,
	const FString& SocketName, const int32 Frames, const float Seconds, const int32 SubjectPlayer, const TOptional<TArray<int32>>& Players,
	const TOptional<FRotator>& OptionalRotation)
{
	FPlayCheckStagedShots Result;
	const FRotator Rotation = OptionalRotation.Get(FRotator::ZeroRotator);
	if (!UE::PlayCheckToolset::RequireFiniteVector(TEXT("Offset"), Offset) || !UE::PlayCheckToolset::RequireFiniteRotator(TEXT("Rotation"), Rotation)
		|| !UE::PlayCheckToolset::RequireShotBudget(TEXT("StageCamera"), Frames, Seconds))
	{
		return Result;
	}
	if (Frames == 0 && Seconds == 0.0f)
	{
		UE::PlayCheckToolset::RaiseToolError(TEXT("A staged shot needs a budget: pass Frames > 0 or Seconds > 0, or it would outlive the session that armed it."));
		return Result;
	}
	if (ActorClass == nullptr)
	{
		UE::PlayCheckToolset::RaiseToolError(TEXT("ActorClass must name an actor class, e.g. /Script/Engine.Character."));
		return Result;
	}
	if (!UE::PlayCheckToolset::RequireSubjectPlayer(SubjectPlayer))
	{
		return Result;
	}
	if (SubjectPlayer >= 0 && !NameFilter.IsEmpty())
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("NameFilter must be empty with SubjectPlayer %d: the subject is that player's own pawn."), SubjectPlayer));
		return Result;
	}
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireDirectors(Players, Targets))
	{
		return Result;
	}

	// Every player's view and subject are resolved before any shot is staged, so a refusal stages nothing.
	const FName Socket(*SocketName);
	TArray<USceneComponent*> Subjects;
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		USceneComponent* Component = nullptr;
		if (SubjectPlayer >= 0)
		{
			Component = UE::PlayCheckToolset::ResolvePlayerSubject(Target.Player, *Target.Director, ActorClass, SubjectPlayer, Socket);
			if (Component == nullptr)
			{
				return Result;
			}
		}
		else
		{
			Component = Target.Director->ResolveSubjectComponent(ActorClass, NameFilter, Socket);
			if (Component == nullptr)
			{
				UE::PlayCheckToolset::RaiseToolError(FString::Printf(
					TEXT("No subject in player %d's world matches class %s with name filter '%s' -- stage it at a moment the thing to film exists."),
					Target.Player.Number, *ActorClass->GetPathName(), *NameFilter));
				return Result;
			}
		}
		// Every refusal the director can still make is made here, before any player's shot is staged or stopped.
		FString Refusal;
		if (!Target.Director->CanStageCamera(Component, Refusal))
		{
			UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("StageCamera for player %d: %s -- no shot was staged."), Target.Player.Number, *Refusal));
			return Result;
		}
		Subjects.Add(Component);
	}

	// Every shot is staged in one loop inside this call, so all of them arm on the same tick.
	TArray<FPlayCheckPlayer> FilmingPlayers;
	for (int32 TargetIndex = 0; TargetIndex < Targets.Num(); ++TargetIndex)
	{
		const UE::PlayCheckToolset::FPlayerDirector& Target = Targets[TargetIndex];
		USceneComponent* const Subject = Subjects[TargetIndex];
		const bool bStaged = Target.Director->StageCamera(Subject, Socket, Offset, Rotation, Frames, Seconds);
		// Every refusal StageCamera makes was checked above, by CanStageCamera or on the numbers.
		check(bStaged);
		FPlayCheckStagedShot& Shot = Result.Shots.AddDefaulted_GetRef();
		Shot.Player = UE::PlayCheck::MakePlayerRef(Target.Player);
		Shot.StagedCamera = GetNameSafe(Target.Director->GetStagedCamera());
		Shot.SubjectActor = GetNameSafe(Subject->GetOwner());
		Shot.SubjectComponent = Subject->GetName();
		Shot.StartFrame = static_cast<int64>(GFrameCounter);
		const FPlayCheckViewTargetPrimitives& ViewTargetPrimitives = Target.Director->GetPriorViewTargetPrimitives();
		Shot.HiddenOwnerOnly = ViewTargetPrimitives.OwnerOnly;
		Shot.FirstPersonUnscaled = ViewTargetPrimitives.FirstPersonUnscaled;
		Shot.OwnerNoSeeShown = ViewTargetPrimitives.OwnerNoSee;
		FilmingPlayers.Add(Target.Player);
		UE_LOGF(LogPlayCheckToolset, Log, "StageCamera: player %d films %ls (%ls) from %ls on frame %lld", Target.Player.Number, *Shot.SubjectActor,
			*Shot.SubjectComponent, *Shot.StagedCamera, Shot.StartFrame);
	}
	Result.bArmed = true;
	Result.OtherPlayers = UE::PlayCheckToolset::ListOtherPlayers(FilmingPlayers);
	return Result;
}

bool UPlayCheckCameraToolset::TrackSubject(const FVector Offset, const EPlayCheckTrackAnchor Anchor, const double Radius, const int32 Frames, const float Seconds,
	const TOptional<TArray<int32>>& Players)
{
	if (!UE::PlayCheckToolset::RequireFiniteVector(TEXT("Offset"), Offset) || !UE::PlayCheckToolset::RequireFinite(TEXT("Radius"), Radius)
		|| !UE::PlayCheckToolset::RequireShotBudget(TEXT("TrackSubject"), Frames, Seconds))
	{
		return false;
	}
	if (Radius < 0.0)
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("Radius must not be negative, got %g."), Radius));
		return false;
	}
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireArmedDirectors(Players, TEXT("TrackSubject"), Targets))
	{
		return false;
	}
	// Through the request so a left-out Anchor stays out: the positional director verb treats every
	// anchor it receives as named, and would move a staged ActorOrigin shot onto the bounds origin.
	FPlayCheckCameraTrackRequest Request;
	Request.Offset = Offset;
	Request.bOffsetSet = !Offset.IsNearlyZero();
	Request.bAnchorSet = Anchor != EPlayCheckTrackAnchor::Unchanged;
	Request.Anchor = Anchor == EPlayCheckTrackAnchor::ActorOrigin ? EPlayCheckFramingAnchor::ActorOrigin : EPlayCheckFramingAnchor::StableBounds;
	Request.FramingRadius = Radius;
	Request.bFramingRadiusSet = Radius > 0.0;
	Request.Frames = Frames;
	Request.Seconds = Seconds;
	// Whether a radius has a direction to scale depends on each player's own armed offset, so every player is checked
	// before any shot is amended.
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		FString Refusal;
		if (!Target.Director->CanTrackSubject(Request, Refusal))
		{
			UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("TrackSubject for player %d: %s -- no player was changed."), Target.Player.Number, *Refusal));
			return false;
		}
	}
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		const bool bTracked = Target.Director->TrackSubjectFromRequest(Request);
		// Every refusal TrackSubjectFromRequest makes was checked above, by RequireArmedDirectors or CanTrackSubject.
		check(bTracked);
	}
	return true;
}

bool UPlayCheckCameraToolset::OrbitSubject(const double Radius, const double ArcDegrees, const double ElevationDegrees, const int32 Frames, const float Seconds,
	const TOptional<TArray<int32>>& Players)
{
	if (!UE::PlayCheckToolset::RequireFinite(TEXT("Radius"), Radius) || !UE::PlayCheckToolset::RequireFinite(TEXT("ArcDegrees"), ArcDegrees)
		|| !UE::PlayCheckToolset::RequireFinite(TEXT("ElevationDegrees"), ElevationDegrees)
		|| !UE::PlayCheckToolset::RequireShotBudget(TEXT("OrbitSubject"), Frames, Seconds))
	{
		return false;
	}
	if (Radius <= 0.0)
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("Radius must be greater than 0, got %g."), Radius));
		return false;
	}
	if (FMath::Abs(ElevationDegrees) > UPlayCheckCameraDirectorSubsystem::MaxOrbitElevationDegrees)
	{
		UE::PlayCheckToolset::RaiseToolError(FString::Printf(TEXT("ElevationDegrees must be within +/-%g, got %g."),
			UPlayCheckCameraDirectorSubsystem::MaxOrbitElevationDegrees, ElevationDegrees));
		return false;
	}
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireArmedDirectors(Players, TEXT("OrbitSubject"), Targets))
	{
		return false;
	}
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		if (!UE::PlayCheckToolset::ReportRefusal(Target.Director->OrbitSubject(Radius, ArcDegrees, ElevationDegrees, Frames, Seconds), TEXT("OrbitSubject"),
			Target.Player.Number))
		{
			return false;
		}
	}
	return true;
}

bool UPlayCheckCameraToolset::SetLens(const double FieldOfViewDegrees, const double AspectRatio, const EPlayCheckLensProjection Projection,
	const double OrthoWidth, const double NearClip, const TOptional<TArray<int32>>& Players)
{
	if (!UE::PlayCheckToolset::RequireLensValue(TEXT("FieldOfViewDegrees"), FieldOfViewDegrees)
		|| !UE::PlayCheckToolset::RequireLensValue(TEXT("AspectRatio"), AspectRatio)
		|| !UE::PlayCheckToolset::RequireLensValue(TEXT("OrthoWidth"), OrthoWidth)
		|| !UE::PlayCheckToolset::RequireLensValue(TEXT("NearClip"), NearClip))
	{
		return false;
	}
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireArmedDirectors(Players, TEXT("SetLens"), Targets))
	{
		return false;
	}
	TArray<const UPlayCheckCameraDirectorSubsystem*> SameCallDirectors;
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		SameCallDirectors.Add(Target.Director);
	}
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		FString Refusal;
		if (!Target.Director->SetLensWithReason(FieldOfViewDegrees, AspectRatio, Projection != EPlayCheckLensProjection::Unchanged,
			Projection == EPlayCheckLensProjection::Orthographic, OrthoWidth, NearClip, false, false, Refusal, SameCallDirectors))
		{
			// The near clip plane's single owner names the player and value holding it; other refusals are in the log.
			UE::PlayCheckToolset::RaiseToolError(Refusal.IsEmpty()
				? FString::Printf(TEXT("The camera director refused SetLens for player %d; the PlayCheck log says why."), Target.Player.Number)
				: FString::Printf(TEXT("SetLens for player %d: %s"), Target.Player.Number, *Refusal));
			return false;
		}
	}
	return true;
}

bool UPlayCheckCameraToolset::SetAspectConstraint(const bool bConstrain, const TOptional<TArray<int32>>& Players)
{
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireArmedDirectors(Players, TEXT("SetAspectConstraint"), Targets))
	{
		return false;
	}
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		if (!UE::PlayCheckToolset::ReportRefusal(Target.Director->SetLens(-1.0, -1.0, false, false, -1.0, -1.0, true, bConstrain), TEXT("SetAspectConstraint"),
			Target.Player.Number))
		{
			return false;
		}
	}
	return true;
}

bool UPlayCheckCameraToolset::StopShot(const TOptional<TArray<int32>>& Players)
{
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireDirectors(Players, Targets))
	{
		return false;
	}
	bool bAnyStopped = false;
	for (const UE::PlayCheckToolset::FPlayerDirector& Target : Targets)
	{
		const bool bStopped = Target.Director->StopShot();
		UE_LOGF(LogPlayCheckToolset, Log, "StopShot: player %d %ls", Target.Player.Number, bStopped ? TEXT("stopped its shot") : TEXT("had no shot armed"));
		bAnyStopped = bAnyStopped || bStopped;
	}
	return bAnyStopped;
}

FString UPlayCheckCameraToolset::GetShotStatus(const TOptional<TArray<int32>>& Players)
{
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireDirectors(Players, Targets))
	{
		return FString();
	}
	return UE::PlayCheckToolset::CombineShotJson(Targets, [](const UPlayCheckCameraDirectorSubsystem& Director) { return Director.GetShotStatus(); });
}

FString UPlayCheckCameraToolset::GetShotDiagnostics(const TOptional<TArray<int32>>& Players)
{
	TArray<UE::PlayCheckToolset::FPlayerDirector> Targets;
	if (!UE::PlayCheckToolset::RequireDirectors(Players, Targets))
	{
		return FString();
	}
	return UE::PlayCheckToolset::CombineShotJson(Targets, [](const UPlayCheckCameraDirectorSubsystem& Director) { return Director.GetShotDiagnostics(); });
}
