// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "PoseOverlay.h"
#include "RelativeBodyAnimAttributes.h"
#include "RelativeBodyNotifyDataHelper.h"
#include "RelativeBodyTransform.h"
#include "RelativeConstraintsDebugHelpers.h"
#include "RelativeConstraintTypes.h"
#include "RelativeEffectorTypes.h"
#include "RelativePinTypes.h"
#include "Retargeter/IKRetargetOps.h"
#include "Retargeter/RetargetOps/PinBoneOp.h"
#include "Eigen/Dense"

#include "RelativeIKOp.generated.h"

#define UE_API RELATIVEIKOP_API

#define LOCTEXT_NAMESPACE "RelativeIKOp"

struct FIKRigGoal;
struct FResolvedBoneChain;
struct FIKRetargetRunIKRigOp;
struct FIKRetargetRelativeIKOp;
class UAnimSequence;
class UPhysicsAsset;


USTRUCT(BlueprintType, meta = (DisplayName = "Relative IK Settings"))
struct FIKRetargetRelativeIKOpSettings : public FIKRetargetOpSettingsBase
{
	GENERATED_BODY()

	UE_API virtual const UClass* GetControllerType() const override;

	UE_API virtual void CopySettingsAtRuntime(const FIKRetargetOpSettingsBase* InSettingsToCopyFrom) override;
	
#if WITH_EDITOR
	UE_API virtual USkeleton* GetSkeleton(const FName InPropertyName) override;
#endif //WITH_EDITOR

	// Target mesh physics asset for retargeting relative body pair vertices
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Physics", meta=(ReinitializeOnEdit))
	TObjectPtr<UPhysicsAsset> TargetPhysicsAssetOverride;

	// TODO: Remove body mapping
	// Physics body source -> target name mapping 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Source Target Mapping", meta=(ReinitializeOnEdit))
	TMap<FName,FName> BodyMapping;
	
	// Moving effector node volumes list (source/target)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Effector Nodes", meta=(ReinitializeOnEdit, TitleProperty="Label"))
	TArray<FRelativeBodyVolumeEntry> EffectorVolumes;
	
	// Static tracking node volumes list (source/target)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Tracking Nodes", meta=(ReinitializeOnEdit, TitleProperty="Label"))
	TArray<FRelativeBodyVolumeEntry> TrackingVolumes;
	
	// Effector-effector edges list (e.g. hand-hand)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Edges", meta=(ReinitializeOnEdit, TitleProperty="{EffectorA} -> {EffectorB}"))
	TArray<FEffectorEffectorEdge> EffectorEffectorEdges;
	
	// List of bones to pin. Should include all attach bones that may be affected by relative ik bake data 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Attach Bones", meta=(ReinitializeOnEdit, TitleProperty="BoneName"))
	TArray<FPinBoneSettings> PinPropBones;

	// Maximum distance for which prop-floor info is baked
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params", meta=(ClampMin = "0.1"))
	double FloorThreshold = 50.0;
	
	// Maximum distance for which prop-floor info is baked
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params", meta=(ClampMin = "0.0"))
    double FloorConstraintScalar = 10.00;
	
	// Maximum distance for which body pair info is baked
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params", meta=(ClampMin = "0.1"))
	double DistanceThreshold = 70.00;

	// DistHalfPointLambda*DistanceThreshold is the place where distance weight value be 0.5
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params", meta=(ClampMin = "0.01", ClampMax = "0.99"))
	double DistHalfPointLambda = 0.15;

	// DistHalfPointLambda*DistanceThreshold is the place where distance weight value be 0.5
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params")
	EDistanceWeightMode DistanceWeightMode = EDistanceWeightMode::Quadratic;

	// Bias feasibility distance weighting relative to distance threshold (+ increase target feasibility/- reduced target feasibility)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params")
	double FeasibilityLengthBias = 0.0;

