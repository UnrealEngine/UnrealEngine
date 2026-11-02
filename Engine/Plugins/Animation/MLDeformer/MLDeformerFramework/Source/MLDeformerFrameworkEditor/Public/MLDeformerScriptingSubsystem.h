// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Templates/UniquePtr.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "UObject/WeakObjectPtr.h"
#include "MLDeformerScriptingSubsystem.generated.h"

#define UE_API MLDEFORMERFRAMEWORKEDITOR_API

class UMLDeformerAsset;
class UMLDeformerModel;
class USkeletalMeshComponent;

namespace UE::MLDeformer
{
	class FMLDeformerEditorModel;
	class FMLDeformerEditorToolkit;
}

/**
 * Authors, validates, trains, inspects and evaluates ML Deformer assets (UMLDeformerAsset) for Python and AI agents.
 *
 * Canonical workflow: CreateAsset (choose the model type by name, see ListModelTypes) -> ApplyConfiguration with a JSON object
 * of model and viz settings -> AddAnimatedBones -> Validate until "is_ready_for_training" is true -> Train or StartTraining
 * plus GetJobStatus -> GetMemoryStats, StartRuntimeProfile, EvaluateAgainstGroundTruth, ReadDeformedMesh for numerical evidence.
 *
 * Every function returns compact JSON text (or a bool/object) and raises a script error prefixed "[Code:Argument]" on invalid
 * input, so Python gets an exception and AI tools get an error result. Operations that need the asset editor (training,
 * validation, rebuilds, profiling, evaluation) open it internally when it is not open yet; no UI interaction is required.
 * Training is synchronous on the game thread; StartTraining defers it to the next tick and reports through GetJobStatus.
 *
 * Every function is both PythonCallable and an MCP tool (AICallable), registered with the toolset registry when it is loaded.
 */
