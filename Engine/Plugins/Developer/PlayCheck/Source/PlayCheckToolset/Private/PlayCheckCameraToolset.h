// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckCameraDirectorSubsystem.h"
#include "PlayCheckPlayers.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "PlayCheckCameraToolset.generated.h"

class AActor;

/** Which projection SetLens leaves the staged camera in. */
UENUM(BlueprintType)
enum class EPlayCheckLensProjection : uint8
{
	/** Keep the projection the shot already has. */
	Unchanged,
	Perspective,
	Orthographic,
};

/** What TrackSubject frames around. */
UENUM(BlueprintType)
enum class EPlayCheckTrackAnchor : uint8
{
	/** Keep the anchor the shot already has: ActorOrigin after StageCamera. */
	Unchanged,
	/** The subject's collision bounds (excludes weapons, capes and particles); ignores the socket. */
	StableBounds,
	/** The subject's own transform, or its socket's. */
	ActorOrigin,
};

/** What a subject query resolved to in one player's world. Every field is present whether or not it resolved. */
USTRUCT(BlueprintType)
struct FPlayCheckSubjectInfo
{
	GENERATED_BODY()

	/** Whether any actor matched in this player's world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bResolved = false;

	/** The resolved scene component's name, empty when nothing resolved. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Component;

	/** The resolved component's class. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString ComponentClass;

	/** The matched actor's name, as this player's world names it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Actor;

	/** The matched actor's class. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString ActorClass;

	/** The player whose pawn the matched actor is, the same number in every world (what SubjectPlayer takes); -1 when it is no live player's pawn (a bot, a prop, a player in another process) or nothing matched. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 PawnOfPlayer = INDEX_NONE;

	/** The player in whose world the query ran. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckPlayerRef Player;
};

/** What ResolveSubject resolved: one subject per player whose world it queried. */
USTRUCT(BlueprintType)
struct FPlayCheckResolvedSubjects
{
	GENERATED_BODY()

	/** True when a subject resolved in every queried player's world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bResolved = false;

	/** One per queried player, ascending by player number: what StageCamera with the same arguments films for that player. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckSubjectInfo> Subjects;
};

/** One player's staged shot. */
USTRUCT(BlueprintType)
struct FPlayCheckStagedShot
{
	GENERATED_BODY()

	/** The player whose view the shot took. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckPlayerRef Player;

	/** The staged camera's actor name, which DescribeViewTarget reports as the camera the player's view draws from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString StagedCamera;

	/** The subject actor, as that player's own world holds it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString SubjectActor;

	/** The subject's scene component the offset is held to. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString SubjectComponent;

	/** The engine frame the shot was armed on; every shot one call stages shares it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int64 StartFrame = 0;

	/** Primitives the player's view target owns that the engine draws only for their owner's view, as Actor.Component: hidden from this shot, which films as an observer. A first-person weapon is the usual one; film the player's own camera, without StageCamera, to see it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> HiddenOwnerOnly;

	/** First-person primitives the player's view target owns that are not owner-only, as Actor.Component: drawn in this shot at their true place and size, without the first-person field of view and scale. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> FirstPersonUnscaled;

	/** Primitives the player's view target owns that its own view never draws (a first-person character's world-space body), as Actor.Component: drawn in this shot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> OwnerNoSeeShown;
};

/** What StageCamera armed: one shot per player it filmed for. */
USTRUCT(BlueprintType)
struct FPlayCheckStagedShots
{
	GENERATED_BODY()