	// IK Goal normalization (internally multiplied by total of contribution weights)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params", meta=(ClampMin = "0", ClampMax = "1"))
	double ContributionSumWeight = 1.0;

	// Frames of temporal smoothing of body pair verts (0 is no smoothing)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params", meta=(ClampMin = "0", ClampMax = "60"))
	int32 TemporalSmoothingRadius = 5;
	
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params")
	bool AdaptiveTemporalSmoothing = false;

	// Ignore source scaling when computing relative distance relationships
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params")
	bool bIgnoreSourceScale = true;
	
	// Regularization additive constant for stabilizing multibone solve, the higher the body bones will stay at original position
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params", meta=(ClampMin = "0.000001"))
	double MultiBoneRegularization = 0.001;
	
	// Regularization additive constant for stabilizing prop bone position, the higher the prop bones will stay at original position
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Solver Params", meta=(ClampMin = "0.000001"))
	double PropBoneRegularization = 0.001;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Importance Weight")
	bool bApplyImportanceWeighting = true;
	
	// TODO: Maybe use IKGoal bones (or detail customization to set automatically)
	// Amplify solve weight when "important bones" are close to props
	// UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Importance Weight")
	// TArray<FName> ImportantBones;
	
	// Start amplifying weight at this distance (close-ish to prop)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Importance Weight", meta=(ClampMin = "1.0"))
	double AmplifyCloseThreshold = 5.0;

	// Max weight increase cap distance (very close to prop)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Importance Weight", meta=(ClampMin = "0.1"))
	double AmplifyCloseDistance = 3.0;

	// Bias feasibility distance weighting relative to distance threshold (+ increase target feasibility/- reduced target feasibility)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Importance Weight", meta=(ClampMin = "1.0", ClampMax = "20.0"))
	double AmplifyScale = 6.0;
	
	// Add Props damping as a parameter for optimization
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop Damping",  meta=(ReinitializeOnEdit))
	bool bSolveWithPropDamping = false;
	
	// Props Damping change ratio which allow to change per frame
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop Damping", meta=(ClampMin = "0.0001", ClampMax = "10"))
	double PropDampingLearningRate = 0.1;
	
	// Props damping change range is [+-]PropDampingRange*(1+PropVelocity)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop Damping", meta=(ClampMin = "0", ClampMax = "10"))
	double PropDampingRange = 0.25;
		
	// Add Props scale as a parameter for optimization
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop Scaling")
	bool bSolveWithPropScale = false;
	
	// Props scalar change ratio which allow to change per frame
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop Scaling", meta=(ClampMin = "0.0001", ClampMax = "10"))
	double PropScalarLearningRate = 0.001;
	
	// Test Parameter for prop scalar range allow to change, it will clamp prop scalar between [PinPropBone.Propscalar-PropScalarRange, PinPropBone.Propscalar+PropScalarRange]
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop Scaling", meta=(ClampMin = "0", ClampMax = "10"))
	double PropScalarRange = 0.25;
	
	// Regularization additive constant for stabilizing prop bone scalar, the higher the prop bones will stay at original Propscalar set in PinPropBone Settings 
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Prop Scaling", meta=(ClampMin = "0.001"))
	double PropScalarDamping = 500;
	
	// Enable collision push out for IK Goals and attach (pin) bones
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Intersection")
	bool bEnableIntersectPushOut = true;
	
	// FIXME: I don't think we need reinit for this one
	// Target mesh physics asset for Intersect push out
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Intersection", meta=(ReinitializeOnEdit))
	TObjectPtr<UPhysicsAsset> IntersectPhysicsAssetOverride;

	// TODO: Move to average delta-dir approach?
	// Iteration count for the intersect push-out loop
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Intersection", meta=(ClampMin = "0", ClampMax = "10"))
	int32 IntersectPushOutIter = 1;
	
	// Max distance to glue bodies (very close to a body)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Intersection", meta=(ClampMin = "0.01"))
	double GlueThreshold = 5;
	
