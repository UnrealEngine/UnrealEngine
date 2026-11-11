// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "MaterialExpressionIO.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialLayersFunctions.h"
#include "MaterialExpressionMaterialAttributeLayers.generated.h"

class FMaterialCompiler;
class UMaterialFunctionInterface;
class UMaterialExpressionMaterialFunctionCall;
struct FFunctionExpressionInput;
struct FMaterialParameterInfo;
enum EFunctionInputType : int;

/**
* These defines are for tracking the required number of inputs / outputs for blends rather than the values being
* hard coded throughout the layer functions and expressions code
*/
constexpr int8 AcceptableNumLayerMAInputs = 1;
constexpr int8 AcceptableNumBlendMAInputs = 2;
constexpr int8 AcceptableNumLayerBlendMAOutputs = 1;

UCLASS(hidecategories=Object, MinimalAPI)
class UMaterialExpressionMaterialAttributeLayers : public UMaterialExpression
{
	GENERATED_UCLASS_BODY()

	UPROPERTY()
	FMaterialAttributesInput Input;
	
	UPROPERTY(EditAnywhere, Category=Layers)
	FMaterialLayersFunctions DefaultLayers;

	const TArray<UMaterialFunctionInterface*>& GetLayers() const
	{
		return ParamLayers ? ParamLayers->Layers : DefaultLayers.Layers;
	}

	const TArray<UMaterialFunctionInterface*>& GetBlends() const
	{
		return ParamLayers ? ParamLayers->Blends : DefaultLayers.Blends;
	}

#if WITH_EDITOR
	const TArray<FText>& GetLayerNames() const
	{
		return ParamLayers ? ParamLayers->EditorOnly.LayerNames : DefaultLayers.EditorOnly.LayerNames;
	}

	const TArray<bool>& GetShouldFilterLayers() const
	{
		return ParamLayers ? ParamLayers->EditorOnly.RestrictToLayerRelatives : DefaultLayers.EditorOnly.RestrictToLayerRelatives;
	}

	const TArray<bool>& GetShouldFilterBlends() const
	{
		return ParamLayers ? ParamLayers->EditorOnly.RestrictToBlendRelatives : DefaultLayers.EditorOnly.RestrictToBlendRelatives;
	}

	const TArray<FGuid>& GetLayerGuids() const
	{
		return ParamLayers ? ParamLayers->EditorOnly.LayerGuids : DefaultLayers.EditorOnly.LayerGuids;
	}

	const TArray<bool>& GetLayerStates() const
	{
		return ParamLayers ? ParamLayers->EditorOnly.LayerStates : DefaultLayers.EditorOnly.LayerStates;
	}
#endif // WITH_EDITOR

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialExpressionMaterialFunctionCall>> LayerCallers;

	UPROPERTY(Transient)
	int32 NumActiveLayerCallers = 0;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialExpressionMaterialFunctionCall>> BlendCallers;

	UPROPERTY(Transient)
	int32 NumActiveBlendCallers = 0;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialExpressionMaterialFunctionCall> OutputCaller;

	UPROPERTY(Transient)
	bool bIsLayerGraphBuilt = false;

	//~ Begin UObject Interface
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ Begin UObject Interface

#if WITH_EDITOR
	ENGINE_API void OverrideLayerGraph(const FMaterialLayersFunctions* OverrideLayers);

	void RebuildLayerGraph(bool bReportErrors);
#endif // WITH_EDITOR

#if WITH_EDITOR
	static void LogError(FMaterialCompiler* Compiler, const TCHAR* Format, ...);
	bool ValidateLayerConfiguration(FMaterialCompiler* Compiler, bool bReportErrors);
	// Structural validation against an explicit layers stack, without consulting the cached ParamLayers/DefaultLayers.
	bool ValidateLayerConfiguration(const FMaterialLayersFunctions& InLayers, FMaterialCompiler* Compiler, bool bReportErrors) const;

