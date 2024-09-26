// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SmoothingOpBase.h"
#include "CoreMinimal.h"

namespace UE
{
namespace Geometry
{

class MODELINGOPERATORS_API  FIterativeSmoothingOp : public FSmoothingOpBase
{
public:
	FIterativeSmoothingOp(const FDynamicMesh3* Mesh, const FSmoothingOpBase::FOptions& OptionsIn);

	// Support for smoothing only selected geometry
	FIterativeSmoothingOp(const FDynamicMesh3* Mesh, const FSmoothingOpBase::FOptions& OptionsIn,  const FDynamicSubmesh3& Submesh);

	~FIterativeSmoothingOp() override {};

	// Apply smoothing. results in an updated ResultMesh
    //Note: if canceled using the optional FProgressCancel, the results may be in an unusable state.
	void CalculateResult(FProgressCancel* Progress) override;

private:

	double GetSmoothAlpha(int32 VertexID, bool bIsBoundary);

	// uniform iterative smoothing
	void Smooth_Forward(bool bUniform, FProgressCancel* Progress = nullptr);

	// cotan smoothing iterations
	void Smooth_Implicit_Cotan(FProgressCancel* Progress = nullptr);

	// mean value smoothing iterations
	void Smooth_MeanValue(FProgressCancel* Progress = nullptr);
};

} // end namespace UE::Geometry
} // end namespace UE
