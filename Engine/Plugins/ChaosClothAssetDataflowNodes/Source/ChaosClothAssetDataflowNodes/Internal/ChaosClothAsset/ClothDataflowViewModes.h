// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Dataflow/DataflowRenderingViewMode.h"

namespace UE::Chaos::ClothAsset
{
	class FCloth2DSimViewMode : public UE::Dataflow::FDataflowConstruction2DViewModeBase
	{
	public:
		static const FName Name;
		virtual ~FCloth2DSimViewMode() = default;
	private:
		virtual FName GetName() const override;
		virtual FText GetButtonText() const override;
		virtual FText GetTooltipText() const override;
		virtual FRotator GetViewportOrientation() const override;
	};

	class FCloth3DSimViewMode : public UE::Dataflow::FDataflowConstruction3DViewModeBase
	{
	public:
		CHAOSCLOTHASSETDATAFLOWNODES_API static const FName Name;
		virtual ~FCloth3DSimViewMode() = default;
	private:
		virtual FName GetName() const override;
		virtual FText GetButtonText() const override;
		virtual FText GetTooltipText() const override;
		virtual bool CanDisplayGizmo() const override { return true; }
	};

	class FClothRenderViewMode : public UE::Dataflow::FDataflowConstruction3DViewMode
	{
	public:
		static const FName Name;
		virtual ~FClothRenderViewMode() = default;
	private:
		virtual FName GetName() const override;
		virtual FText GetButtonText() const override;
		virtual FText GetTooltipText() const override;
		virtual bool CanDisplayGizmo() const override { return true; }
	};

}  // End namespace UE::Chaos::ClothAsset


