// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "PoseOverlay.h"
#include "RelativeBodyAnnotation.h"
#include "RelativeBodyNotifyDataHelper.h"
#include "RelativeBodyVolumeDebugHelpers.h"
#include "RelativeConstraintsDebugHelpers.h"
#include "RelativeConstraintTypes.h"
#include "RelativeEffectorTypes.h"
#include "RelativePinTypes.h"
#include "Retargeter/IKRetargetOps.h"

#include "RelativePelvicMotionOp.generated.h"

#define UE_API RELATIVEIKOP_API

#define LOCTEXT_NAMESPACE "RelativePelvicMotionOp"

class UPhysicsAsset;
class UAnimSequence;
class USceneComponent;
class USkeletalMeshComponent;


#if WITH_EDITORONLY_DATA
USTRUCT()
struct FDebugPelvicAttachMesh
{
	GENERATED_BODY()
	
	// The bone on target skeleton to attach to
	UPROPERTY(EditAnywhere, Category="Debug", meta=(ReinitializeOnEdit, NotOverrideable))
	FBoneReference TargetBone;
	
	// The skeletal mesh to attach
	UPROPERTY(EditAnywhere, Category="Debug", meta=(ReinitializeOnEdit, NotOverrideable))
	TObjectPtr<USkeletalMesh> SkeletalMesh;

	// Attachment translation offset
	UPROPERTY(EditAnywhere, Category="Debug", meta=(ReinitializeOnEdit, NotOverrideable))
	FVector OffsetTranslation = FVector::ZeroVector;

	// Attachment rotation offset
	UPROPERTY(EditAnywhere, Category="Debug", meta=(ReinitializeOnEdit, NotOverrideable))
	FQuat OffsetRotation = FQuat::Identity;
};
#endif

USTRUCT(BlueprintType, meta = (DisplayName = "Relative Pelvis Motion Settings"))
struct FIKRetargetRelativePelvicMotionOpSettings
	: public FIKRetargetOpSettingsBase
{
	GENERATED_BODY()

	UE_API virtual const UClass* GetControllerType() const override;

	UE_API virtual void CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom) override;
	
#if WITH_EDITOR
	UE_API virtual USkeleton* GetSkeleton(const FName InPropertyName) override;
