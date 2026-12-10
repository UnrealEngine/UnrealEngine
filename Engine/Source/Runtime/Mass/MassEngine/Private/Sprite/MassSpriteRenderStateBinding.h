// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

struct FMassRenderStateBinding;

namespace UE::MassEngine::RenderState
{
	/**
	 * The editor sprite kind: one billboard primitive per entity authoring FMassEditorSpriteFragment,
	 * through FMassSpriteRenderStateHelper,
	 * so an entity that rasterizes nothing of its own still has something a viewport click can hit.
	 */
	const FMassRenderStateBinding& GetSpriteBinding();
}

#endif // WITH_EDITOR
