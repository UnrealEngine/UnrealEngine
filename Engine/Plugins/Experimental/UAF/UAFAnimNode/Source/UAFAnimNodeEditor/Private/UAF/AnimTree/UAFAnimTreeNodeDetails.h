// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"

namespace UE::UAF::AnimNodeEditor
{
	/**
	 * Details layout for a node in an anim tree graph.
	 * Shows the node descriptor's properties directly, without the descriptor row itself, preventing users from changing the node type
	 */
	class FUAFAnimTreeNodeDetails : public IDetailCustomization
	{
	public:
		static TSharedRef<IDetailCustomization> MakeInstance();

	private:
		// IDetailCustomization interface
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	};
}