#endif //WITH_EDITOR
	
	// Alpha blend for op pelvic adjustments
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Op Settings", meta=(ClampMin = "0", ClampMax = "1"))
	double OpBlendAlpha = 1.0;

	// Source physics asset for retargeting relative body pair vertices
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Volumes", meta=(ReinitializeOnEdit))
	TObjectPtr<UPhysicsAsset> SourcePhysicsAssetOverride;
	
	// Target mesh physics asset for retargeting relative body pair vertices
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body Volumes", meta=(ReinitializeOnEdit))
	TObjectPtr<UPhysicsAsset> TargetPhysicsAssetOverride;

	// Physics body source -> target name mapping
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Source Target Mapping", meta=(ReinitializeOnEdit))
	TMap<FName,FName> BodyMapping;
	
	// Volumes to track for pelvic motion (pelvis must be included)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tracking Nodes", meta=(ReinitializeOnEdit, TitleProperty="BoneName"))
	TArray<FRelativeNodeSettingEntry> TrackingVolumes;

	// Attach (prop) bones whose relationships can contribute to pelvic motion.
	// NOTE: unlike relative ik, these bones are not pinned by the op.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop Settings", meta=(ReinitializeOnEdit))
	TArray<FPinBoneSettings> CheckPropBones;
	
	// Ground plane constraint weight
	UPROPERTY(Transient, EditAnywhere, BlueprintReadWrite, Category = "Ground Plane", meta=(ClampMin = "0", ClampMax = "1"))
	double GroundConstraintWeight = 1.0;
	
	// Ground plane space (world or component)
	UPROPERTY(Transient, EditAnywhere, BlueprintReadWrite, Category = "Ground Plane")
	EGroundPlaneSpace GroundPlaneSpace = EGroundPlaneSpace::WorldSpace;
	
	// Generalized ground plane direction
	UPROPERTY(Transient, EditAnywhere, BlueprintReadWrite, Category = "Ground Plane")
	FQuat GroundOrientation = FQuat::Identity;
	
	// Generalized ground plane offset from origin
	UPROPERTY(Transient, EditAnywhere, BlueprintReadWrite, Category = "Ground Plane")
	FVector GroundOffset = FVector::ZeroVector;

	// Which point in pelvis body local space to use as the match anchor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	FVector InitialAnchor = FVector::ZeroVector;

	// Blend between original pelvis position and anchored position
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0", ClampMax = "1"))
	double InitialAnchorWeight = 0.;
	
	// Number of repeat iteration for Ops to converge
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "1", ClampMax = "100"))
	int32 MaxIterationNumber = 1;

	// Maximum distance for which prop-floor info is baked
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0.1"))
	double FloorThreshold = 50.0;

	// Scalar amplifying floor constraint contribution
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0.0"))
	double FloorConstraintScalar = 10.0;

	// Maximum distance for which body pair info is baked
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0.1"))
	double DistanceThreshold = 70.0;

	// DistHalfPointLambda*DistanceThreshold is the place where distance weight value be 0.5
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0.01", ClampMax = "0.99"))
	double DistHalfPointLambda = 0.15;

	// Distance -> weight falloff curve
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	EDistanceWeightMode DistanceWeightMode = EDistanceWeightMode::Quadratic;

	// IK Goal normalization (internally multiplied by total of contribution weights)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0", ClampMax = "1"))
	double ContributionSumWeight = 1.0;

	// Frames of temporal smoothing of body pair verts (0 is no smoothing).
	// TODO: Remove once temporal smoothing moves bake-side (custom anim attribs).
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters", meta=(ClampMin = "0", ClampMax = "60"))
	int32 TemporalSmoothingRadius = 5;

	// Scale the smoothing window with prop velocity
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	bool AdaptiveTemporalSmoothing = false;

	// Ignore source scaling when computing relative distance relationships
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Parameters")
	bool bIgnoreSourceScale = true;

	// Regularization additive constant for stabilizing the multibone solve; higher keeps body bones nearer their original position
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver", meta=(ClampMin = "0.000001"))
	double MultiBoneRegularization = 0.001;

	// Regularization additive constant for stabilizing prop bone position; higher keeps prop bones nearer their original position
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver", meta=(ClampMin = "0.000001"))
	double PropBoneRegularization = 0.001;
	
	// Add Pelvis damping as a parameter for optimization
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pelvis Damping",  meta=(ReinitializeOnEdit))
    bool bSolveWithPelvisDamping = false;
    
    // Pelvis Damping change ratio which allow to change per frame
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pelvis Damping", meta=(ClampMin = "0.0001", ClampMax = "10"))
    double PelvisDampingLearningRate = 1.0;
    
    // Pelvis damping change range is [+-]PelvisDampingRange*(1+PelvisVelocity)
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Pelvis Damping", meta=(ClampMin = "0", ClampMax = "10"))
	double PelvisDampingRange = 0.5;

	// Show init anchor point
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawInitAnchor = false;

	// Draw source and target body pair relationships for current animation
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawBodyPairs = false;

	// Draw full retarget space (quad) pair relationships
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug", meta=(NotOverrideable))
	TArray<FName> DebugFullRetargetPairBones;

	// Draw each pair's goal contribution (white) and show weighted final goal location (yellow)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawGoalContributions = false;

	// Draw retarget pair-line for each pair contribution
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawRetargetVertAverages = false;

	// Display source and target volume bodies for baked/runtime data
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawPhysicsBodies = false;

	// Show body-local transform setup (like baked verts)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawBodyTransforms = false;
	
#if WITH_EDITORONLY_DATA
	// Debug-only prop meshes to test runtime pin-attach
	UPROPERTY(EditAnywhere, Category = "Debug", meta=(ReinitializeOnEdit,NotOverrideable))
	TArray<FDebugPelvicAttachMesh> DebugPelvicAttachMeshes;
#endif

	// Run op and display debug info but DON'T move the pelvis
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDryRun = false;

	// Restrict the solve to floor constraints only (for diagnosing pelvic-motion issues)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bOnlyFloorConstraints = false;
	
	// DO NOT CHANGE
	// HACK: Used for runtime emote resets to force reset on start of new emote
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bResetAnimStart = false;
	
	// Quadratic smooth-min parameter in cm
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features", meta=(ClampMin = "0.1", ClampMax = "20"))
	double SmoothMinK = 5.0;

	// Deprecated: now use GetPelvisBone from FIKRetargetProcessor directly
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "TargetPelvicBone was removed and now always uses GetPelvisBone() internally"))
	FName TargetPelvicBone_DEPRECATED = NAME_None;
};

