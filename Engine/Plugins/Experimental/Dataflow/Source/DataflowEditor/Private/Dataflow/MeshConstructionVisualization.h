// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Dataflow/DataflowConstructionVisualization.h"

namespace UE::Dataflow
{
	/** Visualization for drawing things on and around the mesh in the construction viewport */
	class FMeshConstructionVisualization final : public IDataflowConstructionVisualization
	{
	public:
		static FName Name;

	private:
		virtual FName GetName() const override
		{
			return Name;
		}
		virtual void ExtendViewportShowMenu(const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient, FMenuBuilder& MenuBuilder) override;
		virtual void Draw(const FDataflowConstructionScene* ConstructionScene, FPrimitiveDrawInterface* PDI) override;

		bool bMeshNormalsVisualizationEnabled = false;
	};
}

