// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Data/PCGSplineData.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "PCGToolData.generated.h"

class AActor;
class AVolume;
class USplineComponent;
class UPCGPointArrayData;
class UPCGComponent;
class UBrushComponent;
class UInteractiveTool;
class UInteractiveToolPropertySet;
class UBrushBuilder;

/** A transient struct that contains resources generated during tool usage for a specific tool data struct. Used to finalize or clean up when a tool is applied or cancelled. */
USTRUCT()
struct FPCGInteractiveToolWorkingDataGeneratedResources
{
	GENERATED_BODY()

	FPCGInteractiveToolWorkingDataGeneratedResources() = default;
	virtual ~FPCGInteractiveToolWorkingDataGeneratedResources() = default;

#if WITH_EDITORONLY_DATA
	/** Finalizes generated resources (e.g. remove Transient flag). */
	PCG_API void Finalize();

	/** Remove and destroy generated resources. */
	PCG_API void Cleanup();
	
	UPROPERTY(Transient)
	TArray<TWeakObjectPtr<UActorComponent>> GeneratedComponents;
#endif
};

/** A transient context struct that is passed in so the tool data can manage its data properly during tool usage. Used at editor-time only. */
USTRUCT()
struct FPCGInteractiveToolWorkingDataContext
{
	GENERATED_BODY()

	FPCGInteractiveToolWorkingDataContext() = default;
	virtual ~FPCGInteractiveToolWorkingDataContext() = default;

#if WITH_EDITORONLY_DATA
	PCG_API FPCGInteractiveToolWorkingDataContext(UPCGComponent* OwningComponent, UInteractiveTool* InteractiveTool, UInteractiveToolPropertySet* PropertySet, FName DataInstanceIdentifier);

	/** The owning PCG Component. Should always be valid. Can be used as an Outer for new objects. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UPCGComponent> OwningPCGComponent;

	/** An optional DataInstanceIdentifier. Can be used to find or create a specific object, such as a Spline Component with a certain tag. */
	UPROPERTY(Transient)
	FName DataInstanceIdentifier;

	/** The owning actor. The owning PCG component's outer. Should always be valid. Convenience accessor. */
	UPROPERTY(Transient)
	TWeakObjectPtr<AActor> OwningActor;

	/** The interactive tool currently editing the tool data. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UInteractiveTool> InteractiveTool;

	/** The PCG Setting properties of the Interactive Tool. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UInteractiveToolPropertySet> PCGSettings;
#endif
};

/** The base struct for working data for a tool. This data is created by the tool, stored on the PCG Component,
 * then read back by the tool on subsequent tool invocations. */
USTRUCT()
struct FPCGInteractiveToolWorkingData
{
	GENERATED_BODY()

	FPCGInteractiveToolWorkingData() = default;
	virtual ~FPCGInteractiveToolWorkingData() = default;

	PCG_API bool IsInitialized() const;

	PCG_API virtual bool IsValid() const;

	/** Construct and add pcg data to the runtime context.
	 * This will translate data from this struct into UPCGData to be processed by the graph.
	 * Add dynamic tracking keys in here if you want to refresh when a change to your source data happens. */
	PCG_API virtual void InitializeRuntimeElementData(FPCGContext* InContext) const;
	
#if WITH_EDITORONLY_DATA
public:
	DECLARE_DELEGATE_OneParam(FOnInitialized, FPCGInteractiveToolWorkingData*)
	
	/** Initializes data used by the tool working data. Initialize is called once when the working data is created. */
	PCG_API void Initialize(const FPCGInteractiveToolWorkingDataContext& Context);
	
	/** OnToolStart is called every time the tool is started up, or when the data is created.
	 * Can be used to save the initial state of persistent data to restore to on Cancel, or to Modify existing data. */
	PCG_API virtual void OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context);
	
	/** Called when the tool is applied. Finalize changes here. */
	PCG_API virtual void OnToolApply(const FPCGInteractiveToolWorkingDataContext& Context);
	
	/** Called when the tool is canceled. Revert changes you have made here. */
	PCG_API virtual void OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context);

	/** Called when reset data was specifically requested, for example by the user. */
	virtual void OnResetToolDataRequested(const FPCGInteractiveToolWorkingDataContext& Context) {}
	
	PCG_API FOnInitialized& OnInitialized() { return OnInitializedDelegate; }
private:
	/** Implement your initialization logic here. Called by Initialize. */
	PCG_API virtual void InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context);
protected:
	/** Each working data struct keeps track of its generated resources. They have to be reverted during OnToolCancel. */
	UPROPERTY(Transient)
	FPCGInteractiveToolWorkingDataGeneratedResources GeneratedResources;

	/** OnInitialized delegate to allow the settings class to do more work. */
	FOnInitialized OnInitializedDelegate;
#endif
	
private:
	UPROPERTY()
	bool bInitialized = false;
};

/** Tool Data that stores points. */
USTRUCT(BlueprintType, DisplayName="Point Array Tool Data")
struct FPCGInteractiveToolWorkingData_PointArrayData : public FPCGInteractiveToolWorkingData
{
	GENERATED_BODY()
	
public:
	FPCGInteractiveToolWorkingData_PointArrayData() = default;

