// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Styling/SlateStyle.h"

#define UE_API DETAILPOSEMODELEDITOR_API

namespace UE::DetailPoseModel
{
	/**
	 * The styles used in the Detail Pose editor model.
	 * This contains things like colors for the label of the Detail Pose model rendered in the viewport.
	 */
	class FDetailPoseModelEditorStyle
		: public FSlateStyleSet
	{
	public:
		UE_API FDetailPoseModelEditorStyle();
		UE_API virtual ~FDetailPoseModelEditorStyle();

		static UE_API FDetailPoseModelEditorStyle& Get();
	};
}	// namespace UE::DetailPoseModel

#undef UE_API
