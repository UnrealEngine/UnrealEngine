// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"

class IDetailLayoutBuilder;
class UMoviePipelineBasicConfig;

namespace UE::MovieRenderPipelineEditor::Private
{
	enum class EMoviePipelineBasicConfigCustomizationContext
	{
		Queue,
		QuickRender
	};

	/**
	 * Adds the Output category with output type buttons, gear menu, and optional per-property shot override toggles. If several configs are
	 * provided, the rows edit all of them at once.
	 */
	void AddBasicConfigOutputTypeProperties(IDetailLayoutBuilder& InDetailBuilder, TConstArrayView<UMoviePipelineBasicConfig*> InActiveConfigs, bool bIsShot, bool bShowFrameRangeProperties = true, EMoviePipelineBasicConfigCustomizationContext InContext = EMoviePipelineBasicConfigCustomizationContext::Queue);
	void AddBasicConfigOutputTypeProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, bool bIsShot, bool bShowFrameRangeProperties = true, EMoviePipelineBasicConfigCustomizationContext InContext = EMoviePipelineBasicConfigCustomizationContext::Queue);

	/**
	 * Adds the Rendering category with renderer toggles, renderer-specific groups, and optional per-property shot override toggles. If several
	 * configs are provided, the rows edit all of them at once.
	 */
	void AddBasicConfigRenderingProperties(IDetailLayoutBuilder& InDetailBuilder, TConstArrayView<UMoviePipelineBasicConfig*> InActiveConfigs, bool bIsShot);
	void AddBasicConfigRenderingProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, bool bIsShot);

	/** Adds all Basic configuration categories. If several configs are provided, the rows edit all of them at once. */
	void AddBasicConfigProperties(IDetailLayoutBuilder& InDetailBuilder, TConstArrayView<UMoviePipelineBasicConfig*> InActiveConfigs, bool bIsShot, bool bShowFrameRangeProperties = true, EMoviePipelineBasicConfigCustomizationContext InContext = EMoviePipelineBasicConfigCustomizationContext::Queue);
	void AddBasicConfigProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, bool bIsShot, bool bShowFrameRangeProperties = true, EMoviePipelineBasicConfigCustomizationContext InContext = EMoviePipelineBasicConfigCustomizationContext::Queue);
}