	PCG_API virtual void InitializeRuntimeElementData(FPCGContext* InContext) const override;
	
	PCG_API virtual bool IsValid() const override;
	
	PCG_API UPCGPointArrayData* GetPointArrayData() const;

#if WITH_EDITORONLY_DATA
	PCG_API virtual void InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context) override;
	
	PCG_API virtual void OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context) override;
	
	PCG_API virtual void OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context) override;

	PCG_API virtual void OnResetToolDataRequested(const FPCGInteractiveToolWorkingDataContext& Context) override;
#endif
	
protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Working Data")
	TObjectPtr<UPCGPointArrayData> GeneratedPointData;

	/** A transient copy of the point array data, created on tool start/data access. We revert back to these points on Cancel. */
	UPROPERTY(Transient)
	TObjectPtr<UPCGPointArrayData> OnToolStartPointArray;
};

/** The working data for splines. */
USTRUCT(BlueprintType, DisplayName="Spline Tool Data")
struct FPCGInteractiveToolWorkingData_Spline : public FPCGInteractiveToolWorkingData
{
	GENERATED_BODY()
public:
	FPCGInteractiveToolWorkingData_Spline() = default;
	virtual ~FPCGInteractiveToolWorkingData_Spline() override = default;
	
	PCG_API virtual void InitializeRuntimeElementData(FPCGContext* InContext) const override;
	
	PCG_API virtual bool IsValid() const override;
	
	PCG_API USplineComponent* GetSplineComponent() const;

#if WITH_EDITOR
public:
	virtual void OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context) override;
	virtual void OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context) override;
	virtual void OnResetToolDataRequested(const FPCGInteractiveToolWorkingDataContext& Context) override;
private:
	virtual void InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context) override;
	
private:
	USplineComponent* FindOrGenerateSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context);
	
	virtual USplineComponent* FindMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context);
	virtual USplineComponent* GenerateMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context);
#endif
	
protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Working Data")
	TWeakObjectPtr<USplineComponent> SplineComponent;

	UPROPERTY(Transient)
	TObjectPtr<USplineComponent> OnToolStartSplineComponent;
};

USTRUCT(BlueprintType, DisplayName="Spline Surface Tool Data")
struct FPCGInteractiveToolWorkingData_SplineSurface : public FPCGInteractiveToolWorkingData_Spline
{
	GENERATED_BODY()
	
	FPCGInteractiveToolWorkingData_SplineSurface() = default;
	virtual ~FPCGInteractiveToolWorkingData_SplineSurface() override = default;

#if WITH_EDITOR
private:
	/** We look for and generate a closed spline component. */
	virtual USplineComponent* FindMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context) override;
	virtual USplineComponent* GenerateMatchingSplineComponent(const FPCGInteractiveToolWorkingDataContext& Context) override;
#endif
};

USTRUCT(BlueprintType, DisplayName="Volume Tool Data")
struct FPCGInteractiveToolWorkingData_Volume : public FPCGInteractiveToolWorkingData
{
	GENERATED_BODY()
public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Working Data")
	TWeakObjectPtr<AVolume> Volume = nullptr;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Working Data")
	TWeakObjectPtr<UBrushComponent> BrushComponent = nullptr;

#if WITH_EDITOR
public:
	virtual void OnToolStart(const FPCGInteractiveToolWorkingDataContext& Context) override;
	virtual void OnToolCancel(const FPCGInteractiveToolWorkingDataContext& Context) override;

private:
	virtual void InitializeInternal(const FPCGInteractiveToolWorkingDataContext& Context) override;

	UBrushComponent* FindOrCreateBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context);
	virtual UBrushComponent* FindMatchingBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context);
	virtual UBrushComponent* GenerateMatchingBrushComponent(const FPCGInteractiveToolWorkingDataContext& Context);
#endif

protected:
#if WITH_EDITORONLY_DATA
	UPROPERTY(Transient)
	TObjectPtr<UBrushComponent> OnToolStartBrushComponent = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UBrushBuilder> OnToolStartBrushBuilder = nullptr;

	UPROPERTY(Transient)
	FTransform OnToolStartVolumeTransform;
#endif
};

/** The tool data stored on the graph itself. Informs the UI. */
USTRUCT(BlueprintType)
struct FPCGGraphToolData
{
	GENERATED_BODY()

	PCG_API FPCGGraphToolData();
	virtual ~FPCGGraphToolData() = default;
	
	UPROPERTY(EditAnywhere, Category = Tool)
	FText DisplayName;
	
	UPROPERTY(EditAnywhere, Category = Tool)
	TArray<FString> CompatibleToolTags;

	UPROPERTY(EditAnywhere, Category = Tool)
	TSubclassOf<AActor> InitialActorClassToSpawn;
};

USTRUCT(BlueprintType)
struct FPCGInteractiveToolWorkingDataContainer
{
	GENERATED_BODY()

	FPCGInteractiveToolWorkingDataContainer() = default;
	virtual ~FPCGInteractiveToolWorkingDataContainer() = default;
	
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category = "Tool Data")
	TMap<FName, TInstancedStruct<FPCGInteractiveToolWorkingData>> ToolData;
};