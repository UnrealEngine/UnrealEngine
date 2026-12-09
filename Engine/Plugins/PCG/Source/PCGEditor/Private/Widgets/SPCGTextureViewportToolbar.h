// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"

#include "PixelFormat.h"
#include "RHIResources.h"
#include "Types/SlateEnums.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class FEditorViewportClient;
class UMaterialInstanceDynamic;
class UPCGVisualizationTexture2D;

/** Toolbar widget for the PCG data viewport. */
class SPCGTextureViewportToolbar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPCGTextureViewportToolbar)
			: _ArraySize(1)
			, _NumMips(1)
			, _Resolution(FIntPoint::ZeroValue)
			, _Format(PF_Unknown)
			, _TextureRHI(nullptr)
			, _InitialSlice(0)
			, _InitialFilter(EPCGTextureFilter::Bilinear)
			, _ViewportClient(nullptr)
		{}
		SLATE_ARGUMENT(int32, ArraySize)
		SLATE_ARGUMENT(int32, NumMips)
		SLATE_ARGUMENT(FIntPoint, Resolution)
		SLATE_ARGUMENT(EPixelFormat, Format)
		SLATE_ARGUMENT(FTextureRHIRef, TextureRHI)
		SLATE_ARGUMENT(int32, InitialSlice)
		SLATE_ARGUMENT(EPCGTextureFilter, InitialFilter)
		SLATE_ARGUMENT(TWeakObjectPtr<UMaterialInstanceDynamic>, WeakMaterial)
		SLATE_ARGUMENT(FEditorViewportClient*, ViewportClient)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	void OnSliceValueChanged(int32 NewSlice);
	void OnMipValueChanged(int32 NewMip);
	void OnFilterSelectionChanged(TSharedPtr<EPCGTextureFilter> NewFilter, ESelectInfo::Type SelectInfo);
	void OnShowGridChanged(ECheckBoxState NewState);
	TSharedRef<SWidget> MakeFilterOptionWidget(TSharedPtr<EPCGTextureFilter> InFilter) const;
	FText GetCurrentFilterText() const;

	/** Builds an RGBA channel toggle button. */
	TSharedRef<SWidget> MakeChannelButton(EPixelFormatChannelFlags Channel, const FText& Label);
	void OnChannelButtonToggled(ECheckBoxState NewState, EPixelFormatChannelFlags Channel);
	ECheckBoxState GetChannelCheckState(EPixelFormatChannelFlags Channel) const;
	bool IsChannelButtonEnabled(EPixelFormatChannelFlags Channel) const;
	FSlateColor GetChannelButtonBackgroundColor(EPixelFormatChannelFlags Channel) const;
	FSlateColor GetChannelButtonForegroundColor(EPixelFormatChannelFlags Channel) const;

	/** Rebuilds the wrapper texture for the current selection and binds it to the debug material. */
	void ApplySettings();

	/** Pushes the texel-grid overlay parameters (ShowGrid, GridResolution) to the debug material for the current mip. */
	void ApplyGridParameters();

	/** Pushes the RGBA channel mask to the debug material, forcing off any channel the format doesn't provide. */
	void ApplyChannelMask();

	int32 ArraySize = 1;
	int32 NumMips = 1;
	FIntPoint Resolution = FIntPoint::ZeroValue;
	EPixelFormat Format = PF_Unknown;
	FTextureRHIRef TextureRHI = nullptr;
	TWeakObjectPtr<UMaterialInstanceDynamic> WeakMaterial;
	FEditorViewportClient* ViewportClient = nullptr;

	int32 CurrentSlice = 0;
	int32 CurrentMip = 0;
	EPCGTextureFilter CurrentFilter = EPCGTextureFilter::Bilinear;

	/** When true, the debug material overlays a UV-space texel grid sized to the displayed mip. */
	bool bShowGrid = false;

	/** Channels currently displayed. A channel the format lacks is forced off regardless of this. */
	EPixelFormatChannelFlags ActiveChannels = EPixelFormatChannelFlags::RGBA;

	/** Backing options for the filter combo box; must outlive the combo. */
	TArray<TSharedPtr<EPCGTextureFilter>> FilterOptions;

	/** Holds the currently-displayed wrapper texture alive. Replaced each time the selection changes. */
	TStrongObjectPtr<UPCGVisualizationTexture2D> CurrentWrapper;
};
