// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if PLATFORM_WASM

namespace UE::WasmPage::SkyRecapture
{
	/** True from a map load until its sky lights were recaptured and the render states recreated (Wasm.SkyRecaptureAfterLoad) */
	bool IsPending();
}

#endif // PLATFORM_WASM
