// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Misc/Guid.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetRegistry/ToolsetPermissionProvider.h"

#include "ChaosVDNavigationToolset.generated.h"

class FSubsystemCollectionBase;

/**
 * Chaos Visual Debugger (CVD) navigation toolset.
 *
 * Finds the frames where something happens in a recording loaded with ChaosVDToolset (a jump, a landing, a speed
 * threshold), then drives the CVD window to that frame and selects the particle so its details panel shows.
 *
 * Typical workflow:
 *   1. CvdLoadRecording(FilePath) and CvdListParticles() from ChaosVDToolset to get a RecordingId and a particle.
 *   2. CvdDescribeData() to find the path to watch, e.g. the Mover movement mode in ExtraData.Sync State.
 *   3. CvdFindEvents() to get the frames, e.g. Walking to Falling for a jump, Falling to Walking for a landing.
 *   4. CvdShowFrame() to show one of them in the CVD window. The first call opens the recording there and returns
 *      bReady false; call again once it has loaded.
 */
UCLASS(BlueprintType, MinimalAPI)
class UChaosVDNavigationToolset : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:

	CHAOSVDTOOLSET_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	CHAOSVDTOOLSET_API virtual void Deinitialize() override;

	/** Finds the frames where the value at a path changes in a given way.
	 * Examples: a jump is the Mover movement mode changing from Walking to Falling, a landing from Falling to Walking,
	 * the first move is a speed crossing above a small threshold.
	 * @param RecordingId    Id returned by CvdLoadRecording.
	 * @param Particle       Particle index or name as in CvdListParticles.
	 * @param Path           Full path as listed by CvdDescribeData.
	 * @param Kind           "Changes", "CrossesAbove" or "CrossesBelow".
	 * @param FromValue      For Changes: the value before the event (text, number or bool). Empty matches any.
	 * @param ToValue        For Changes: the value after the event. Empty matches any. Bools accept true, false, 1, 0,
	 *                       on, off, yes and no.
	 * @param Threshold      For CrossesAbove and CrossesBelow.
	 * @param SolverId       Solver of the particle. -1 finds the particle in any solver; the search runs in its solver.
	 * @param FrameStart     First solver frame (inclusive).
	 * @param FrameEnd       Last solver frame (inclusive). -1 means the last recorded frame.
	 * @param bIncludeResim  Also consider resimulated frames. By default events describe forward prediction only.
	 * @param MaxEvents      Events returned inline. <= 0 returns all.
	 * @return JSON object: {"bComplete", "Path", "EventCount", "bTruncated", "Events": [{"SolverFrame", "ServerFrame",
	 *         "bResim", "Before", "After"}], "Undecoded", "RecordingId", "Particle", "SolverId"} or {"Error"}; an error
	 *         about the path also carries RecordingId, Particle and SolverId. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "ChaosVDNavigationToolset")
	static CHAOSVDTOOLSET_API FString CvdFindEvents(
		int32 RecordingId,
		const FString& Particle,
		const FString& Path,
		const FString& Kind = TEXT("Changes"),
		const FString& FromValue = TEXT(""),
		const FString& ToValue = TEXT(""),
		double Threshold = 0.0,
		int32 SolverId = -1,
		int32 FrameStart = 0,
		int32 FrameEnd = -1,
		bool bIncludeResim = false,
		int32 MaxEvents = 20);

	/** Shows a solver frame of a loaded recording in the CVD window and selects a particle, so the user sees it and
	 * its details panel. Opens the CVD window and loads the recording there when needed; that call returns bReady
	 * false, and the next call once loading has progressed does the navigation. A recording without game frames cannot
	 * be shown.
	 * @param RecordingId  Id returned by CvdLoadRecording (its file is the one shown).
	 * @param Frame        Solver frame index, as in CvdQuerySeries and CvdFindEvents rows.
	 * @param Particle     Particle index or name to select. Empty selects nothing.
	 * @param SolverId     Solver whose frame to show. -1 uses the particle's solver.
	 * @param Stage        Solver stage name, e.g. "Evolution Start". Empty shows the end of the frame.
	 * @param bFocusCamera Point the CVD viewport camera at the particle.
	 * @return JSON object: {"bReady", "Status", "RecordingId", "SolverId", "Frame", "Stage", "Particle"?, "bSelected",
	 *         "bFocused", "Shown": {"CurrentFrame", "CurrentStage", "Stages", "MaxFrames", "GameFrame", "GameMaxFrames",
	 *         "SyncedGameFrame", "ExpectedGameFrame"}} or {"Error"}. Shown and the selection fields are present when
	 *         bReady is true. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDNavigationToolset")
	static CHAOSVDTOOLSET_API FString CvdShowFrame(
		int32 RecordingId,
		int32 Frame,
		const FString& Particle = TEXT(""),
		int32 SolverId = -1,
		const FString& Stage = TEXT(""),
		bool bFocusCamera = true);

	/** Highlights a property in the CVD details panel for the current selection (see CvdShowFrame) and scrolls it into
	 * view, expanding its parents, so the user sees the value being discussed. The highlight stays until the user's
	 * next mouse click.
	 * @param Property  Row path as listed in the error of an unknown property, or its last names, e.g. "MV" or
	 *                  "MParticleVelocities.MV". Case-insensitive; the shortest matching path wins. Empty clears
	 *                  the highlight.
	 * @param bExpand   Also expand the row itself, to show the members of a struct.
	 * @param Panel     "Details" for the details panel of the selected particle, or "Constraint" for the Constraint
	 *                  Inspector of the selected constraint (see CvdSelectGroundConstraint).
	 * @return JSON object: {"Path", "Value"}, {"bCleared"} when clearing, or {"Error", "Rows"?}. Rows lists matching
	 *         or all row paths (capped). */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDNavigationToolset")
	static CHAOSVDTOOLSET_API FString CvdShowProperty(const FString& Property, bool bExpand = false, const FString& Panel = TEXT("Details"));

	/** Selects the ground constraint of a character particle at the frame the CVD window shows (see CvdShowFrame), and
	 * opens the Constraint Inspector, which lists both bodies of the constraint and its state.
	 * @param RecordingId  Id returned by CvdLoadRecording, for the particle names.
	 * @param Character    Character particle index or name, as in CvdListParticles.
	 * @param SolverId     Solver of the character. -1 uses the particle's solver.
	 * @return JSON object: {"Frame", "SolverId", "ConstraintIndex", "Character", "Ground"} or {"Error"} */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDNavigationToolset")
	static CHAOSVDTOOLSET_API FString CvdSelectGroundConstraint(int32 RecordingId, const FString& Character, int32 SolverId = -1);

	/** Places the CVD viewport camera, e.g. beside a particle so its velocity arrow is seen from the side. Take positions
	 * from Particle.Pos in CvdQuerySeries. Follow Selected (see CvdSetViewportOption) moves the camera again while
	 * playing, so turn it off first to keep a placed camera.
	 * With Particles, the camera frames those particles as the CVD window shows them, and Location and LookAt only give
	 * the view direction (from Location towards LookAt).
	 * @param Location     Camera position in world space (cm).
	 * @param LookAt       World position the camera points at.
	 * @param RecordingId  Id returned by CvdLoadRecording; needed with Particles.
	 * @param Particles    Comma-separated particle indices or names to frame, as in CvdListParticles, e.g. "26, 15".
	 *                     Empty places the camera as given.
	 * @param SolverId     Solver of the particles. -1 resolves each particle on its own.
	 * @return JSON object: {"Location", "Rotation", "Framed"?, "NotInScene"?} or {"Error"} */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "ChaosVDNavigationToolset")
	static CHAOSVDTOOLSET_API FString CvdSetCamera(const FVector& Location, const FVector& LookAt, int32 RecordingId = -1, const FString& Particles = TEXT(""), int32 SolverId = -1);

	/** Reports the CVD viewport camera.
	 * @return JSON object: {"Location": [X, Y, Z], "Rotation": {"Pitch", "Yaw", "Roll"}} or {"Error"} */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "ChaosVDNavigationToolset")
	static CHAOSVDTOOLSET_API FString CvdGetCamera();

	//~ Begin IToolsetProvider Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider Interface

private:

	static UChaosVDNavigationToolset* Get();

	/** Instigator id for playback requests made by this toolset. */
	FGuid PlaybackInstigatorId = FGuid::NewGuid();

	bool bToolsetRegistered = false;
};
