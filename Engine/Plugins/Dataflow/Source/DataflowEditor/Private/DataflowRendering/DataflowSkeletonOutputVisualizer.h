// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"

struct FDataflowNode;
class IDataflowDebugDrawInterface;

namespace UE::Dataflow
{
	class FContext;

	namespace Private
	{
		/** Adds the connection types DataflowEditor itself knows how to read a skeleton from to the FSkeletonSourceRegistry. */
		void RegisterBuiltInSkeletonSources();
		void UnregisterBuiltInSkeletonSources();

		/** Displays reference skeletons exposed by node outputs. */
		class FDataflowSkeletonOutputVisualizer
		{
		public:
			/**
			 * Output metadata excluding the output from the visualization, e.g. a skeleton output when the node also outputs a skeletal mesh using it:
			 *	UPROPERTY(meta = (DataflowOutput, DataflowSkipVisualization))
			 * The visualization is drawn in addition to the node DebugDraw: nodes drawing their own skeleton must tag their skeleton outputs.
			 */
			static const FName SkipVisualizationMetaData;

			/** Whether one of the node outputs holds a skeleton in the cache. Outputs are not evaluated. */
			static bool CanVisualize(FContext& Context, const FDataflowNode& Node, const FName& ViewModeName);
			static void Draw(FContext& Context, const FDataflowNode& Node, IDataflowDebugDrawInterface& DebugDrawInterface);
		};
	}
}
