// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "SGraphNodeComment.h"

namespace Metasound
{
	namespace Editor
	{
		class SMetasoundGraphNodeComment : public SGraphNodeComment
		{
		public:
			// SNodePanel::SNode interface
			virtual void MoveTo(const FVector2f& NewPosition, FNodeSet& NodeFilter, bool bMarkDirty = true) override;
			// End of SNodePanel::SNode interface

			virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

		private:
			void SyncGeometryFromNode();

			TOptional<FVector2f> SyncedPosition;
			bool bNodesUnderCommentStale = false;
		};
	} // namespace Editor
} // namespace Metasound