UCLASS(MinimalAPI)
class UMLDeformerScriptingSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;

	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}
	UE_API virtual UObject* ResolveToolDispatchTarget() const override;

	/** Lists the registered ML Deformer model types as JSON: class name, class path and whether the type supports Global mode only. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API FString ListModelTypes();

	/** Creates a new ML Deformer asset with the given model type (for example "NeuralMorphModel" or "DetailPoseModel") and returns it. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "ML Deformer")
	UE_API UMLDeformerAsset* CreateAsset(const FString& PackagePath, const FString& AssetName, const FString& ModelTypeName);

	/** Replaces the asset's model with a new model of the given type, copying the common settings. Trained data is discarded. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "ML Deformer")
	UE_API bool SetModelType(UMLDeformerAsset* Asset, const FString& ModelTypeName);

	/** Returns the asset's model object, whose editable properties can be read and written like any other object. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API UMLDeformerModel* GetModel(UMLDeformerAsset* Asset);

	/** Returns every user-facing setting of the model and its visualization settings as JSON, generated data excluded. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API FString GetConfiguration(UMLDeformerAsset* Asset);

	/** Applies a JSON object of model settings (property names as keys, optional "viz_settings" sub-object) in one edit and reports the result. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "ML Deformer")
	UE_API FString ApplyConfiguration(UMLDeformerAsset* Asset, const FString& JsonConfig);

	/** Adds the bones animated by the enabled training animations to the network input bone list and returns the resulting list as JSON. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "ML Deformer")
	UE_API FString AddAnimatedBones(UMLDeformerAsset* Asset);

	/** Runs the editor's own readiness and input checks and returns readiness, errors and warnings with stable codes as JSON. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API FString Validate(UMLDeformerAsset* Asset);

	/** Trains the asset synchronously with dialogs suppressed, optionally saves it, and returns the explicit result as JSON. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString Train(UMLDeformerAsset* Asset, bool bSaveAfterTraining);

	/** Schedules training on the next editor tick and returns a job id for GetJobStatus. Training itself still blocks the game thread. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString StartTraining(UMLDeformerAsset* Asset, bool bSaveAfterTraining);

	/** Returns the state and result of a job started by StartTraining or StartRuntimeProfile as JSON. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API FString GetJobStatus(const FString& JobId);

	/** Refreshes and returns the editor's memory estimates in bytes: main, GPU, cooked, uncooked and compressed/uncompressed morph data. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API FString GetMemoryStats(UMLDeformerAsset* Asset);

	/** Reports logical RHI sizes for shared external morphs and the vertex map, plus optional component outputs. Excludes physical residency. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API FString GetGPUMemoryStats(UMLDeformerAsset* Asset, USkeletalMeshComponent* Component = nullptr);

	/** Returns the asset editor's live CPU tick counters of the test ML Deformer component in microseconds, with sample counts. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API FString GetRuntimeStats(UMLDeformerAsset* Asset);

	/** Profiles fixed animation steps with playback paused, excluding warmup. Returns a job id. At most 1000000 total steps are allowed. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString StartRuntimeProfile(UMLDeformerAsset* Asset, const FString& AnimSequencePath, int32 WarmupFrames, int32 SampleFrames);

	/** Rebuilds the engine morph targets from the stored deltas with the current compression settings, without retraining. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString RebuildMorphTargets(UMLDeformerAsset* Asset);

	/** Evaluates the trained model against a ground truth geometry cache over a frame range and returns error statistics as JSON. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString EvaluateAgainstGroundTruth(UMLDeformerAsset* Asset, const FString& AnimSequencePath, const FString& GeometryCachePath, int32 StartFrame, int32 EndFrame, int32 MaxOutliers);

	/** Returns the asset's preview deformer graph path, or an empty string when none is set. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Read"), Category = "ML Deformer")
	UE_API FString GetDeformerGraph(UMLDeformerAsset* Asset);

	/** Sets the asset's preview deformer graph by asset path. An empty path clears it. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Write"), Category = "ML Deformer")
	UE_API bool SetDeformerGraph(UMLDeformerAsset* Asset, const FString& DeformerGraphPath);

	/** Reads back the GPU deformed positions and normals of a skeletal mesh component and returns statistics; optionally writes raw floats to a file.
	 * The component must be drawn in a viewport for its skinning and deformer output to be current, which was_recently_rendered reports. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString ReadDeformedMesh(USkeletalMeshComponent* Component, const FString& OutputFilePath);

	/** Waits for a new rendered frame before reading component output. Poll GetJobStatus. Fails after 10 seconds without rendering. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString StartDeformedMeshReadback(USkeletalMeshComponent* Component, const FString& OutputFilePath);

	/** Poses the asset editor's ML deformed preview actor at a frame of an animation and reads back its deformed positions and normals. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString ReadPreviewDeformedMesh(UMLDeformerAsset* Asset, const FString& AnimSequencePath, int32 Frame, const FString& OutputFilePath);

	/** Writes aligned ground truth in LOD0 render-vertex order for comparison with GPU output. Fails on incomplete mapping. */
	UFUNCTION(meta = (PythonCallable, AICallable, AIAccessMode = "Execute"), Category = "ML Deformer")
	UE_API FString ReadGroundTruthPositions(
		UMLDeformerAsset* Asset,
		const FString& GeometryCachePath,
		int32 Frame,
		const FString& OutputFilePath);

private:
	struct FJob
	{
		FString Type;
		FString Status;
		double StartTime = 0.0;
		double EndTime = 0.0;
		FString ResultJson;
		TWeakObjectPtr<UMLDeformerAsset> Asset;
		bool bSaveAfterTraining = false;
		int32 WarmupFrames = 0;
		int32 SampleFrames = 0;
		int32 FramesSeen = 0;
		int32 Frame = 0;
		uint64 PoseFrameCounter = 0;
		float RenderStampBaseline = -1.0f;
		bool bRenderStampSettled = false;
		bool bPreviewPoseApplied = false;
		TArray<double> SamplesMicroseconds;
		FTSTicker::FDelegateHandle TickerHandle;
	};

	UE::MLDeformer::FMLDeformerEditorModel* GetOrOpenEditorModel(UMLDeformerAsset* Asset, UE::MLDeformer::FMLDeformerEditorToolkit** OutToolkit);
	FString RunTrainingNow(UMLDeformerAsset* Asset, bool bSaveAfterTraining);
	bool TickRuntimeProfile(float DeltaTime, FString JobId);
	FString NewJobId();
	void PushUnthrottledEditor();
	void PopUnthrottledEditor();

	TUniquePtr<UE::Toolset::FToolsetRegistration> ToolsetRegistration;
	TMap<FString, FJob> Jobs;
	int32 NextJobNumber = 1;
	int32 UnthrottledEditorRequests = 0;
	bool bSavedThrottleCPUWhenNotForeground = true;
};

#undef UE_API