	// Max distance to glue bodies (very close to a body)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Intersection", meta=(ClampMin = "0.01"))
	double IntersectOffsetScale = 1;
	
	// Bone names with attached physics bodies to do trivial intersection against
	// **NOTE: Only Sphere, Capsule and Box bodies currently supported**
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Intersection", meta=(NotOverrideable))
	TArray<FName> IntersectBodies;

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

	// Display source and target bodies (baked: physics-asset shapes; runtime: effector/tracking volumes)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawPhysicsBodies = false;

	// Show body-local transform setup (like baked verts)
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDebugDrawBodyTransforms = false;

	// Run op and display debug info but DON'T update IK Goals
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
	bool bDryRun = false;

	// Apply prop pin post-solve
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features")
	bool bApplyPostSolvePinning = true;
	
	// Blend from relative ik pin bone to source location
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test Features", meta=(ClampMin = "0", ClampMax = "1"))
	double BlendPinsToSource = 0.0;
};

USTRUCT(BlueprintType, meta = (DisplayName = "Relative IK Goals"))
struct FIKRetargetRelativeIKOp : public FIKRetargetOpBase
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

	UE_API virtual void RunAfterParent(FIKRetargetProcessor& InProcessor,
		const double InDeltaTime,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose) override;

	UE_API virtual void AnimGraphPreUpdateMainThread(USkeletalMeshComponent& SourceMeshComponent, USkeletalMeshComponent& TargetMeshComponent) override;

	UE_API virtual void OnAddedToStack(const UIKRetargeter* InRetargetAsset, const FIKRetargetOpBase* InParentOp) override;

	UE_API virtual FIKRetargetOpSettingsBase* GetSettings() override;
	
	UE_API virtual const UScriptStruct* GetSettingsType() const override;
	
	UE_API virtual const UScriptStruct* GetType() const override;
	
	UE_API virtual const UScriptStruct* GetParentOpType() const override;

	UE_API virtual void OnParentReinitPropertyEdited(const FIKRetargetOpBase& InParentOp, const FPropertyChangedEvent* InPropertyChangedEvent) override;
	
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
	FIKRetargetRelativeIKOpSettings Settings;

