// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class IDetailLayoutBuilder;
class UMoviePipelineBasicConfig;

namespace UE::MovieRenderPipelineEditor::Private
{
	enum class EMoviePipelineBasicConfigCustomizationContext
	{
		Queue,
		QuickRender
	};

	/** Adds the Output category with output type buttons, gear menu, and optional per-property shot override toggles. */
	void AddBasicConfigOutputTypeProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, bool bIsShot, bool bShowFrameRangeProperties = true, EMoviePipelineBasicConfigCustomizationContext InContext = EMoviePipelineBasicConfigCustomizationContext::Queue);

	/** Adds the Rendering category with renderer toggles, renderer-specific groups, and optional per-property shot override toggles. */
	void AddBasicConfigRenderingProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, bool bIsShot);

	/** Adds all Basic configuration categories. */
	void AddBasicConfigProperties(IDetailLayoutBuilder& InDetailBuilder, UMoviePipelineBasicConfig* InActiveConfig, bool bIsShot, bool bShowFrameRangeProperties = true, EMoviePipelineBasicConfigCustomizationContext InContext = EMoviePipelineBasicConfigCustomizationContext::Queue);
}