	struct FBlendCallerMAInputs
	{
		FFunctionExpressionInput* Bottom = nullptr;
		FFunctionExpressionInput* Top    = nullptr;
	};

	// Resolve the MaterialAttributes slots in a blend caller's FunctionInputs that should receive the Bottom and Top expressions. 
	static FBlendCallerMAInputs ResolveBlendCallerMAInputs(UMaterialExpressionMaterialFunctionCall* Blend);
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
	bool IterateDependentFunctions(TFunctionRef<bool(UMaterialFunctionInterface*)> Predicate) const;
	void GetDependentFunctions(TArray<UMaterialFunctionInterface*>& DependentFunctions) const;
#endif

	UMaterialFunctionInterface* GetParameterAssociatedFunction(const FHashedMaterialParameterInfo& ParameterInfo) const;

	//~ Begin UMaterialExpression Interface
#if WITH_EDITOR
	virtual int32 Compile(FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void Build(MIR::FEmitter& Em) override;
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual void GetExpressionToolTip(TArray<FString>& OutToolTip) override;
	virtual FName GetInputName(int32 InputIndex) const override;
	virtual bool IsInputConnectionRequired(int32 InputIndex) const override {return false;}
	virtual EMaterialValueType GetInputValueType(int32 InputIndex) override;
	virtual bool IsResultMaterialAttributes(int32 OutputIndex, TMaterialRecursionGuard<UMaterialExpression> RecursionGuard) override {return true;}
	virtual bool IsResultSubstrateMaterial(int32 OutputIndex, TMaterialRecursionGuard<UMaterialExpression> RecursionGuard) override {return false;}
#endif
	//~ End UMaterialExpression Interface

protected:
	/** Internal pointer to parameter-driven layer graph */
	const FMaterialLayersFunctions* ParamLayers = nullptr;
};

/** An extra input pin of the removed Layer Stack expression. Kept so saved graphs still load with their connections. */
USTRUCT(Experimental)
struct FMaterialLayerInput : public FExpressionInput
{
	GENERATED_BODY()

	UPROPERTY()
	TEnumAsByte<EFunctionInputType> InputType;

	FMaterialLayerInput();

#if WITH_EDITOR
	FString GetInputName() const;
#endif
};

/**
 * The experimental Layer Stack expression has been removed. This shell only exists so materials that still contain it
 * load with their layers, filter sets and connections intact, and fail translation with an error asking for a
 * Material Attribute Layers node instead.
 */
UCLASS(hidecategories = Object, MinimalAPI, Experimental, meta = (Private))
class UMaterialExpressionLayerStack : public UMaterialExpressionMaterialAttributeLayers
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<FMaterialLayerInput> LayerInputs;

	UPROPERTY(VisibleAnywhere, Category = AvailableFunctions)
	TSet<TObjectPtr<UMaterialFunctionInterface>> AvailableLayers;

	UPROPERTY(VisibleAnywhere, Category = AvailableFunctions)
	TSet<TObjectPtr<UMaterialFunctionInterface>> AvailableBlends;

#if WITH_EDITOR
	/** Reported by both translators and shown as the node tooltip. */
	static constexpr TCHAR const* RemovedError = TEXT("Layer Stack has been removed. Replace it with a Material Attribute Layers node.");
#endif

	//~ Begin UMaterialExpression Interface
#if WITH_EDITOR
	virtual int32 Compile(FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void Build(MIR::FEmitter& Em) override;
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual void GetExpressionToolTip(TArray<FString>& OutToolTip) override;
	virtual FName GetInputName(int32 InputIndex) const override;
	virtual FExpressionInput* GetInput(int32 InputIndex) override;
	UE_DEPRECATED_OVERRIDE(5.5, "Use FExpressionInputIterator instead or GetInput() directly.")
	virtual TArrayView<FExpressionInput*> GetInputsView() override;
	virtual EMaterialValueType GetInputValueType(int32 InputIndex) override;
#endif
	//~ End UMaterialExpression Interface
};