private:
	// Set up bone chains for feasibility lookup
	void InitializeBoneChainInfo(const FIKRetargetProcessor& InProcessor, const FIKRetargetRunIKRigOp* ParentRigOp);
	// Initialize source/target skeleton ref pose data for delta computations 
	void InitializeSkelInfo(const FRetargetSkeleton& InSourceSkeleton, const FTargetSkeleton& InTargetSkeleton);
	// Initialize static data required for bone-pinning per-frame, called from Initialize()
	void InitializePinData(const FIKRetargetProcessor& Processor);
	// Initialize runtime-based graph from effector/tracking volumes
	void InitializeRuntimeGraph(const FIKRetargetProcessor& Processor, const FIKRetargetRunIKRigOp* ParentRigOp);
	
	// Setup pin bone transforms for pins that are relative ik targets
	void PreupdateTargetPins(FPoseOverlay& OutPoseOverlay, const FIKRetargetProcessor& Processor, const TArray<FTransform>& SourcePose);
	
	// Apply (user) edge weights
	void ApplyEdgeWeights(const FRelativeBodyGraphData& GraphData);
	
	// Setup runtime data for relik pairs
	void SetupNodeFrameData(const FRelativeBodyGraphData& GraphData, const FIKRetargetProcessor& Processor, const TArray<FTransform>& SourcePose, const FPoseOverlay& PoseOverlay);
	// Possibly reset node delta data
	void SetupNodeDeltaData(const FRelativeBodyGraphData& GraphData, const TArray<FTransform>& SourcePose);
	// Setup relik target data
	void SetupRelativeIKTargets(const FRelativeBodyGraphData& GraphData, const FIKRetargetProcessor& Processor);
	// Update chain info for nodes that can be targets
	void UpdateNodeChainInfo(const FPoseOverlay& TargetPose, int32 NodeIdx, FName TargetBoneName);

	// Apply single/multibody pushout (pose overlay in/out)
	void IntersectPushOut(const FRelativeBodyGraphData& GraphData, FPoseOverlay& OutPoseOverlay, FIKRetargetProcessor& Processor);

	// Compute blended goal or attach bone locations for all solve targets
	void LoadTargetLocations(TArray<FVector>& OutTargetLocs, const TArray<FIKRigGoal>& IKGoals);
	
	// Compute runtime nearest (or approximation) for all graph edges
	void ComputeRuntimePairData(FRelativeBodyFrameData& PairData, const FRelativeBodyGraphData& GraphData, const TArray<FTransform>& SourcePose, double SourceScale);

	// Runtime graph node build order is tracking-first, then effectors (see InitializeRuntimeGraph) — this resolves NodeIdx back to its settings entry
	const FRelativeBodyVolumeEntry* GetRuntimeVolumeEntry(int32 NodeIdx) const;

	// Update IK goal targets from pose overlay
	void UpdateIKGoalTargets(TArray<FIKRigGoal>& OutIKGoals, const FPoseOverlay& PoseOverlay);
	
	// Make pairs list for end effectors->chains for lookups from bone chains
	static void MakeEndEffectorChainPair(TArray<TPair<FName,const FResolvedBoneChain*>>& EffectorChainMap, const FIKRetargetProcessor& Processor, const FIKRetargetRunIKRigOp* ParentRigOp, ERetargetSourceOrTarget SourceOrTarget);

	FName ApplyBodyMap(FName BodyName) const;

	// TODO: Delete these when we move to anim attribs
	void LoadAttribsFromNotifyCache();
	void ResetNotifyCache();

	FVector GoalLocBlendCompSpace(const FIKRigGoal* Goal, const FTransform& BoneTfm) const;

#if WITH_EDITOR
	// Debug draw info for source or target pair
	struct FDebugDrawBodyPair
	{
		int32 NodeIdxA;
		int32 NodeIdxB;
	
		FVector PosA_A;
		FVector PosB_B;
	
		FTransform BoneTfmA;
		FTransform BoneTfmB;
	
		bool bFullPos;
		FVector PosB_A;
		FVector PosA_B;

		double Weight;
	};

	// Debug physics body info
	struct FDebugDrawBodyInfo
	{
		FName BodyName;
		FVector Scale;
		FTransform BoneTfm;
		FTransform RetargetTfm = FTransform::Identity;
		FRelativeBodyVolumeShape Shape;
	};

	struct FDebugBodyTfmInfo
	{
		FVector Center;
		FVector TfmX;
		FVector TfmY;
		FVector TfmZ;
	};

	// Used to hold all debug draw info for convenience
	struct FDebugRelativeIKDrawInfo
	{
		// Source/target vert pair info
		TArray<FDebugConstraintVerts> SourcePairVerts;
		TArray<FDebugConstraintVerts> TargetPairVerts;

		// Body info
		TArray<FDebugDrawBodyInfo> SourceBodyInfo;
		TArray<FDebugDrawBodyInfo> TargetBodyInfo;

		// Body transform vecs
		TArray<FDebugBodyTfmInfo> SourceTfmInfo;
		TArray<FDebugBodyTfmInfo> TargetTfmInfo;

		// Debug info for retarget pairs
		TArray<FDebugConstraintSpace> PairRetargetInfo;
		// Final goal (or post-solve) points with contributions
		TArray<FDebugTargetSolveResult> TargetGoals;

		TArray<FName> TargetDomainBones;
	};
	
	void DebugDrawBodies(FPrimitiveDrawInterface* InPDI, const FTransform& BaseTransform, double Scale, const TArray<FDebugDrawBodyInfo>& Bodies, bool bSourceSideDraw) const;
	void DrawDebugVolumeBody(FPrimitiveDrawInterface* InPDI, const FTransform& ParentTransform, const FVector& Scale, const FRelativeBodyVolumeShape& Shape, const FLinearColor& Color) const;
	void DebugDrawBodyCoords(FPrimitiveDrawInterface* InPDI, const FTransform& BaseTransform, double Scale, const TArray<FDebugBodyTfmInfo>& BodyTfms) const;

	// Shape-generic volume wireframe draw
	static void DrawOrientedVolume(
		FPrimitiveDrawInterface* InPDI,
		const FVector& BodyScale,
		const FTransform& BodyFrame,
		const FRelativeBodyVolumeShape& Shape,
		const FLinearColor& InColor,
		uint8 InDepthPriority,
		float InThickness);

	void UpdateDebugInfo(
		const FRelativeBodyGraphData& GraphData,
		double SourceScale,
		const FIKRetargetProcessor& Processor,
		const TArray<FTransform>& SourcePose,
		const FPoseOverlay& OutPoseOverlay,
		const TArray<FRelativeConstraintSolveResult>& SolveDeltas,
		const TArray<FDebugConstraintSpace>& PairSpaces);
	void ResetDebugInfo();

	// Collection of all debug structures
	FDebugRelativeIKDrawInfo DebugDrawInfo;
	
	static UE_API FCriticalSection DebugDataMutex;
