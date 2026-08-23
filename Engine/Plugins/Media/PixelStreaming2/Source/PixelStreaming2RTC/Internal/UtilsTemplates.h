// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::PixelStreaming2::Private
{
	/**
	 * Always false, but not knowably false until T is substituted.
	 * Use it to fail the catch-all arm of a variant visitor, where a plain static_assert(false) is ill-formed even when that arm is never used.
	 */
	template <typename... T>
	inline constexpr bool TAlwaysFalse_V = false;
} // namespace UE::PixelStreaming2::Private
