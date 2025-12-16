// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowNode.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"

#include "DataflowGradientSamplerNode.generated.h"

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT()
struct FDataflowLinearGradientValueSampler : public FDataflowValueSampler
{
	GENERATED_BODY();

	virtual ~FDataflowLinearGradientValueSampler() override = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const override;

public:
	// Point in space where the start value is defined
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	FVector3f StartPoint = { 0, 0, 100 };

	// Value defined at start point
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	float StartValue = 1.0;

	// Point in space where end value is defined
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	FVector3f EndPoint = { 0, 0, 0 };

	// Value defined at end point
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	float EndValue = 0.0;

	// If true generated value will be clamped beyond end and start point, otherwise, they will be extrapolated
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	bool bClamp = true;
};

/**
 * Output a linear gradient sampler 
 */
USTRUCT()
struct FDataflowLinearGradientValueSamplerNode : public FDataflowNode
{
	GENERATED_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowLinearGradientValueSamplerNode, "Linear Gradient Sampler", "Samplers", "")

public:
	FDataflowLinearGradientValueSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	UPROPERTY(EditAnywhere, Category = Sampler, meta = (DataflowOutput, ShowOnlyInnerProperties))
	FDataflowLinearGradientValueSampler Gradient;

	void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT()
struct FDataflowRadialGradientValueSampler : public FDataflowValueSampler
{
	GENERATED_BODY();

	virtual ~FDataflowRadialGradientValueSampler() override = default;
	virtual void Sample(TArrayView<const FVector3f> Positions, TArrayView<float> OutValues) const override;

public:
	// center defining the radial gradient
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	FVector3f Center = { 0, 0, 0 };

	// Radius of the gradient
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	float Radius = 100.f;

	// Value defined at center
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	float CenterValue = 1.0;

	// Value defined at the radius distance from the center 
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	float EdgeValue = 0.0;

	// If true generated values will be clamped beyond the radius otherwise they will they will be extrapolated
	UPROPERTY(EditAnywhere, Category = Gradient, meta = (DataflowInput))
	bool bClamp = true;
};

/**
 * Output a radial gradient sampler
 */
USTRUCT()
struct FDataflowRadialGradientValueSamplerNode : public FDataflowNode
{
	GENERATED_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowRadialGradientValueSamplerNode, "Radial Gradient Sampler", "Samplers", "")

public:
	FDataflowRadialGradientValueSamplerNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

private:
	UPROPERTY(EditAnywhere, Category = Sampler, meta = (DataflowOutput, ShowOnlyInnerProperties))
	FDataflowRadialGradientValueSampler Gradient;

	void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Dataflow
{
	void RegisterGradientValueSamplerNodes();
}