	/** True once every targeted player's shot is armed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bArmed = false;

	/** One shot per targeted player, ascending by player number. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckStagedShot> Shots;

	/** Every live player whose view this call left alone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<int32> OtherPlayers;
};

/**
 * Stages PlayCheck's own camera in the running game, following, framing or orbiting a pawn or actor with its own lens,
 * so a capture does not depend on the project's camera. A shot ends when its frame or world-second budget runs out and
 * the view cuts back to the game's camera, so budget it past the capture's end. The budget counts from StageCamera, not
 * from the capture, so stage just before capturing, or extend it with an amending call's budget; once a shot has ended,
 * the tools that amend it are refused until StageCamera arms another (GetShotStatus says whether one is armed). Units are
 * centimetres and degrees.
 * In the editor, read the PlayCheck skill (AgentSkillToolset) first.
 */
UCLASS(MinimalAPI)
class UPlayCheckCameraToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Reports what a subject query resolves to right now in each player's world, and changes nothing. Call it before
	 * StageCamera, with the same arguments: a query that matches the wrong thing produces perfectly framed footage of it.
	 * Each client names the actors it holds itself, so in a multi-client session one name or class can match a different
	 * character in each player's world: PawnOfPlayer says whose character each match is, and SubjectPlayer picks the same
	 * character in every world.
	 * @param ActorClass The actor class to match, e.g. /Script/Engine.Character or a Blueprint class path.
	 * @param NameFilter Case-insensitive substring of the actor's name as each queried world names it; empty matches any actor of the class.
	 * @param SocketName Socket or bone on the matched component (a foot, a muzzle); empty for the component itself.
	 * @param SubjectPlayer 0 or more to resolve that player's pawn, as each queried player's world replicates it, refusing the call (with the reason) when a queried world does not hold it; ActorClass then filters it (/Script/Engine.Pawn accepts any) and NameFilter must be empty. -1 matches by class and name.
	 * @param Players Player numbers (ListPlayers) whose worlds are queried, each on its own, as StageCamera's Players are; empty is the first client.
	 * @return One subject per queried player.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckResolvedSubjects ResolveSubject(TSubclassOf<AActor> ActorClass, const FString& NameFilter = TEXT(""), const FString& SocketName = TEXT(""),
		int32 SubjectPlayer = -1, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Spawns a capture-owned camera holding a rigid offset to a subject, and draws the player's view from it. The player
	 * keeps its own view target, so its aim, shots and throws still follow its own camera. The lens
	 * inherits the subject's orientation, turned by Rotation: it looks the way the subject faces, not at the subject, so an
	 * offset alone can film open sky. To aim it at the subject from that bearing, follow with OrbitSubject with a zero arc.
	 * When the budget runs out mid-capture the footage cuts back to the game's camera,
	 * so budget past the capture's end. Calling it while a shot is armed restages. The shot films as an observer: the
	 * engine hides the pawn's owner-only meshes (a first-person weapon), and each shot's HiddenOwnerOnly names them;
	 * to film a first-person view, use the player's own camera without StageCamera. Staging or restaging is a camera cut:
	 * lighting is right at once, but the first 1-2 frames after it are soft while antialiasing (TSR) history rebuilds. A
	 * capture started after staging discards them in its warm-up (bSettleLighting's, on by default, or WarmupFrames); a
	 * capture without a warm-up, or a shot restaged mid-capture, records them, so judge fine detail (text, edges) from the
	 * frames after.
	 * @param ActorClass The subject's actor class.
	 * @param Offset Offset from the subject in its own frame, in cm: with SocketName empty the actor's (x forward, y right, z up), e.g. {x:-400, y:0, z:80} for behind and above. With SocketName, the socket's or bone's own frame, which rarely matches the actor's (a character's mesh is usually turned 90 degrees, and each bone has its own); place the lens with OrbitSubject instead.
	 * @param NameFilter Case-insensitive substring of the subject actor's name as each filming player's world names it, or empty for any.
	 * @param SocketName Socket or bone on the subject, or empty.
	 * @param Frames Ticks to film for, at most 7200, or 0 to budget on seconds alone.
	 * @param Seconds World seconds to film for, at most 120, or 0 to budget on frames alone. One of the two must be positive; whichever runs out first ends the shot.
	 * @param SubjectPlayer 0 or more to film that player's pawn, as each filming player's own world replicates it (the way to pick one character out of several); ActorClass then filters it (/Script/Engine.Pawn accepts any) and NameFilter must be empty. -1 matches by class and name.
	 * @param Players Player numbers whose views film the shot, as ListPlayers reports them, each with its own shot; empty is the first client. A player no call names keeps its own view.
	 * @param Rotation The lens's rotation from the subject's own orientation, in degrees, turning it in place where Offset puts it: unset or all zeros looks the way the subject faces; {pitch:-10, yaw:0, roll:0} looks slightly down. Give all three axes as named keys, never a list.
	 * @return One shot per player, all armed on the same tick; nothing is staged when any player is refused.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = "", CPP_Default_Rotation = ""), Category = "PlayCheck")
	static FPlayCheckStagedShots StageCamera(TSubclassOf<AActor> ActorClass, FVector Offset, const FString& NameFilter = TEXT(""),
		const FString& SocketName = TEXT(""), int32 Frames = 0, float Seconds = 0.0f, int32 SubjectPlayer = -1,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>(), const TOptional<FRotator>& Rotation = TOptional<FRotator>());

	/**
	 * Amends the armed shot's rigid offset and what it frames around, merging rather than restarting:
	 * a running orbit keeps running. Dolly and crane are this tool called twice with different offsets.
	 * Once OrbitSubject has armed an orbit (even a zero arc), the orbit places the lens and Offset and
	 * Radius have no effect until StageCamera is called again; Anchor and the budgets still apply.
	 * @param Offset Offset from the anchor, in the subject's space; all zeros keeps the armed offset (to change only Anchor or Radius).
	 * @param Anchor Unchanged keeps the shot's anchor; StableBounds frames the subject's collision bounds (excludes weapons, capes and particles, and ignores the socket), or with nothing colliding its drawn extent, else its origin; ActorOrigin its own transform or socket.
	 * @param Radius Distance to hold the lens at, making Offset a direction; 0 keeps the armed radius (Offset at its own length if none was set).
	 * @param Frames Tick budget to merge in, at most 7200, or 0 to keep the armed budget. Ignored when the shot runs on seconds alone.
	 * @param Seconds World-seconds budget to merge in, at most 120, or 0 to keep the armed budget. Ignored when the shot runs on frames alone.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client. Every one needs an armed shot.
	 * @return True once the amendment is armed.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool TrackSubject(FVector Offset, EPlayCheckTrackAnchor Anchor = EPlayCheckTrackAnchor::Unchanged, double Radius = 0.0,
		int32 Frames = 0, float Seconds = 0.0f, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Swings the lens around the framing anchor at a fixed radius, looking at it. The arc is a total
	 * over the shot, integrated on the world clock. The first orbit starts at the bearing the staged
	 * lens already has; the lens moves to Radius and ElevationDegrees on arming unless the stage matches.
	 * A zero arc is an aim-only gimbal: the lens holds its bearing while the subject moves through frame.
	 * @param Radius Distance from the anchor to the lens, greater than 0.
	 * @param ArcDegrees Total degrees to travel over the shot, signed for direction; 0 for aim-only.
	 * @param ElevationDegrees Height of the orbit above the anchor's horizontal plane, -89..89.
	 * @param Frames Tick budget, at most 7200, or 0 to keep the armed budget. Ignored when the shot runs on seconds alone.
	 * @param Seconds World-seconds budget, at most 120, or 0 to keep the armed budget. Ignored when the shot runs on frames alone.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client. Every one needs an armed shot.
	 * @return True once the orbit is armed.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool OrbitSubject(double Radius, double ArcDegrees, double ElevationDegrees = 0.0, int32 Frames = 0, float Seconds = 0.0f,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Amends the armed shot's geometric lens. A negative number leaves that value unchanged; zero is
	 * rejected. There is no far clip plane. The near clip is the engine's process-wide global, restored
	 * when the last shot holding it stops; push it past whatever sits between the lens and the subject.
	 * Every client shares that one value: the shots one call names move to it together, and a different
	 * value is refused while a player the call does not name holds the near clip.
	 * @param FieldOfViewDegrees Horizontal field of view, or negative to keep it. Ignored in orthographic.
	 * @param AspectRatio Width over height, or negative to keep it. Naming one also constrains the frame to it (black bars).
	 * @param Projection Perspective, Orthographic, or Unchanged.
	 * @param OrthoWidth Orthographic view width in Unreal units, or negative to keep it.
	 * @param NearClip Near clip distance in Unreal units, or negative to keep it.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client. Every one needs an armed shot.
	 * @return True once the lens change is armed.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool SetLens(double FieldOfViewDegrees = -1.0, double AspectRatio = -1.0, EPlayCheckLensProjection Projection = EPlayCheckLensProjection::Unchanged,
		double OrthoWidth = -1.0, double NearClip = -1.0, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Constrains the armed shot's frame to the aspect ratio in force (16:9 unless SetLens named one), or
	 * lifts the constraint so the frame fills the viewport. A staged camera starts unconstrained, so no
	 * captured rows are spent on black bars.
	 * @param bConstrain True to constrain, false to fill the viewport.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client. Every one needs an armed shot.
	 * @return True once the change is armed.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool SetAspectConstraint(bool bConstrain, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Ends the shot: the player's view draws from its own camera again, the near clip plane is restored,
	 * and the staged camera is destroyed.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client.
	 * @return True when at least one targeted player had a shot armed, false when none had.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool StopShot(const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Reports the armed shot's facts and changes nothing: the staged camera's transform, the lens the
	 * player's view draws, the subject and anchor, budgets and elapsed counts, the last shot at teardown,
	 * and the framing diagnostics. Facts, never a verdict: judge a shot by looking at its frames.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client.
	 * @return JSON text: the first player's status with its "player" number, and with several players a "players" array holding each one's.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static FString GetShotStatus(const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Reports the three framing measurements, for debugging a shot that looks wrong: whether the subject
	 * projects inside the frame, the lens-to-anchor distance against the distance the shot asked for, and
	 * whether the subject stayed valid, each with rolling per-shot counters.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client.
	 * @return JSON text: the first player's diagnostics with its "player" number, and with several players a "players" array holding each one's.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static FString GetShotDiagnostics(const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());
};
