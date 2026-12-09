// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "WFExtensions.h"

class UMaterialInterface;

namespace UE::WidgetFinder::Private
{
	class IWidgetWatcher;

	/**
	 * Emits what a material brush draws with, under the brush keys of that layer: the material asset and its textures.
	 * UI icons are commonly one shared material with the icon as a texture parameter, set on a dynamic instance per widget,
	 * so the instance's own name says nothing: the asset behind it and the textures do.
	 * The dynamic instances read are handed to the watcher below.
	 */
	void EmitBrushMaterialMeta(const UMaterialInterface& Material, FTraitOutput& Out, int32 Layer);

	/**
	 * Has a widget extracted again once a dynamic material instance its brushes draw with was given another texture,
	 * which invalidates no widget.
	 */
	IWidgetWatcher& GetBrushMaterialWatcher();
}
