// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CanvasItem.h"

namespace UE::Editor::InteractiveToolsFramework
{
	namespace ToolDataVisualizer
	{
		class FCanvasDashedLineItem : public FCanvasLineItem
		{
		public:
			FCanvasDashedLineItem() = default;

			template <typename VectorType>
			FCanvasDashedLineItem(const VectorType& InStartPos, const VectorType& InEndPos);

			virtual void Draw(FCanvas* InCanvas) override;

			/* The length of the dashes. */
			float DashLength = 1.0f;
	
			/* The length of the gap between dashes. */
			float DashGap = 1.0f;
		};

		template <>
		FCanvasDashedLineItem::FCanvasDashedLineItem(const FVector2D& InStartPos, const FVector2D& InEndPos);

		template <>
		FCanvasDashedLineItem::FCanvasDashedLineItem(const FVector& InStartPos, const FVector& InEndPos);
	}
}