USTRUCT(BlueprintType, meta = (DisplayName = "Relative Pelvis Motion"))
struct FIKRetargetRelativePelvicMotionOp : public FIKRetargetOpBase
{
	GENERATED_BODY()

	UE_API virtual bool Initialize(
		const FIKRetargetProcessor& InProcessor,
		const FRetargetSkeleton& InSourceSkeleton,
		const FTargetSkeleton& InTargetSkeleton,
		const FIKRetargetOpBase* InParentOp,
		FIKRigLogger& InLog) override;

	UE_API virtual void Run(
		FIKRetargetProcessor& InProcessor,
		const double InDeltaTime,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;
	
	UE_API virtual void AnimGraphPreUpdateMainThread(
		USkeletalMeshComponent& SourceMeshComponent,
		USkeletalMeshComponent& TargetMeshComponent) override;
	
	UE_API virtual void OnPlaybackReset() override;

	UE_API virtual FIKRetargetOpSettingsBase* GetSettings() override;

	UE_API virtual const UScriptStruct* GetSettingsType() const override;

	UE_API virtual const UScriptStruct* GetType() const override;

#if WITH_EDITOR
	UE_API virtual void DebugDraw(
		FPrimitiveDrawInterface* InPDI,
		const FTransform& InSourceTransform,
		const FTransform& InComponentTransform,
		const double InComponentScale,
		const FIKRetargetDebugDrawState& InEditorState) const override;

	virtual bool HasDebugDrawing() override { return true; };
	
	UE_API virtual void UpdateFromAnimSequence(UAnimSequence* Sequence, float FrameTime) override;
#endif //WITH_EDITOR

	UPROPERTY()
	FIKRetargetRelativePelvicMotionOpSettings Settings;

private:
	void InitializeSkelInfo(const FRetargetSkeleton& InSourceSkeleton, const FTargetSkeleton& InTargetSkeleton);
	
	// Initialize static data required for bone-pinning per-frame, called from Initialize()
	void InitializePinData(const FIKRetargetProcessor& Processor);
	// Initialize runtime-based graph from tracking/pelvic volumes
	void InitializeRuntimeGraph(const FIKRetargetProcessor& Processor);
	// Initialize (currently only runtime) volume entries (NOTE: Must be after graph init)
	void InitializeRuntimeVolumes(const FIKRetargetProcessor& Processor);
	
	// Setup pin bone transforms for pins that are relative ik targets
	void PreupdateTargetPins(FPoseOverlay& OutPoseOverlay, const FIKRetargetProcessor& Processor, const TArray<FTransform>& SourcePose);
	
	// Apply final solved delta to pelvis and all children
	void UpdatePelvisTarget(TArray<FTransform>& OutTargetPose, const FIKRetargetProcessor& Processor, const FPoseOverlay& PoseOverlay, int32 TargetPelvisIdx);

	// Setup pin bounds/volume data from attached components (currently runtime-only)
	void UpdateCheckPinData(const USkeletalMeshComponent& SourceMeshComponent, const USkeletalMeshComponent& TargetMeshComponent);
	
	// Setup runtime data for pelvic pairs
	void SetupNodeFrameData(const FRelativeBodyGraphData& GraphData, const FIKRetargetProcessor& Processor, const TArray<FTransform>& SourcePose, const FPoseOverlay& PoseOverlay);
	// Possibly reset node delta data
	void SetupNodeDeltaData(const FRelativeBodyGraphData& GraphData, const TArray<FTransform>& SourcePose);
	
	// Setup pelvis target data
	void SetupRelativePelvicTarget(const FRelativeBodyGraphData& GraphData, const FIKRetargetProcessor& Processor,  int32 TargetPelvisIdx);
	
	// Compute runtime nearest (or approximation) for all graph edges
	void ComputeRuntimePairData(FRelativeBodyFrameData& PairData, const FRelativeBodyGraphData& GraphData, const TArray<FTransform>& SourcePose, double SourceScale);
	
	// Get source runtime volume(s) as arrayview (can be more than one in the case of pins)
	TConstArrayView<FRelativeBodyVolumeShape> GetSourceRuntimeVolumes(int32 NodeIdx) const;
	
	// Apply (user) node weights
	void ApplyNodeWeights(const FRelativeBodyGraphData& GraphData);
	
	// Get runtime settings entry from node index (nullptr if not valid entry)
	const FRelativeNodeSettingEntry* GetRuntimeSettingEntry(int32 NodeIdx) const;
	
	// Possibly drop weight on floor node if it's upside down
	void VerifyFloorNode(const FRelativeBodyGraphData& GraphData);
	// Get generalized floor data
	void GetFloorData(FQuat& FloorOrient, FVector& OutFloorOffset) const;
	void UpdateFloorData(const FTransform& WorldTfm);
	
	// Apply Source/Target bone mapping
	FName ApplyBodyMap(FName BodyName) const;
	
	// Returns true if ANY anchors assigned/found
	bool AssignPelvisOffsetAnchors();
	
	static int32 FindRootBoneIndex(const FRetargetSkeleton& Skeleton, const int32 PelvisBoneIdx);

#if WITH_EDITOR
	void UpdateDebugInfo(
		const FRelativeBodyGraphData& GraphData,
		double SourceScale,
		const FIKRetargetProcessor& Processor,
		const TArray<FTransform>& SourcePose,
		const FPoseOverlay& OutPoseOverlay,
		const TArray<FRelativeConstraintSolveResult>& SolveDeltas,
		const TArray<FDebugConstraintSpace>& PairSpaces);
	void ResetDebugInfo();

	// Mark debug component list as needing init (done in HookupDebugAttachComponents: runs in game thread/AnimGraphPreUpdate)
	void SetupDebugAttachComponents();
	// Attach each DebugAttachComponents entry to pin AttachComponents if there's a match
	void HookupDebugAttachComponents(USkeletalMeshComponent& TargetMeshComponent);

	// Used to hold all debug draw info for convenience
	struct FDebugRelativePelvicDrawInfo
	{
		// Init Anchor Point
		FVector SourceAnchor;
		FVector TargetAnchor;
		FVector TargetPelvisBeforeInit;
		
		// Source/target vert pair info
		TArray<FDebugConstraintVerts> SourcePairVerts;
		TArray<FDebugConstraintVerts> TargetPairVerts;

		// Body volume/physics info
		TArray<FDebugDrawBodyInfo> SourceBodyInfo;
		TArray<FDebugDrawBodyInfo> TargetBodyInfo;

		// Debug info for retarget pairs
		TArray<FDebugConstraintSpace> PairRetargetInfo;
		// Final goal (or post-solve) points with contributions
		TArray<FDebugTargetSolveResult> TargetGoals;
	};

	// Collection of all debug structures
	FDebugRelativePelvicDrawInfo DebugDrawInfo;

	static UE_API FCriticalSection DebugDataMutex;
	
	struct FStrongDebugCompHandle
	{
		FStrongDebugCompHandle() = default;
		FStrongDebugCompHandle(FStrongDebugCompHandle&&) = default;
		FStrongDebugCompHandle& operator=(FStrongDebugCompHandle&&) = default;
		
		// Only valid "copy" of a null instance (def construct tarrays)
		FStrongDebugCompHandle(const FStrongDebugCompHandle&);
		FStrongDebugCompHandle& operator=(const FStrongDebugCompHandle& Other);
		
		~FStrongDebugCompHandle();
		
		TStrongObjectPtr<USkeletalMeshComponent> MeshCompPtr;
	};
		
	// Transient debug preview components
	TArray<FStrongDebugCompHandle> DebugAttachComponents;
	// Set on initialize and cleared after first animgraphpreupdate
	bool bDebugAttachNeedsHookup = false;
#endif

private:
	// Op runtime data strucutres
	
	TObjectPtr<UPhysicsAsset> TargetPhysicsAsset = nullptr;
	
	FName SourcePelvisBone = NAME_None;
	FName TargetPelvisBone = NAME_None;
	// Pelvis bone indices, resolved at Initialize (skeletons don't change until the next Initialize)
	int32 SourcePelvisIndex = INDEX_NONE;
	int32 TargetPelvisIndex = INDEX_NONE;
	// Target skeleton bones below the pelvis (pelvis bit clear), used to move node bones with the pelvis and for the final subtree update
	TBitArray<> TargetPelvisSubtree;
	
	// Try to handle input-based root rotation
	int32 SourceRootBoneIndex = INDEX_NONE;
	// TODO: Should we handle root translation as well?
	FQuat PrevSourceRootRot = FQuat::Identity;

	// TODO: Get rid of all or nearly all cache vars (compute per-frame)
	// Init pose reference so we can get bone delta rotations
	const FResolvedRetargetPose* SourceInitPose = nullptr;
	const FResolvedRetargetPose* TargetInitPose = nullptr;
	
	// Runtime data for (temporarily) pinning bones to check against pelvic motion
	TArray<FRelativePinBoneData> CheckPinData;
	
	// Are we using baked data
	bool bUseBakedData = false;
	bool bValidBakeData = false;
	// The annotation the source pose last named, see FRelativeBodyAttribDataLoader::LoadAttribData
	FRelativeBodyAnnotationCache AnnotationCache;
	// Baked anim attribute graph/frame data (Loaded from animation annotation)
	FRelativeBodyGraphData BakeGraphData;
	FRelativeBodyFrameData BakeFrameData;
	// Runtime anim attribute graph/frame data (Init/Run computed)
	FRelativeBodyGraphData RuntimeGraphData;
	// Active-only pair data (computed or copied)
	FRelativeBodyFrameData ActiveFrameData;
	// Runtime volume data for sources (node-indexed csr)
	FRelativeNodeVolumesContainer BaseSourceNodeVolumes;
	// Indexed by PinBoneData (per-frame pinidx csrs)
	FRelativeNodeVolumesContainer PinNodeVolumes;
	
	// Generalized floor handling
	int32 GraphFloorNodeIndex = INDEX_NONE;
	FQuat FloorOrientComp = FQuat::Identity;
	FVector FloorOffsetComp = FVector::ZeroVector;
	
	// Copy-on-Write target data
	FPoseOverlay TargetPoseOverlay;

	// Runtime pin components/associated structures
	TArray<int32> SettingsPinIndex;
	// Node-to-pinbone index map (Needed to pull runtime source volumes for pins)
	TArray<int32> NodePinIndex;
	// Pinbone-to-node index map (reverse of NodePinIndex; INDEX_NONE if pin has no matching node)
	TArray<int32> PinNodeFrameIndex;
	// TODO: Move this to source-tfm query once we fixup general IKR
	// HACK: Until we fixup bone-scale handling in IKR track our pin bone scales from SourceMeshComp
	TArray<double> SourcePinScales;
	
	// Global (i.e. "Floor" node index, past end of skeletons but positive)
	int32 GlobalIndicatorIndex = INDEX_NONE;

	// UID for tracking if anim graph attribs are reset
	uint32 GraphUID = 0;
	// Per-frame Target (ik goal/pin bone) data
	FRelativeNodeTargetContainer NodeTargetContainer;
	// Multi-frame (delta) target data
	TArray<FNodeTargetDeltaData> NodeDeltaData;
	// Per-frame graph node data (computed at top of ::Run)
	TArray<FNodeTargetFrameData> NodeFrameData;
	// Per-frame edge data
	TArray<FEdgeTargetFrameData> EdgeFrameData;
	// Per-frame bone constraints
	TArray<FSolverNodeConstraint> FrameBoneConstraints;

	// Flag to allow OnPlaybackReset/other functions to force delta-data reset
	bool bForceReset = false;
	// Prop Damping usage
	bool bPelvisDampingInitialized=false;
	// Look for edges in the reset settings property
	bool bResetAnimEdge = false;
};

/* The blueprint/python API for editing a Relative Pelvic Motion Op */
UCLASS(MinimalAPI, BlueprintType)
class UIKRetargetRelativePelvicMotionController : public UIKRetargetOpControllerBase
{
	GENERATED_BODY()

public:

	/* Get the current op settings as a struct.
	 * @return FIKRetargetRelativePelvicMotionOpSettings struct with the current settings used by the op. */
	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API FIKRetargetRelativePelvicMotionOpSettings GetSettings();

	/* Set the op settings. Input is a custom struct type for this op.
	 * @param InSettings a FIKRetargetRelativePelvicMotionOpSettings struct containing all the settings to apply to this op */
	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API void SetSettings(FIKRetargetRelativePelvicMotionOpSettings InSettings);
};

#undef LOCTEXT_NAMESPACE

#undef UE_API
