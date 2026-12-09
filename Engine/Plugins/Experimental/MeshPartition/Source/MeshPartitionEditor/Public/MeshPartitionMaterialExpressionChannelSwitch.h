// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialExpression.h"
#include "MaterialValueType.h"
#include "MeshPartitionDefinition.h"

#include "MeshPartitionMaterialExpressionChannelSwitch.generated.h"

class FMaterialCompiler;
class UMaterialInstanceConstant;

namespace UE::MeshPartition
{
struct FChannelMap;

#if WITH_EDITOR

/**
 * Resolves every channel switch static parameter reachable from the material instance's parent (global, layer and blend associations)
 * against the section channel table, and compiles the resulting static permutation.
 */
MESHPARTITIONEDITOR_API void ApplyChannelSwitchStaticParameters(UMaterialInstanceConstant* InMaterialInstance, const FChannelMap& InChannels, TConstArrayView<uint8> InChannelTable);
#endif // WITH_EDITOR

/**
 * Statically selects between two inputs depending on whether a MeshPartition channel holds data in the section being rendered.
 */
UCLASS(MinimalAPI, collapsecategories, hidecategories = Object)
class UMaterialExpressionMeshPartitionChannelSwitch : public UMaterialExpression
{
	GENERATED_UCLASS_BODY()

public:
	// Input selected when the channel holds data in the section
	UPROPERTY()
	FExpressionInput ChannelUsed;

	// Input selected when the channel holds no data in the section
	UPROPERTY()
	FExpressionInput ChannelNotUsed;

	// The channel driving the switch
	UPROPERTY(EditAnywhere, Category = MeshPartition, meta = (GetOptions = "GetDefinitionChannels", NoResetToDefault))
	FName Channel;

	// The MeshPartition definition providing the list of channels
	UPROPERTY(EditAnywhere, Category = MeshPartition)
	TObjectPtr<UMeshPartitionDefinition> MeshPartitionDefinition;

	// Value used when no section specific value is available (base material, MIDs)
	UPROPERTY(EditAnywhere, Category = MeshPartition)
	bool bDefaultUsed = true;

	// GUID of the registered static switch parameter, unique within the material
	UPROPERTY()
	FGuid ExpressionGUID;

	// Retrieve the list of Channels available in the associated MeshPartitionDefinition
	UFUNCTION(CallInEditor)
	TArray<FName> GetDefinitionChannels() const;

	//~ Begin UObject Interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UObject Interface

	//~ Begin UMaterialExpression Interface
	virtual FGuid& GetParameterExpressionId() override { return ExpressionGUID; }
#if WITH_EDITOR
	virtual int32 Compile(class FMaterialCompiler* Compiler, int32 OutputIndex) override;
	virtual void Build(FMaterialEmitter& Em) override;
	virtual FBuildParams GetBuildParams() const override { return UMaterialExpression::GetBuildParams().EnableOnDemandInputRequest(); }
	virtual void GetCaption(TArray<FString>& OutCaptions) const override;
	virtual bool MatchesSearchQuery(const TCHAR* SearchQuery) override;
	virtual bool IsResultMaterialAttributes(int32 OutputIndex, TMaterialRecursionGuard<UMaterialExpression> RecursionGuard) override;
	virtual bool IsResultSubstrateMaterial(int32 OutputIndex, TMaterialRecursionGuard<UMaterialExpression> RecursionGuard) override;
	virtual void GatherSubstrateMaterialInfo(FSubstrateMaterialInfo& SubstrateMaterialInfo, int32 OutputIndex) override;
	virtual FSubstrateOperator* SubstrateGenerateMaterialTopologyTree(struct FSubstrateTranslatorDataInterface& SubstrateTranslatorData, class UMaterialExpression* Parent, int32 OutputIndex) override;
	virtual EMaterialValueType GetInputValueType(int32 InputIndex) override { return MCT_Unknown; }
	virtual EMaterialValueType GetOutputValueType(int32 OutputIndex) override { return MCT_Unknown; }

	// Registered as a StaticSwitch parameter so material instances can carry a per section value. The name is derived from Channel.
	virtual bool HasAParameterName() const override { return true; }
	virtual FName GetParameterName() const override;
	virtual bool GetParameterValue(FMaterialParameterMetadata& OutMeta) const override;
#endif
	//~ End UMaterialExpression Interface

private:
#if WITH_EDITOR
	// Returns the reason the expression cannot compile, nullptr if valid. Both inputs are required so that every permutation compiles.
	const TCHAR* GetValidationError() const;

	// Static value of the switch in the permutation being compiled. Unset on failure (error already reported to the compiler).
	TOptional<bool> ResolveIsChannelUsed(FMaterialCompiler* Compiler) const;
	bool ResolveIsChannelUsed(const FMaterialEmitter& Em) const;

	FExpressionInput& GetSelectedInput(bool bIsChannelUsed) { return bIsChannelUsed ? ChannelUsed : ChannelNotUsed; }
#endif
};

} // namespace UE::MeshPartition
