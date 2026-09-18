// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResultTransactionBufferOverride.h"

#if WITH_EDITOR

namespace UE::ToolsetRegistry
{
	/**
	 * Redirects the editor's undo buffer at GEditor->Trans for as long as this object lives.
	 *
	 * Game thread only.
	 */
	using FTransactionBufferOverride = UE::AsyncFunctionResult::FTransactionBufferOverride;
}

#endif // WITH_EDITOR
