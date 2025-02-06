// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Retargeter/IKRetargetProcessor.h"

#include "IKRetargetOps.generated.h"

#if WITH_EDITOR
class FIKRetargetEditorController;
#endif

USTRUCT(BlueprintType)
struct FCurveRemapPair
{
	GENERATED_BODY()
	
	// The curve name on the SOURCE skeletal mesh to copy animation data from.
	UPROPERTY(EditAnywhere, Category=Settings)
	FName SourceCurve;

	// The curve name on the TARGET skeletal mesh to receive animation data.
	UPROPERTY(EditAnywhere, Category=Settings)
	FName TargetCurve;
};

/** This is the base class for defining editable settings for your custom retargeting operation.
 * All user-configurable properties for your "op" should be stored in a subclass of this
 * NOTE: the derived type must be returned by the op's GetSettingsType() and GetSettings()
 */
USTRUCT(BlueprintType)
struct IKRIG_API FIKRetargetOpSettingsBase
{
	GENERATED_BODY()
	
	virtual ~FIKRetargetOpSettingsBase() {};

#if WITH_EDITOR
	/** the instance of this op currently running in the editor viewport */
	mutable FIKRetargetOpSettingsBase* EditorInstance;
	/** allow settings to provide a skeleton for any given FBoneReference widget */
	virtual USkeleton* GetSkeleton(const FName InPropertyName) { return nullptr; };
#endif
};

/**
 * This is the base class for defining operations that live in the retargeter "op" stack.
 * These operations are executed in order by called the virtual Run() function on each one in order.
 * The Run() function takes an input pose on the source skeletal mesh and affects the output pose on the target mesh.
 * NOTE: any user defined settings associated with a retarget op must be aggregated into a custom UStruct derived from FIKRetargetOpSettingsBase
 * This ensures that the settings are user editable in the details panel with full undo/redo support and serialization.
*/ 
USTRUCT(BlueprintType)
struct IKRIG_API FIKRetargetOpBase
{
	GENERATED_BODY()
	
public:

	virtual ~FIKRetargetOpBase() {};

	/** (optional) override to cache internal data when initializing the processor
	 * NOTE: you must set bIsInitialized to true to inform the retargeter that this op is ok to execute. */
	virtual bool Initialize(
		const FIKRetargetProcessor& Processor,
		const FRetargetSkeleton& SourceSkeleton,
		const FTargetSkeleton& TargetSkeleton,
		FIKRigLogger& Log) { bIsInitialized = true; return true; };

	/** (optional) override to evaluate this operation and modify the output pose */
	virtual void Run(
		const FIKRetargetProcessor& Processor,
		const TArray<FTransform>& InSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose){};

	/** (required) override and return a pointer to the settings struct used by this operation */ 
	virtual FIKRetargetOpSettingsBase* GetSettings() { checkNoEntry(); return nullptr; };
	
	/** (required) override and return the type used to house the settings for this operation */
	virtual const UScriptStruct* GetSettingsType() const { checkNoEntry(); return nullptr; };

	/** (optional) override to specify curves you want to retarget from the source animation graph */
	virtual void GetCurvesToRetarget(TArray<FCurveRemapPair>& OutCurvesToRetarget){};

	/** get if this op is enabled */
	bool IsEnabled() const { return bIsEnabled; };

	/** turn this operation on/off (will be skipped during execution if disabled) */
	void SetEnabled(const bool bEnabled){ bIsEnabled = bEnabled; };

	/** return true if this op is initialized and ready to run */
	bool IsInitialized() const { return bIsInitialized; };

#if WITH_EDITOR
	/** override to automate initial setup after being added to the stack */
	virtual void OnAddedToStack(const UIKRetargeter* Asset) {};

	/** override to give your operation a nice name to display in the UI */
	virtual FText GetNiceName() const { return FText::FromString(TEXT("Default Op Name")); };

	/** override to display a warning message in the op stack */
	virtual FText GetWarningMessage() const { return FText::GetEmpty(); };

#endif

private:
	
	/** when false, execution of this op is skipped */
	bool bIsEnabled = true;

protected:
	
	/** set to true when the op is ready to run */
	bool bIsInitialized = false;
};


//
// BEGIN DEPRECATED UOBJECT-BASED RETARGET OP
//

UCLASS(Deprecated)
class UE_DEPRECATED(5.6, "This type has been replaced by FRetargetOpBase. URetargetOpBase-based ops no longer work, please refactor into the new FRetargetOpBase struct.")
IKRIG_API UDEPRECATED_RetargetOpBase : public UObject
{
	GENERATED_BODY()
	
	public:

	// this is the deprecation upgrade path for solvers that inherit from UIKRigSolver to convert them to FIKRigSolverBase
	// override this and supply a struct into OutInstancedStruct that derives from FIKRigSolverBase that implements your custom solver.
	virtual void ConvertToInstancedStruct(FInstancedStruct& OutInstancedStruct){};
	
	virtual bool Initialize(
	const FIKRetargetProcessor& Processor,
		const FRetargetSkeleton& SourceSkeleton,
		const FTargetSkeleton& TargetSkeleton,
		FIKRigLogger& Log) { return false; };
	virtual void Run(
		const FIKRetargetProcessor& Processor,
		const TArray<FTransform>& InOutSourceGlobalPose,
		TArray<FTransform>& OutTargetGlobalPose){};

	UPROPERTY()
	bool bIsEnabled = true;

	bool bIsInitialized = false;
	
#if WITH_EDITOR
	virtual void OnAddedToStack(const UIKRetargeter* Asset) {};
	virtual FText GetNiceName() const { return FText::FromString(TEXT("Default Op Name")); };
	virtual FText WarningMessage() const { return FText::GetEmpty(); };
	mutable URetargetOpBase* EditorInstance;
#endif
};

UCLASS(Deprecated)
class UE_DEPRECATED(5.6, "This type is no longer in use except to load old stacks of UObject-based ops.")
IKRIG_API UDEPRECATED_RetargetOpStack : public UObject
{
	GENERATED_BODY()
	
public:

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UPROPERTY()
	TArray<TObjectPtr<UDEPRECATED_RetargetOpBase>> RetargetOps_DEPRECATED;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
};