#endif
	
private:
	
	// TObjectPtr<const UPhysicsAsset> SourcePhysicsAsset;
	TObjectPtr<const UPhysicsAsset> TargetPhysicsAsset;
	
	TObjectPtr<const UIKRigDefinition> TargetIKRig;

	// TODO: Get rid of all or nearly all cache vars (compute per-frame)
	// Init pose reference so we can get bone delta rotations
	const FResolvedRetargetPose* SourceInitPose = nullptr;
	const FResolvedRetargetPose* TargetInitPose = nullptr;
	TMap<FName, const FResolvedBoneChain*> CacheBoneChains;
	
	// Static pin bone data (contains data from initialize for applying pin modes)
	TArray<FRelativePinBoneData> PinBoneData;
	
	
	// Are we using baked data
	bool bUseBakedData = false;
	// Baked anim attribute graph/frame data (Loaded from animation annotation)
	FRelativeBodyGraphData BakeGraphData;
	FRelativeBodyFrameData BakeFrameData;
	// Runtime anim attribute graph/frame data (Init/Run computed)
	FRelativeBodyGraphData RuntimeGraphData;
	FRelativeBodyFrameData RuntimeFrameData;
	// Convenience mapping to pass effector-effector edge weights to real edges per-frame
	TArray<int32> EffectorEdgeToGraphEdge;
	
	// Copy-on-Write target data
	FPoseOverlay TargetPoseOverlay;
	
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
	
	// TODO: Delete when notify path is replaced by direct anim attribute loading.
	FRelativeIKCacheNotifyData CacheNotifyData;
	
	// Prop Damping usage
	bool bPropDampingInitialized=false;
};

/* The blueprint/python API for editing a Relative IK Op */
UCLASS(MinimalAPI, BlueprintType)
class UIKRetargetRelativeIKController : public UIKRetargetOpControllerBase
{
	GENERATED_BODY()
	
public:

	/* Get the current op settings as a struct.
	 * @return FIKRetargetRelativeIKOpSettings struct with the current settings used by the op. */
	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API FIKRetargetRelativeIKOpSettings GetSettings();

	/* Set the solver settings. Input is a custom struct type for this solver.
	 * @param InSettings a FIKRetargetRelativeIKOpSettings struct containing all the settings to apply to this op */
	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API void SetSettings(FIKRetargetRelativeIKOpSettings InSettings);
};

#undef LOCTEXT_NAMESPACE

#undef UE_API
