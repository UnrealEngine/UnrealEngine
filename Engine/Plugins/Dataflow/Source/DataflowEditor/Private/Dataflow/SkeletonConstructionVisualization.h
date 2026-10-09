// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Dataflow/DataflowConstructionVisualization.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::Dataflow
{
	/** Show menu entry toggling the bones drawn for the skeletons exposed by node outputs */
	class FSkeletonConstructionVisualization final : public IDataflowConstructionVisualization
	{
	public:
		static FName Name;

		/**
		 * Bones visibility shared by all the Dataflow editors, to pass to the debug drawn skeletons which read it when rendering.
		 * Their scene elements are populated either way. Null when the visualization isn't registered.
		 */
		static TSharedPtr<const std::atomic<bool>> GetBonesVisibility();

	private:
		virtual FName GetName() const override
		{
			return Name;
		}
		virtual void ExtendViewportShowMenu(const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient, FMenuBuilder& MenuBuilder) override;
		virtual void BindCommands(const TSharedPtr<FDataflowConstructionViewportClient>& ViewportClient, FUICommandList& CommandList) override;

		TSharedRef<std::atomic<bool>> BonesVisible = MakeShared<std::atomic<bool>>(true);
	};
}
