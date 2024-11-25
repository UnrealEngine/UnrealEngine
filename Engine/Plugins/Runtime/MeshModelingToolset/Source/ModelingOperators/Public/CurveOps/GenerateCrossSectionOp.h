// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Util/ProgressCancel.h"
#include "ModelingOperators.h"
#include "Operations/MeshPlaneCut.h"

#include "GenerateCrossSectionOp.generated.h"

namespace UE
{
	namespace Geometry
	{

		class MODELINGOPERATORS_API FGenerateCrossSectionOp : public FDynamicMeshOperator
		{
		public:
			virtual ~FGenerateCrossSectionOp() {}

			// inputs
			FVector3d LocalPlaneOrigin, LocalPlaneNormal;
			bool bSimplifyAlongNewEdges = true;
			TSharedPtr<const FDynamicMesh3, ESPMode::ThreadSafe> InputMesh;

			void SetTransform(const FTransformSRT3d& Transform);

			//
			// FDynamicMeshOperator implementation
			// 

			virtual void CalculateResult(FProgressCancel* Progress) override;

			// Outputs

			TArray<TArray<FVector3d>> GetCutLoops() const;
			TArray<TArray<FVector3d>> GetCutSpans() const;

		private:

			TUniquePtr<FMeshPlaneCut> MeshCutter;
		};

	} // end namespace UE::Geometry
} // end namespace UE



UCLASS()
class MODELINGOPERATORS_API UGenerateCrossSectionOpFactory : public UObject, public UE::Geometry::IDynamicMeshOperatorFactory
{
	GENERATED_BODY()

public:

	// IDynamicMeshOperatorFactory API
	virtual TUniquePtr<UE::Geometry::FDynamicMeshOperator> MakeNewOperator() override;
		
	FVector3d LocalPlaneOrigin, LocalPlaneNormal;
	bool bSimplifyAlongNewEdges = true;

	TSharedPtr<UE::Geometry::FDynamicMesh3, ESPMode::ThreadSafe> OriginalMesh;
	UE::Geometry::FTransformSRT3d TargetTransform;
};