// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPixelStreaming2Streamer.h"
#include "VideoProducerViewportBase.h"
#include "Widgets/SWindow.h"

class FViewport;

namespace UE::EditorPixelStreaming2
{
	using namespace UE::PixelStreaming2;

	/**
	 * Use this if you want to send the UE primary scene viewport as video input - will only work in editor.
	 */
	class PIXELSTREAMING2EDITOR_API FVideoProducerLevelEditor : public FVideoProducerViewportBase
	{
	public:
		static TSharedPtr<FVideoProducerLevelEditor> Create();
		virtual ~FVideoProducerLevelEditor() = default;

		virtual FString ToString() override;

	protected:
		virtual bool ShouldCaptureViewport() override;

	private:
		FVideoProducerLevelEditor() = default;

		void OnPreTick(float DeltaTime);
	};

} // namespace UE::EditorPixelStreaming2
