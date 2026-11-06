// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Dataflow/DataflowConstructionVisualization.h"

namespace UE::Dataflow
{
	/** Show menu entries controlling how the bones are drawn, see UE::Dataflow::BoneDrawing */
	class FSkeletonConstructionVisualization final : public IDataflowConstructionVisualization
	{
	public:
		static FName Name;

	private:
		virtual FName GetName() const override
		{
			return Name;
		}
		virtual void ExtendViewportShowMenu(const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient, FMenuBuilder& MenuBuilder) override;
		virtual void BindCommands(const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient, FUICommandList& CommandList) override;
	};
}
